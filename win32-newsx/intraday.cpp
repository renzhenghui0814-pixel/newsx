#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "intraday.h"
#include "market_format.h"
#include "chart_http.h"
#include <algorithm>
#include <sstream>
#include "chart_files.h"
#include <ctime>

namespace market {
using namespace chartapi;
namespace {
bool fetch(Intraday& chart,bool east,HANDLE stop,std::wstring* name=NULL) {
    wchar_t url[512],code[9];
    wcscpy_s(code,chart.symbol);
    bool au=gold(chart.symbol);
    _wcslwr_s(code);
    Object root;
    Array list;
    if (!east) {
        swprintf_s(url,L"/appstock/app/minute/query?code=%s&_=%I64d",code,_time64(NULL));
        if (!download(L"web.ifzq.gtimg.cn",url,L"https://gu.qq.com/",stop,root)) return false;
        Object node=child(child(root,L"data"),code);
        if (name) {
            Array qt=rows(child(node,L"qt"),code);
            HString title;
            if (qt && SUCCEEDED(qt->GetStringAt(1,title.GetAddressOf()))) *name=title.GetRawBuffer(NULL);
        }
        Object series=child(node,L"data");
        if (dateOf(text(series,L"date"))!=chart.day) return false;
        chart.previous=number(node,L"prec");
        if (!valid(chart.previous)) {
            Array qt=rows(child(node,L"qt"),code);
            HString previous;
            if (qt && SUCCEEDED(qt->GetStringAt(4,previous.GetAddressOf())))
                chart.previous=_wtof(previous.GetRawBuffer(NULL));
        }
        list=rows(series,L"data");
    } else {
        swprintf_s(url,L"/api/qt/stock/trends2/get?secid=%d.%s&fields1=f1,f2,f3,f4,f5,f6,f7,f8,f9,f10,f11"
            L"&fields2=f51,f52,f53,f54,f55,f56,f57,f58&ndays=1&iscr=0&iscca=0&_=%I64d",
            au ? 118 : code[1]==L'h' ? 1 : 0,au ? chart.symbol : code+2,_time64(NULL));
        if (!download(L"push2his.eastmoney.com",url,L"https://quote.eastmoney.com/",stop,root)) return false;
        Object data=child(root,L"data");
        if (text(data,L"code")!=(au ? chart.symbol : code+2)) return false;
        if (name && name->empty()) *name=text(data,L"name");
        chart.previous=number(data,L"preClose");
        list=rows(data,L"trends");
    }
    if (!list) return false;
    double lot=au ? 1 : (!wcsncmp(code,L"sh11",4) || !wcsncmp(code,L"sz12",4)) ? 10 : 100;
    double cumulative=0;
    bool any=false;
    for (unsigned i=0;i<1024;++i) {
        HString raw;
        if (FAILED(list->GetStringAt(i,raw.GetAddressOf()))) break;
        std::wstring line=raw.GetRawBuffer(NULL);
        std::replace(line.begin(),line.end(),L',',L' ');
        std::wistringstream fields(line);
        int hhmm=0;
        double price=0,volume=0;
        if (east) {
            std::wstring date,clock;
            double open,high,low;
            if (!(fields>>date>>clock>>open>>price>>high>>low>>volume) ||
                (!au && dateOf(date)!=chart.day) || clock.size()!=5 || clock[2]!=L':') continue;
            if (au) chart.day=std::max(chart.day,dateOf(date));
            hhmm=_wtoi(clock.c_str())*100+_wtoi(clock.c_str()+3);
        } else {
            double total;
            if (!(fields>>hhmm>>price)) continue;
            if (fields>>total) {
                volume=std::max(0.0,total-cumulative);
                cumulative=total;
            }
        }
        int slot=minuteSlot(hhmm/100,hhmm%100);
        if (au) {
            int m=hhmm/100*60+hhmm%100;
            slot=goldSlot(m);
        }
        if (slot<0 || !valid(price)) continue;
        chart.prices[slot]=price;
        chart.volumes[slot]=valid(volume*lot) ? volume*lot : 0;
        any=true;
    }
    chart.east=east;
    return any && valid(chart.previous);
}

bool store(const std::wstring& path,const Intraday& chart) {
    wchar_t suffix[40];
    swprintf_s(suffix,L".%lu.tmp",GetCurrentProcessId());
    std::wstring tmp=path+suffix;
    HANDLE file=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,NULL,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    if (file==INVALID_HANDLE_VALUE) return false;
    DWORD n=0;
    bool ok=WriteFile(file,&chart,sizeof(chart),&n,NULL) && n==sizeof(chart);
    CloseHandle(file);
    if (ok && MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING)) return true;
    DeleteFileW(tmp.c_str());
    return false;
}
int readCount(const Object& data,PCWSTR name) {
    double n=0;
    if (FAILED(data->GetNamedNumber(HStringReference(name).Get(),&n))) {
        std::wstring raw=text(data,name);
        if (raw.empty() || raw.find_first_not_of(L"0123456789")!=std::wstring::npos) return -1;
        n=_wtof(raw.c_str());
    }
    return n>=0 && n<=100000 && int(n)==n ? int(n) : -1;
}
bool fetchBreadth(PCWSTR symbol,HANDLE stop,Breadth& b) {
    wchar_t path[256];
    swprintf_s(path,L"/api/qt/stock/get?secid=%d.%s&fields=f57,f86,f113,f114,f115&_=%I64d",
               symbol[1]==L'H' ? 1 : 0,symbol+2,_time64(NULL));
    for (int attempt=0;attempt<2;++attempt) {
        if (attempt && WaitForSingleObject(stop,350)!=WAIT_TIMEOUT) break;
        Object root;
        if (!download(attempt ? L"push2delay.eastmoney.com" : L"push2.eastmoney.com",
                      path,L"https://quote.eastmoney.com/",stop,root)) continue;
        Object data=child(root,L"data");
        if (text(data,L"f57")!=symbol+2) continue;
        int up=readCount(data,L"f113"),flat=readCount(data,L"f115"),down=readCount(data,L"f114");
        if (up<0 || flat<0 || down<0 || up+flat+down==0) continue;
        double seconds=number(data,L"f86");
        if (seconds<1 || seconds>4102444800.0) continue;
        __time64_t stamp=__time64_t(seconds)+28800;
        tm date={};
        if (_gmtime64_s(&date,&stamp)) continue;
        int day=(date.tm_year+1900)*10000+100*(date.tm_mon+1)+date.tm_mday;
        if (day!=today()) continue;
        b.up=up; b.flat=flat; b.down=down; b.day=day; b.state=Ready;
        return true;
    }
    return false;
}
// Reject a delayed response that ends before the last known minute. Keep
// previously received samples if a provider omits a minute in the middle.
bool refreshSeries(Intraday& result,const Intraday& old,bool east,HANDLE stop,std::wstring& name) {
    Intraday fresh={};
    fresh.day=old.day;
    wcscpy_s(fresh.symbol,old.symbol);
    if (!fetch(fresh,east,stop,&name)) return false;
    bool reachedEnd=false;
    for (int i=Minutes-1;i>=0;--i) {
        if (fresh.prices[i]) reachedEnd=true;
        else if (old.prices[i]) {
            if (!reachedEnd) return false;
            fresh.prices[i]=old.prices[i];
            fresh.volumes[i]=old.volumes[i];
        }
    }
    result=fresh;
    return true;
}
}

void ChartWorker::run() {
    if (directory.empty()) return;
    HRESULT hr=RoInitialize(RO_INIT_MULTITHREADED);
    HANDLE signals[]={stop,request};
    ULONGLONG next[Capacity]={},breadthDue[Capacity]={};
    Symbols symbols={};
    while (WaitForSingleObject(stop,0)==WAIT_TIMEOUT) {
        sync(symbols,next,breadthDue);
        int active=*selected;
        ULONGLONG now=GetTickCount64();
        int id=0;
        for (int i=1;i<symbols.count;++i)
            if (*symbols.codes[i] && (!usStock(symbols.codes[i]) || i==active) && next[i]<next[id]) id=i;
        ULONGLONG wake=next[id];
        if (active>=0 && active<symbols.count && *symbols.codes[active]) {
            if (next[active]<=now) id=active;
            if (isIndex(symbols.codes[active])) {
                if (breadthDue[active]<=now && next[active]>now) {
                    Breadth b={};
                    if (!fetchBreadth(symbols.codes[active],stop,b)) {
                        Lock lock(mutex);
                        b=view->breadth[active];
                        b.state=b.day==today() ? Cached : Unavailable;
                    }
                    breadthDue[active]=GetTickCount64()+45000;
                    { Lock lock(mutex); if (!wcscmp(symbols.codes[active],view->snapshot.codes[active])) view->breadth[active]=b; }
                    SetEvent(changed);
                    continue;
                }
                wake=std::min(wake,breadthDue[active]);
            }
        }
        if (wake>now) {
            if (WaitForMultipleObjects(2,signals,FALSE,DWORD(wake-now))==WAIT_FAILED) break;
            continue;
        }
        next[id]=now+60000;
        Intraday old={},fresh={};
        old.day=cross(id) || american(symbols.codes[id]) ? 0 : today();
        wcscpy_s(old.symbol,symbols.codes[id]);
        std::wstring path=chartPath(directory,old.symbol,Minute);
        bool cached=readMinute(path,old);
        bool ok=false;
        std::wstring name;
        if (cross(id) || american(old.symbol)) {
            wcscpy_s(fresh.symbol,old.symbol);
            if (id==Gold) { Lock lock(mutex); fresh.previous=view->snapshot.rows[id].previous; }
            ok=crossMinutes(id,stop,fresh);
            if (!ok && id==Gold && WaitForSingleObject(stop,0)==WAIT_TIMEOUT) {
                fresh.day=0;
                ok=fetch(fresh,true,stop);
            }
            ok=ok && fresh.day>0 && fresh.day>=old.day;
            if (ok && american(fresh.symbol)) {
                if (id==Dow || id==Nasdaq) {
                    Lock lock(mutex);
                    view->usVolume[id-Dow].apply(fresh);
                }
                if (cached && old.day==fresh.day && !usStock(fresh.symbol)) {
                    for (int i=0;i<slots(fresh.symbol);++i) {
                        if (!fresh.prices[i]) fresh.prices[i]=old.prices[i];
                        if (!fresh.volumes[i]) fresh.volumes[i]=old.volumes[i];
                    }
                }
            }
        } else {
            ok=provider!=Eastmoney && refreshSeries(fresh,old,false,stop,name);
            if (!ok && provider!=Tencent && WaitForSingleObject(stop,0)==WAIT_TIMEOUT)
                ok=refreshSeries(fresh,old,true,stop,name);
            ok=ok && old.day==today();
        }
        bool saved=ok && store(path,fresh);
        bool named=false;
        {
            Lock lock(mutex);
            if (wcscmp(old.symbol,view->snapshot.codes[id])) continue;
            ChartState state=saved ? Ready : cached ? Cached : Unavailable;
            if (saved || state!=view->minutes[id]) ++view->minuteRevision[id];
            view->minutes[id]=state;
            // Metadata can be valid even when today's series is still empty.
            Quote& q=view->snapshot.rows[id];
            if (id>=Fixed && !q.name[0] && !name.empty() && name.size()<_countof(q.name) && name!=L"-") {
                wcscpy_s(q.name,name.c_str());
                named=true;
            }
        }
        if (named || id<Fixed || id==*selected) SetEvent(changed);
    }
    if (SUCCEEDED(hr)) RoUninitialize();
}
}
