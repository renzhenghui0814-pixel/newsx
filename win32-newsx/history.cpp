#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "intraday.h"
#include "chart_files.h"
#include "chart_http.h"
#include <algorithm>
#include <sstream>
#include <vector>
#include <ctime>

namespace market {
namespace {
using namespace chartapi;
typedef std::vector<Bar> Bars;
struct History {
    Bars days;
    bool east,failed;
    ChartState state;
    History() : east(false),failed(false),state(Loading) {}
};

// VS2013 CRT rejects negative time_t values. FILETIME starts on Monday,
// 1601-01-01, so the same calendar supports both early US bars and week keys.
const LONGLONG UnixEpoch=11644473600LL;
LONGLONG calendarDay(int date) {
    SYSTEMTIME t={};
    t.wYear=WORD(date/10000);
    t.wMonth=WORD(date/100%100);
    t.wDay=WORD(date%100);
    FILETIME file;
    if (!SystemTimeToFileTime(&t,&file)) return -1;
    ULARGE_INTEGER ticks;
    ticks.LowPart=file.dwLowDateTime;
    ticks.HighPart=file.dwHighDateTime;
    return ticks.QuadPart/864000000000ULL;
}
int utcDate(LONGLONG seconds) {
    if (seconds<-2335305600LL || seconds>4102444800LL) return 0;
    ULARGE_INTEGER ticks;
    ticks.QuadPart=(seconds+UnixEpoch)*10000000ULL;
    FILETIME file={ticks.LowPart,ticks.HighPart};
    SYSTEMTIME t={};
    if (!FileTimeToSystemTime(&file,&t)) return 0;
    return t.wYear*10000+t.wMonth*100+t.wDay;
}
bool usable(const Bar& b) {
    return b.day>=18960101 && b.day<=20991231 && valid(b.open) && valid(b.close) &&
        valid(b.low) && valid(b.high) && b.low<=std::min(b.open,b.close) &&
        b.high>=std::max(b.open,b.close) && _finite(b.volume) && b.volume>=0 &&
        _finite(b.amount) && b.amount>=0 && calendarDay(b.day)>=0;
}
int group(int day,Period period) {
    return period==Weekly ? int(calendarDay(day)/7) : day/100;
}
Bars aggregate(const Bars& days,Period period) {
    Bars out;
    int previous=-1;
    for (size_t i=0;i<days.size();++i) {
        const Bar& day=days[i];
        int key=group(day.day,period);
        if (key!=previous) {
            out.push_back(day);
            previous=key;
        } else {
            Bar& b=out.back();
            b.day=day.day;
            b.high=std::max(b.high,day.high);
            b.low=std::min(b.low,day.low);
            b.close=day.close;
            b.volume+=day.volume;
            b.amount=b.amount && day.amount ? b.amount+day.amount : 0;
        }
    }
    return out;
}
bool read(const std::wstring& path,std::string& data) {
    HANDLE h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,NULL,
                         OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    if (h==INVALID_HANDLE_VALUE) return false;
    DWORD n=GetFileSize(h,NULL),got=0;
    if (n && n<=8*1024*1024) {
        data.resize(n);
        ReadFile(h,&data[0],n,&got,NULL);
    }
    CloseHandle(h);
    return got && got==n;
}
bool store(const std::wstring& path,const Bars& bars,bool east) {
    wchar_t suffix[40];
    swprintf_s(suffix,L".%lu.tmp",GetCurrentProcessId());
    std::wstring tmp=path+suffix;
    HANDLE f=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,NULL,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    if (f==INVALID_HANDLE_VALUE) return false;
    DWORD n=0,bytes=DWORD(bars.size()*sizeof(Bar)),source=east ? 1 : 0;
    bool ok=WriteFile(f,&source,sizeof(source),&n,NULL) && n==sizeof(source) &&
        WriteFile(f,&bars[0],bytes,&n,NULL) && n==bytes;
    CloseHandle(f);
    if (ok && MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING)) return true;
    DeleteFileW(tmp.c_str());
    return false;
}
void restore(const std::wstring& path,const std::wstring& dir,PCWSTR code,History& h) {
    HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,NULL,
                            OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    if (file!=INVALID_HANDLE_VALUE) {
        LARGE_INTEGER size={};
        DWORD source=0,got=0;
        bool good=GetFileSizeEx(file,&size) && size.QuadPart>4 &&
            size.QuadPart<=4+MaxBars*LONGLONG(sizeof(Bar)) && (size.QuadPart-4)%sizeof(Bar)==0 &&
            ReadFile(file,&source,sizeof(source),&got,NULL) && got==sizeof(source) && source<=1;
        if (good) {
            DWORD bytes=size.LowPart-sizeof(source);
            h.days.resize(bytes/sizeof(Bar));
            good=ReadFile(file,&h.days[0],bytes,&got,NULL) && got==bytes;
        }
        CloseHandle(file);
        for (size_t i=0;good && i<h.days.size();++i)
            good=usable(h.days[i]) && (!i || h.days[i].day>h.days[i-1].day);
        if (good) {
            h.east=source!=0;
            h.state=Cached;
            return;
        }
        Bars().swap(h.days);
    }
    std::string bytes;
    // The previous application stores complete unadjusted histories as JSON.
    for (int source=0;source<2;++source) {
        std::wstring legacy=dir+L"\\..\\NewsXTauri\\chart-"+(source ? L"eastmoney-" : L"tencent-")+code+L".json";
        Object root;
        if (!read(legacy,bytes) || !parseJson(bytes,root) || text(root,L"symbol")!=code ||
            text(root,L"period")!=L"day" || text(root,L"adjustment")!=L"不复权") continue;
        Array points=rows(root,L"points");
        Object p;
        Bars bars;
        for (unsigned i=0;points && SUCCEEDED(points->GetObjectAt(i,p.ReleaseAndGetAddressOf()));++i) {
            Bar b={dateOf(text(p,L"time")),number(p,L"open"),number(p,L"high"),number(p,L"low"),
                   number(p,L"close"),number(p,L"volume"),number(p,L"amount")};
            if (!usable(b) || (!bars.empty() && bars.back().day>=b.day)) continue;
            bars.push_back(b);
        }
        if (!bars.empty() && bars.size()<=MaxBars) {
            h.days.swap(bars);
            h.east=source!=0;
            h.state=Cached;
            h.failed=!store(path,h.days,h.east);
            return;
        }
    }
}
double cell(const Array& row,int i) {
    HString s;
    double v=0;
    if (SUCCEEDED(row->GetNumberAt(i,&v))) return v;
    return SUCCEEDED(row->GetStringAt(i,s.GetAddressOf())) ? _wtof(s.GetRawBuffer(NULL)) : 0;
}
// Preserve both ends of a cached series when providers roll over at different times.
bool mergeHistory(Bars& fresh,const Bars& old,bool allowSeparate=false) {
    if (fresh.empty()) return false;
    if (old.empty()) return true;
    if (!allowSeparate) {
        if (fresh.back().day<old.front().day || fresh.front().day>old.back().day) return false;
        if (fresh.back().day<old.back().day && fresh.front().day>=old.front().day) return false;
    }
    Bars merged;
    merged.reserve(std::max(fresh.size(),old.size()));
    size_t i=0,j=0;
    while (i<fresh.size() || j<old.size()) {
        if (merged.size()>=MaxBars) return false;
        if (i==fresh.size() || (j<old.size() && old[j].day<fresh[i].day))
            merged.push_back(old[j++]);
        else {
            if (j<old.size() && old[j].day==fresh[i].day) ++j;
            merged.push_back(fresh[i++]);
        }
    }
    fresh.swap(merged);
    return true;
}
bool goldDaily(HANDLE stop,Bars& bars) {
    Object root;
    PCWSTR headers=L"Content-Type: application/x-www-form-urlencoded\r\n"
                    L"Origin: https://www.sge.com.cn\r\nX-Requested-With: XMLHttpRequest\r\n";
    if (!download(L"www.sge.com.cn",L"/graph/Dailyhq",L"https://www.sge.com.cn/sjzx/mrhq",
                  stop,root,NULL,NULL,headers,"instid=Au99.99")) return false;
    Array list=rows(root,L"time");
    if (!list) return false;
    for (unsigned i=0;i<MaxBars;++i) {
        Array row;
        if (FAILED(list->GetArrayAt(i,&row))) break;
        HString date;
        if (FAILED(row->GetStringAt(0,date.GetAddressOf()))) continue;
        // SGE columns: date, open, close, low, high.
        Bar b={dateOf(date.GetRawBuffer(NULL)),cell(row,1),cell(row,4),cell(row,3),cell(row,2),0,0};
        if (usable(b)) bars.push_back(b);
    }
    std::sort(bars.begin(),bars.end(),[](const Bar& a,const Bar& b) { return a.day<b.day; });
    bars.erase(std::unique(bars.begin(),bars.end(),[](const Bar& a,const Bar& b) {
        return a.day==b.day;
    }),bars.end());
    return !bars.empty();
}
bool fetch(const ChartWorker& w,PCWSTR symbol,const History& old,bool east,Bars& result) {
    wchar_t code[9],cursor[20]={},path[512];
    wcscpy_s(code,symbol);
    bool us=american(symbol),au=gold(symbol);
    if (us) { code[0]=L'u'; code[1]=L's'; }
    else _wcslwr_s(code);
    double lot=us || au ? 1 : (!wcsncmp(code,L"sh11",4) || !wcsncmp(code,L"sz12",4)) ? 10 : 100;
    Bars all;
    for (int page=0;page<80;++page) {
        if (WaitForSingleObject(w.stop,0)!=WAIT_TIMEOUT) return false;
        Object root;
        Array list;
        if (east) {
            swprintf_s(path,L"/api/qt/stock/kline/get?secid=%d.%s&klt=101&fqt=0&beg=0&end=20500101&lmt=100000"
                L"&fields1=f1,f2,f3,f4,f5,f6,f7,f8,f9,f10,f11&fields2=f51,f52,f53,f54,f55,f56,f57,f58&_=%I64d",
                au ? 118 : code[1]==L'h' ? 1 : 0,au ? symbol : code+2,_time64(NULL));
            if (!download(L"push2his.eastmoney.com",path,L"https://quote.eastmoney.com/",w.stop,root)) return false;
            Object node=child(root,L"data");
            if (text(node,L"code")!=(au ? symbol : code+2)) return false;
            list=rows(node,L"klines");
        } else {
            if (us) swprintf_s(path,L"/appstock/app/kline/kline?param=%s,day,,%s,640,&_=%I64d",code,cursor,_time64(NULL));
            else swprintf_s(path,L"/appstock/app/fqkline/get?param=%s,day,,%s,640,&_=%I64d",code,cursor,_time64(NULL));
            if (!download(L"web.ifzq.gtimg.cn",path,L"https://gu.qq.com/",w.stop,root)) return false;
            std::wstring key=us ? std::wstring(L"us.")+(code+2) : std::wstring(code);
            Object node=child(child(root,L"data"),key.c_str());
            if (!node && usStock(symbol)) node=child(child(root,L"data"),code);
            list=rows(node,L"day");
            if (!list && us) list=rows(node,L"qfqday");
        }
        if (!list) return false;
        Bars batch;
        unsigned i=0;
        for (;i<=MaxBars;++i) {
            Bar b={};
            HString raw;
            if (east) {
                if (FAILED(list->GetStringAt(i,raw.GetAddressOf()))) break;
                std::wstring line=raw.GetRawBuffer(NULL);
                std::replace(line.begin(),line.end(),L',',L' ');
                std::wistringstream input(line);
                std::wstring date;
                if (!(input>>date>>b.open>>b.close>>b.high>>b.low>>b.volume)) continue;
                input>>b.amount;
                b.day=dateOf(date);
            } else {
                Array row;
                if (FAILED(list->GetArrayAt(i,&row))) break;
                if (FAILED(row->GetStringAt(0,raw.GetAddressOf()))) continue;
                b.day=dateOf(raw.GetRawBuffer(NULL));
                b.open=cell(row,1); b.close=cell(row,2);
                b.high=cell(row,3); b.low=cell(row,4); b.volume=cell(row,5);
            }
            b.volume*=lot;
            if (usable(b) && (batch.empty() || b.day>batch.back().day)) batch.push_back(b);
        }
        if (i>MaxBars || (batch.empty() && (i || !page))) return false;
        if (batch.empty()) break;
        if (!all.empty() && batch.back().day>=all.front().day) {
            if (!us) return false;
            while (!batch.empty() && batch.back().day>=all.front().day) batch.pop_back();
            if (batch.empty()) break;
        }
        all.insert(all.begin(),batch.begin(),batch.end());
        if (!us && !east && !old.east && !old.days.empty() && all.front().day<=old.days.back().day) {
            size_t first=0;
            while (first<old.days.size() && old.days[first].day<all.front().day) ++first;
            all.insert(all.begin(),old.days.begin(),old.days.begin()+first);
            break;
        }
        if (east || (usStock(symbol) && i<640) || (!us && (i<640 || all.front().day<=19900101)) || all.front().day<=18960101) break;
        if (page==79) return false;
        int prior=utcDate((calendarDay(all.front().day)-1)*86400-UnixEpoch);
        if (!prior) break;
        swprintf_s(cursor,L"%04d-%02d-%02d",prior/10000,prior/100%100,prior%100);
    }
    if (us) {
        if (all.empty() || (usIndex(symbol) && all.size()<=640) || all.size()>MaxBars || !mergeHistory(all,old.days)) return false;
        result.swap(all);
        return true;
    }
    if (all.empty() || all.size()>MaxBars || (!old.days.empty() &&
        (all.front().day>old.days.front().day || all.back().day<old.days.back().day))) return false;
    result.swap(all);
    return true;
}
// CSI publishes 899050 without the BJ prefix. Keep the local BJ899050
// key so that week/month aggregation and the chart cache stay consistent.
bool beijing50(const ChartWorker& w,const Bars& old,Bars& out) {
    int end=today(),start=old.size()<2 ? 20220429 : old[old.size()>10 ? old.size()-10 : 0].day;
    if (start>end) return false;
    Bars days;
    for (int year=end/10000;year>=start/10000;--year) {
        int first=std::max(start,year*10000+101),last=std::min(end,year*10000+1231);
        wchar_t path[180];
        swprintf_s(path,L"/csindex-home/perf/index-perf?indexCode=899050&startDate=%d&endDate=%d",first,last);
        Object root;
        if (WaitForSingleObject(w.stop,0)!=WAIT_TIMEOUT ||
            !download(L"www.csindex.com.cn",path,L"https://www.csindex.com.cn/",w.stop,root)) return false;
        Array list=rows(root,L"data");
        if (!list) return false;
        Object row;
        for (unsigned i=0;i<367 && SUCCEEDED(list->GetObjectAt(i,row.ReleaseAndGetAddressOf()));++i) {
            if (number(row,L"indexCode")!=899050) return false;
            Bar b={dateOf(text(row,L"tradeDate")),number(row,L"open"),number(row,L"high"),
                   number(row,L"low"),number(row,L"close"),number(row,L"tradingVol"),
                   number(row,L"tradingValue")*1e8};
            if (!b.day) {
                double date=number(row,L"tradeDate");
                if (date>=first && date<=last) b.day=int(date);
            }
            if (b.day>=first && b.day<=last && usable(b)) days.push_back(b);
        }
    }
    std::sort(days.begin(),days.end(),[](const Bar& a,const Bar& b){ return a.day<b.day; });
    days.erase(std::unique(days.begin(),days.end(),[](const Bar& a,const Bar& b){ return a.day==b.day; }),days.end());
    out.swap(days);
    return !out.empty();
}
bool sinaBeijing(const ChartWorker& w,PCWSTR symbol,Bars& out) {
    wchar_t path[180];
    swprintf_s(path,L"/quotes_service/api/json_v2.php/CN_MarketData.getKLineData?symbol=bj%s&scale=240&ma=no&datalen=2000",symbol+2);
    Object root;
    std::string body;
    if (WaitForSingleObject(w.stop,0)!=WAIT_TIMEOUT ||
        !download(L"money.finance.sina.com.cn",path,L"https://finance.sina.com.cn/",w.stop,root,NULL,&body) ||
        !parseJson("{\"days\":"+body+"}",root)) return false;
    Array list=rows(root,L"days");
    Object row;
    Bars days;
    for (unsigned i=0;list && i<2000 && SUCCEEDED(list->GetObjectAt(i,row.ReleaseAndGetAddressOf()));++i) {
        Bar b={dateOf(text(row,L"day")),number(row,L"open"),number(row,L"high"),number(row,L"low"),
               number(row,L"close"),number(row,L"volume"),number(row,L"amount")};
        if (usable(b) && (days.empty() || b.day>days.back().day)) days.push_back(b);
    }
    out.swap(days);
    return !out.empty();
}
bool beijingHistory(const ChartWorker& w,PCWSTR code,const History& old,Bars& out,bool& east) {
    // Tencent can report success for a single live candle, with every
    // historical page empty. Fetch each series independently of that cache.
    History empty;
    Bars days,latest;
    if (w.provider==Eastmoney) {
        east=fetch(w,code,empty,true,days) && days.size()>1;
        if (!east) days.clear();
    }
    if (days.empty()) sinaBeijing(w,code,days);
    if (days.size()<2 && !wcscmp(code,L"BJ899050")) {
        Bars index;
        if (beijing50(w,old.days,index) && index.size()>days.size()) days.swap(index);
    }
    if (days.size()<2 && w.provider==Auto) {
        Bars backup;
        if (fetch(w,code,empty,true,backup) && backup.size()>days.size()) {
            days.swap(backup);
            east=true;
        }
    }
    // Sina normally ends on the previous session. Only take a newer
    // Tencent tail; do not replace completed bars with rounded live data.
    if ((days.empty() || days.back().day<today()) && fetch(w,code,empty,false,latest)) {
        for (size_t i=0;i<latest.size();++i)
            if (days.empty() || latest[i].day>days.back().day) days.push_back(latest[i]);
    }
    if (days.empty() || (days.size()==1 && old.days.size()<2)) return false;
    if (!mergeHistory(days,old.days,true)) return false;
    out.swap(days);
    return true;
}
Object firstObject(const Array& array) {
    Object result;
    if (array) array->GetObjectAt(0,&result);
    return result;
}
bool usDaily(const ChartWorker& w,PCWSTR code,const Bars& old,Bars& out) {
    PCWSTR ticker=yahooTicker(code);
    // Request the full range even when a short Tencent cache is present.
    const LONGLONG from=-2335219200LL;
    wchar_t path[256];
    swprintf_s(path,L"/v8/finance/chart/%s%s?period1=%I64d&period2=%I64d&interval=1d",
        ticker[0]==L'^' ? L"%5E" : L"",ticker+(ticker[0]==L'^'),from,_time64(NULL));
    for (int host=0;host<2 && WaitForSingleObject(w.stop,0)==WAIT_TIMEOUT;++host) {
        Object root;
        if (!download(host ? L"query2.finance.yahoo.com" : L"query1.finance.yahoo.com",path,
                      L"https://finance.yahoo.com/",w.stop,root)) continue;
        Object data=firstObject(rows(child(root,L"chart"),L"result"));
        Object meta=child(data,L"meta");
        if (text(meta,L"symbol")!=ticker || text(meta,L"dataGranularity")!=L"1d") continue;
        Object series=firstObject(rows(child(data,L"indicators"),L"quote"));
        Array times=rows(data,L"timestamp"),open=rows(series,L"open"),high=rows(series,L"high"),
              low=rows(series,L"low"),close=rows(series,L"close"),volume=rows(series,L"volume");
        if (!times || !open || !high || !low || !close) continue;
        Bars bars;
        for (unsigned i=0;i<MaxBars;++i) {
            double seconds=0;
            if (FAILED(times->GetNumberAt(i,&seconds))) break;
            Bar b={utcDate(LONGLONG(seconds)),
                   cell(open,i),cell(high,i),cell(low,i),cell(close,i),volume ? cell(volume,i) : 0,0};
            if (usable(b) && (bars.empty() || b.day>bars.back().day)) bars.push_back(b);
        }
        if (bars.empty() || (usIndex(code) && bars.size()<=640) || !mergeHistory(bars,old)) continue;
        out.swap(bars);
        return true;
    }
    return false;
}
void publish(ChartWorker& w,HistoryInfo info,PCWSTR code) {
    {
        Lock lock(w.mutex);
        if (wcscmp(code,w.view->snapshot.codes[info.id])) return;
        info.revision=w.view->history[info.id].revision+1;
        w.view->history[info.id]=info;
    }
    LONG cmd=*w.selected;
    if (cmd>=0 && cmd/4==info.id && cmd%4!=Minute) SetEvent(w.changed);
}

// A task owns only one symbol's history. The scheduler retains deadlines only.
ULONGLONG prepare(ChartWorker& w,int id,bool refresh,PCWSTR code) {
    std::wstring path=chartPath(w.directory,code,Daily);
    HistoryInfo info={};
    info.id=id;
    info.state=Cached;
    FILETIME dayStamp={};
    info.counts[Daily]=barCountOnDisk(path,&dayStamp);
    bool rebuild[4]={};
    for (int p=Weekly;p<=Monthly;++p) {
        FILETIME stamp={};
        info.counts[p]=barCountOnDisk(chartPath(w.directory,code,Period(p)),&stamp);
        rebuild[p]=!info.counts[p] || CompareFileTime(&stamp,&dayStamp)<0;
    }
    bool bj=!wcsncmp(code,L"BJ",2);
    bool repair=bj && info.counts[Daily]==1;
    if (!repair && !american(code) && info.counts[Daily] && !refresh && !rebuild[Weekly] && !rebuild[Monthly]) {
        publish(w,info,code);
        return 1; // Eligible for an incremental update when first viewed.
    }
    History h;
    restore(path,w.directory,code,h);
    bool download=refresh || repair || (bj && h.days.size()==1) || h.days.empty() || (american(code) && h.days.front().day>=19900101);
    bool changed=!info.counts[Daily];
    if (download) {
        Bars bars;
        bool east=false,ok=false;
        if (american(code)) {
            ok=usDaily(w,code,h.days,bars) || fetch(w,code,h,false,bars);
        } else if (gold(code)) {
            ok=goldDaily(w.stop,bars) && mergeHistory(bars,h.days);
            if (!ok) {
                east=true;
                ok=fetch(w,code,h,true,bars);
            }
        } else if (bj) {
            ok=beijingHistory(w,code,h,bars,east);
        } else {
            east=w.provider==Eastmoney || !fetch(w,code,h,false,bars);
            ok=!east || (w.provider!=Tencent && fetch(w,code,h,true,bars));
        }
        if (WaitForSingleObject(w.stop,0)!=WAIT_TIMEOUT) return 0;
        if (ok) {
            h.days.swap(bars);
            Bars().swap(bars);
            h.east=east;
            h.failed=!store(path,h.days,east);
            changed=true;
            h.state=h.failed ? Cached : Ready;
        } else h.state=h.days.empty() ? Unavailable : Cached;
    }
    info.state=h.state;
    info.east=h.east;
    info.saveFailed=h.failed;
    if (!h.days.empty() && !h.failed) {
        info.counts[Daily]=int(h.days.size());
        for (int p=Weekly;p<=Monthly;++p) {
            if (!changed && !rebuild[p]) continue;
            Bars bars=aggregate(h.days,Period(p));
            if (store(chartPath(w.directory,code,Period(p)),bars,h.east))
                info.counts[p]=int(bars.size());
            else info.saveFailed=true;
        }
    }
    publish(w,info,code);
    if (!download && !info.saveFailed) return 1;
    return GetTickCount64()+(info.state==Ready && !info.saveFailed ? 300000 : 60000);
}
}
void ChartWorker::runHistory() {
    if (directory.empty()) return;
    HRESULT hr=RoInitialize(RO_INIT_MULTITHREADED);
    HANDLE signals[]={stop,request};
    ULONGLONG next[Capacity]={};
    Symbols symbols={};
    while (WaitForSingleObject(stop,0)==WAIT_TIMEOUT) {
        sync(symbols,next);
        int cursor=0,count=symbols.count;
        LONG cmd=*selected;
        int active=cmd>=0 && cmd%4!=Minute && cmd/4<count && *symbols.codes[cmd/4] ? cmd/4 : -1;
        ULONGLONG now=GetTickCount64();
        if (active>=0 && next[active]<=now) {
            next[active]=prepare(*this,active,true,symbols.codes[active]);
            continue;
        }
        while (cursor<count && (!*symbols.codes[cursor] || usStock(symbols.codes[cursor]) || next[cursor])) ++cursor;
        if (cursor<count) {
            next[cursor]=prepare(*this,cursor,false,symbols.codes[cursor]);
            ++cursor;
            continue;
        }
        DWORD timeout=active<0 ? INFINITE : DWORD(next[active]-now);
        if (WaitForMultipleObjects(2,signals,FALSE,timeout)==WAIT_FAILED) break;
    }
    if (SUCCEEDED(hr)) RoUninitialize();
}
}