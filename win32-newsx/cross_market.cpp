#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "intraday.h"
#include "chart_http.h"
#include <ctime>
#include <algorithm>
#include <sstream>
#include <vector>
#include <cmath>

namespace market {
namespace {
using namespace chartapi;
Object first(const Array& items) {
    Object item;
    if (items) items->GetObjectAt(0,&item);
    return item;
}
double value(const Array& items,unsigned i) {
    if (!items) return 0;
    double result=0;
    if (SUCCEEDED(items->GetNumberAt(i,&result))) return result;
    HString raw;
    return SUCCEEDED(items->GetStringAt(i,raw.GetAddressOf())) ? _wtof(raw.GetRawBuffer(NULL)) : 0;
}
std::wstring digits(const std::wstring& raw) {
    std::wstring result;
    for (size_t i=0;i<raw.size();++i)
        if (raw[i]>=L'0' && raw[i]<=L'9') result+=raw[i];
    return result;
}
int dayOf(const tm& date) {
    return (date.tm_year+1900)*10000+(date.tm_mon+1)*100+date.tm_mday;
}
bool goldQuote(HANDLE stop,Quote& q,Depth& depth) {
    wchar_t path[256];
    swprintf_s(path,L"/api/qt/stock/get?secid=118.AU9999&fields=f43,f44,f45,f46,f47,f48,f57,f60&_=%I64d",_time64(NULL));
    for (int i=0;i<2 && WaitForSingleObject(stop,0)==WAIT_TIMEOUT;++i) {
        Object root;
        if (!download(i ? L"push2delay.eastmoney.com" : L"push2.eastmoney.com",path,
                      L"https://quote.eastmoney.com/",stop,root)) continue;
        Object data=child(root,L"data");
        if (text(data,L"f57")!=L"AU9999") continue;
        q.price=number(data,L"f43")/100;
        q.previous=number(data,L"f60")/100;
        depth.open=number(data,L"f46")/100;
        depth.high=number(data,L"f44")/100;
        depth.low=number(data,L"f45")/100;
        depth.volume=number(data,L"f47");
        q.turnover=number(data,L"f48");
        if (valid(q.price) && valid(q.previous)) return true;
    }
    return false;
}
// Tencent may send a compact clock or a timestamp with separators.
// The regular Eastern and Beijing trading windows do not overlap.
void setUsTime(Quote& q,const std::wstring& raw) {
    std::wstring s=digits(raw);
    if (s.size()<12) return;
    int day=dateOf(s);
    int h=_wtoi(s.substr(8,2).c_str()),m=_wtoi(s.substr(10,2).c_str());
    int sec=s.size()>=14 ? _wtoi(s.substr(12,2).c_str()) : 0;
    if (day<20070101 || day>20991231 || h>23 || m>59 || sec>59) return;
    int minute=h*60+m;
    if (minute>=570 && minute<1020)
        minute=(usOpenBeijing(day)+minute-570)%1440;
    else if (minute>=360 && minute<1290) return;
    swprintf_s(q.time,L"%02d:%02d:%02d",minute/60,minute%60,sec);
}
void readUsSeries(const Object& node,Quote& q,UsVolume& out,Intraday* chart=NULL) {
    Object series=child(node,L"data");
    int day=dateOf(text(series,L"date"));
    Array list=rows(series,L"data");
    if (!list || day<20070101 || day>20991231) return;
    out.day=day;
    int latest=-1,previous=-1;
    const int open=usOpenBeijing(day);
    double prior=0;
    for (unsigned i=0;i<1024;++i) {
        HString line;
        if (FAILED(list->GetStringAt(i,line.GetAddressOf()))) break;
        std::wistringstream fields(line.GetRawBuffer(NULL));
        int hhmm;
        double price,total;
        if (!(fields>>hhmm>>price) || !valid(price) || hhmm<0 || hhmm%100>=60 || hhmm>2359) continue;
        int minute=hhmm/100*60+hhmm%100;
        int slot=minute-570;
        if (slot<0 || slot>390) slot=(minute+1440-open)%1440;
        if (slot>390) continue;
        latest=std::max(latest,slot);
        if (chart) {
            chart->day=day;
            chart->prices[slot]=price;
        }
        // Stocks can already carry auction volume at 09:30. Keep it and the final 16:00 print.
        if (!(fields>>total) || (total!=0 && !valid(total))) continue;
        if (total<prior) continue;
        if (chart) {
            if (previous>=0 || slot==0) chart->volumes[slot]=total-prior;
        } else if (slot>0 && previous==slot-1 && total>prior) {
            // Index volumes are aligned to Yahoo interval starts.
            out.bars[slot-1]=total-prior;
        }
        prior=total;
        previous=slot;
    }
    if (!q.time[0] && latest>=0) {
        int m=(open+latest)%1440;
        swprintf_s(q.time,L"%02d:%02d:00",m/60,m%60);
    }
}
bool usQuote(int id,HANDLE stop,Quote& q,Depth& d,UsVolume& seriesVolume) {
    PCWSTR code=id==Dow ? L"usDJI" : L"usIXIC";
    wchar_t path[160];
    swprintf_s(path,L"/appstock/app/UsMinute/query?code=%s&_=%I64d",code,_time64(NULL));
    Object root;
    if (!download(L"web.ifzq.gtimg.cn",path,L"https://gu.qq.com/",stop,root)) return false;
    Object node=child(child(root,L"data"),code);
    Array qt=rows(child(node,L"qt"),code);
    q.price=value(qt,3);
    q.previous=value(qt,4);
    if (!valid(q.previous)) q.previous=number(node,L"prec");
    d.open=value(qt,5);
    d.high=value(qt,33);
    d.low=value(qt,34);
    d.volume=value(qt,36);
    HString stamp;
    if (qt && SUCCEEDED(qt->GetStringAt(30,stamp.GetAddressOf()))) setUsTime(q,stamp.GetRawBuffer(NULL));
    readUsSeries(node,q,seriesVolume);
    return valid(q.price) && valid(q.previous);
}
bool usTextQuote(int id,HANDLE stop,Quote& q,Depth& d) {
    wchar_t path[128];
    swprintf_s(path,L"/q=%s&_=%I64d",id==Dow ? L"usDJI" : L"usIXIC",_time64(NULL));
    Object unused;
    std::string body;
    if (!download(L"qt.gtimg.cn",path,L"https://gu.qq.com/",stop,unused,NULL,&body)) return false;
    std::string prefix=id==Dow ? "v_usDJI=\"" : "v_usIXIC=\"";
    size_t pos=body.find(prefix);
    if (pos==std::string::npos) return false;
    pos+=prefix.size();
    size_t end=body.find('"',pos);
    if (end==std::string::npos) return false;
    double fields[37]={};
    for (int i=0;i<37 && pos<end;++i) {
        if (i>=3) fields[i]=strtod(body.c_str()+pos,NULL);
        size_t separator=body.find('~',pos);
        if (i==30 && separator<=end)
            setUsTime(q,std::wstring(body.begin()+pos,body.begin()+separator));
        if (separator>=end) break;
        pos=separator+1;
    }
    q.price=fields[3]; q.previous=fields[4];
    d.open=fields[5]; d.high=fields[33]; d.low=fields[34]; d.volume=fields[36];
    return valid(q.price) && valid(q.previous);
}
bool goldMinutes(HANDLE stop,Intraday& chart) {
    Object root;
    if (!download(L"www.sge.com.cn",L"/graph/quotations?instid=Au99.99",L"https://www.sge.com.cn/",stop,root)
        || text(root,L"heyue")!=L"Au99.99") return false;
    std::wstring stamp=digits(text(root,L"delaystr"));
    if (stamp.size()<12) return false;
    chart.day=dateOf(stamp);
    int end=_wtoi(stamp.substr(8,2).c_str())*60+_wtoi(stamp.substr(10,2).c_str());
    Array times=rows(root,L"times"),values=rows(root,L"data");
    if (!times || !values || !chart.day) return false;
    bool any=false;
    for (unsigned i=0;i<2000;++i) {
        HString raw;
        if (FAILED(times->GetStringAt(i,raw.GetAddressOf()))) break;
        std::wstring clock=digits(raw.GetRawBuffer(NULL));
        if (clock.size()<4) continue;
        int m=_wtoi(clock.substr(0,2).c_str())*60+_wtoi(clock.substr(2,2).c_str());
        if (m>=1440 || (m+240)%1440>(end+240)%1440) continue;
        int slot=goldSlot(m);
        double price=value(values,i);
        if (slot<0 || !valid(price)) continue;
        if (!valid(chart.previous)) chart.previous=price;
        chart.prices[slot]=price;
        any=true;
    }
    return any;
}
// Use the trading session attached to the returned samples. On weekends
// currentTradingPeriod can already refer to the following Monday.
struct Session {
    __time64_t start,end;
    void consider(const Object& period,const Array& times,unsigned n) {
        __time64_t a=__time64_t(number(period,L"start")),b=__time64_t(number(period,L"end"));
        if (a<=start || b<=a || b-a>390*60) return;
        for (unsigned i=0;i<n;++i) {
            double stamp=value(times,i);
            if (stamp>=a && stamp<=b) { start=a; end=b; return; }
        }
    }
};
bool tencentMinutes(HANDLE stop,Intraday& chart) {
    wchar_t code[9],path[160];
    swprintf_s(code,L"us%s",chart.symbol+2);
    std::replace(code,code+wcslen(code),L'-',L'.');
    swprintf_s(path,L"/appstock/app/UsMinute/query?code=%s&_=%I64d",code,_time64(NULL));
    Object root;
    if (!download(L"web.ifzq.gtimg.cn",path,L"https://gu.qq.com/",stop,root)) return false;
    Object node=child(child(root,L"data"),code);
    if (!node) return false;
    chart.previous=number(node,L"prec");
    if (!valid(chart.previous)) chart.previous=value(rows(child(node,L"qt"),code),4);
    if (!valid(chart.previous)) return false;
    Quote q={};
    UsVolume volumes={};
    readUsSeries(node,q,volumes,&chart);
    return chart.day>0;
}
bool usMinutes(HANDLE stop,Intraday& chart) {
    PCWSTR ticker=yahooTicker(chart.symbol);
    wchar_t path[128];
    swprintf_s(path,L"/v8/finance/chart/%s%s?range=1d&interval=1m",ticker[0]==L'^' ? L"%5E" : L"",ticker+(ticker[0]==L'^'));
    for (int host=0;host<2 && WaitForSingleObject(stop,0)==WAIT_TIMEOUT;++host) {
        Object root;
        if (!download(host ? L"query2.finance.yahoo.com" : L"query1.finance.yahoo.com",path,
                      L"https://finance.yahoo.com/",stop,root)) continue;
        Object data=first(rows(child(root,L"chart"),L"result")),meta=child(data,L"meta");
        if (text(meta,L"symbol")!=ticker) continue;
        Array times=rows(data,L"timestamp");
        Object series=first(rows(child(data,L"indicators"),L"quote"));
        Array prices=rows(series,L"close"),volumes=rows(series,L"volume");
        chart.previous=number(meta,L"chartPreviousClose");
        if (!valid(chart.previous)) chart.previous=number(meta,L"previousClose");
        if (!valid(chart.previous)) continue;
        if (!times || !prices) continue;
        unsigned n=0;
        double stamp=0;
        while (n<2000 && SUCCEEDED(times->GetNumberAt(n,&stamp))) ++n;
        Session session={};
        Array periods=rows(child(meta,L"tradingPeriods"),L"regular");
        if (!periods) periods=rows(meta,L"tradingPeriods");
        for (unsigned day=0;periods && day<32;++day) {
            Array entries;
            if (FAILED(periods->GetArrayAt(day,&entries))) break;
            for (unsigned j=0;j<16;++j) {
                Object entry;
                if (FAILED(entries->GetObjectAt(j,&entry))) break;
                session.consider(entry,times,n);
            }
        }
        session.consider(child(child(meta,L"currentTradingPeriod"),L"regular"),times,n);
        int offset=int(number(meta,L"gmtoffset"));
        if (!session.start && offset!=-14400 && offset!=-18000) continue;
        for (unsigned i=0;i<n;++i) {
            __time64_t seconds=__time64_t(value(times,i));
            double price=value(prices,i);
            if (!valid(price) || seconds<=0) continue;
            if (session.start && (seconds<session.start || seconds>session.end)) continue;
            // US regular trading hours fall on the same UTC calendar date.
            __time64_t clock=session.start ? session.start : seconds+offset;
            tm date={};
            if (_gmtime64_s(&date,&clock)) continue;
            int slot=session.start ? int((seconds-session.start)/60) : date.tm_hour*60+date.tm_min-570;
            if (slot<0 || slot>=391) continue;
            if (chart.day!=dayOf(date)) {
                ZeroMemory(chart.prices,sizeof(chart.prices));
                ZeroMemory(chart.volumes,sizeof(chart.volumes));
                chart.day=dayOf(date);
            }
            chart.prices[slot]=price;
            double volume=value(volumes,i);
            if (valid(volume)) chart.volumes[slot]=volume;
        }
        if (chart.day) return true;
    }
    return false;
}
}
bool crossMinutes(int id,HANDLE stop,Intraday& chart) {
    if (id==Gold) return goldMinutes(stop,chart);
    if (usStock(chart.symbol) && tencentMinutes(stop,chart)) return true;
    return WaitForSingleObject(stop,0)==WAIT_TIMEOUT && usMinutes(stop,chart);
}
namespace {
struct UsRequest {
    int id;
    std::wstring symbol;
    std::string tencent,sina;
    UsRequest(int slot,PCWSTR code) : id(slot),symbol(code),tencent("us"),sina("gb_") {
        for (PCWSTR p=code+2;*p;++p) {
            tencent+=*p==L'-' ? '.' : char(*p);
            sina+=*p==L'-' ? '$' : char(tolower(int(*p)));
        }
    }
};
typedef std::vector<std::string> Fields;
Fields fieldsFor(const std::string& body,const std::string& key,char delimiter) {
    Fields result;
    std::string prefix=key+"=\"";
    size_t pos=body.find(prefix);
    if (pos==std::string::npos) return result;
    pos+=prefix.size();
    size_t end=body.find('"',pos);
    if (end==std::string::npos) return result;
    std::istringstream input(body.substr(pos,end-pos));
    std::string field;
    while (std::getline(input,field,delimiter)) result.push_back(field);
    return result;
}
double amount(const Fields& fields,size_t i) {
    if (i>=fields.size()) return 0;
    double v=strtod(fields[i].c_str(),NULL);
    return valid(v) ? v : 0;
}
// Sina reports Eastern timestamps such as "Dec 17 09:15PM EST".
int easternDate(const std::string& stamp,int year,int month,int& hour) {
    char mon[4]={},ap[3]={};
    int day=0,minute=0;
    if (sscanf_s(stamp.c_str(),"%3s %d %d:%d%2s",mon,4u,&day,&hour,&minute,ap,3u)!=5 ||
        day<1 || day>31 || hour<1 || hour>12 || minute<0 || minute>59 ||
        (strcmp(ap,"AM") && strcmp(ap,"PM"))) return 0;
    hour=hour%12+(!strcmp(ap,"PM") ? 12 : 0);
    const char months[]="JanFebMarAprMayJunJulAugSepOctNovDec";
    const char* p=strstr(months,mon);
    if (!p || (p-months)%3) return 0;
    int m=int(p-months)/3+1;
    if (month==1 && m==12) --year;
    return year*10000+m*100+day;
}
bool stockSnapshot(const Fields& qt,const Fields& sn,Quote& q,Depth& d) {
    int regularHour=0;
    int today=beijingDay();
    int sinaDay=sn.size()>26 ? easternDate(sn[25],today/10000,today/100%100,regularHour) : 0;
    if (qt.size()>37) {
        std::wstring stamp(qt[30].begin(),qt[30].end());
        q.day=dateOf(stamp);
        setUsTime(q,stamp);
        q.price=amount(qt,3);
        q.previous=amount(qt,4);
        d.open=amount(qt,5);
        d.high=amount(qt,33);
        d.low=amount(qt,34);
        d.volume=amount(qt,36);
        q.turnover=amount(qt,37);
    }
    if (sinaDay && (sinaDay>q.day || !q.price || !q.previous)) {
        q.day=sinaDay;
        q.time[0]=0;
        q.price=amount(sn,1);
        q.previous=amount(sn,26);
        d.open=amount(sn,5);
        d.high=amount(sn,6);
        d.low=amount(sn,7);
        d.volume=amount(sn,10);
        q.turnover=amount(sn,30);
    }
    if (!q.price || !q.previous || q.day<20070101 || q.day>today) return false;
    if (sinaDay==q.day) {
        if (!q.turnover) q.turnover=amount(sn,30);
        if (!d.volume) d.volume=amount(sn,10);
        int hour=0;
        __time64_t stamp=__time64_t(amount(sn,37)),now=_time64(NULL);
        // Exclude pre-market and ordinary post-market trades from the night column.
        if (stamp>now-3600 && stamp<=now+60 && easternDate(sn[24],today/10000,today/100%100,hour)
            && (hour>=20 || hour<4) && fabs(amount(sn,1)-q.price)<0.011) {
            d.overnight=amount(sn,21);
            d.overnightTime=stamp;
        }
    }
    return true;
}
}
void ChartWorker::runUsStocks() {
    // Batch delayed watch-list snapshots separately from chart and XMD requests.
    ULONGLONG next[Capacity]={};
    Symbols symbols={};
    do {
        sync(symbols,next);
        std::vector<UsRequest> batch;
        std::string qt="/q=",sn="/list=";
        ULONGLONG now=GetTickCount64();
        for (int i=Fixed;i<symbols.count && batch.size()<40;++i) {
            PCWSTR code=symbols.codes[i];
            if (!usStock(code) || !validSymbol(code) || next[i]>now) continue;
            if (!batch.empty()) { qt+=','; sn+=','; }
            batch.push_back(UsRequest(i,code));
            qt+=batch.back().tencent;
            sn+=batch.back().sina;
            next[i]=now+60000;
        }
        if (batch.empty()) continue;
        Object unused;
        std::string regular,extended;
        download(L"qt.gtimg.cn",std::wstring(qt.begin(),qt.end()).c_str(),L"https://gu.qq.com/",stop,unused,NULL,&regular);
        if (WaitForSingleObject(stop,0)!=WAIT_TIMEOUT) break;
        download(L"hq.sinajs.cn",std::wstring(sn.begin(),sn.end()).c_str(),L"https://finance.sina.com.cn/",stop,unused,NULL,&extended);
        for (size_t i=0;i<batch.size();++i) {
            const UsRequest& r=batch[i];
            Quote q={};
            Depth d={};
            if (!stockSnapshot(fieldsFor(regular,"v_"+r.tencent,'~'),fieldsFor(extended,"hq_str_"+r.sina,','),q,d)) continue;
            Lock lock(mutex);
            Snapshot& s=view->snapshot;
            if (r.symbol!=s.codes[r.id] || s.rows[r.id].day>q.day) continue;
            identify(q,s,r.id);
            s.rows[r.id]=q;
            s.depth[r.id]=d;
        }
        SetEvent(changed);
    } while (WaitForSingleObject(stop,1000)==WAIT_TIMEOUT);
}
void ChartWorker::runQuotes() {
    HRESULT hr=RoInitialize(RO_INIT_MULTITHREADED);
    while (WaitForSingleObject(stop,0)==WAIT_TIMEOUT) {
        ULONGLONG start=GetTickCount64();
        for (int id=Gold;id<Fixed && WaitForSingleObject(stop,0)==WAIT_TIMEOUT;++id) {
            int requestDay=beijingDay();
            Quote quote={};
            Depth depth={};
            UsVolume seriesVolume={};
            bool ok=id==Gold ? goldQuote(stop,quote,depth) : usQuote(id,stop,quote,depth,seriesVolume);
            if (!ok && id!=Gold && WaitForSingleObject(stop,0)==WAIT_TIMEOUT)
                ok=usTextQuote(id,stop,quote,depth);
            __time64_t now=_time64(NULL)+28800;
            tm local={};
            _gmtime64_s(&local,&now);
            quote.day=dayOf(local);
            if (id==Gold) wcsftime(quote.time,_countof(quote.time),L"%H:%M:%S",&local);
            quote.fresh=ok;
            {
                Lock lock(mutex);
                if (requestDay!=quote.day || quote.day!=beijingDay()) continue;
                if (id!=Gold && seriesVolume.day) {
                    UsVolume& saved=view->usVolume[id-Dow];
                    bool different=seriesVolume.day>saved.day;
                    if (different) saved=seriesVolume;
                    else if (seriesVolume.day==saved.day) {
                        for (int i=0;i<UsIntervals;++i)
                            if (seriesVolume.bars[i]>0 && seriesVolume.bars[i]!=saved.bars[i]) {
                                saved.bars[i]=seriesVolume.bars[i];
                                different=true;
                            }
                    }
                    if (different) ++view->minuteRevision[id];
                }
                if (ok) {
                    identify(quote,view->snapshot,id);
                    view->snapshot.rows[id]=quote;
                    view->snapshot.depth[id]=depth;
                } else view->snapshot.rows[id].fresh=false;
            }
            SetEvent(changed);
        }
        ULONGLONG elapsed=GetTickCount64()-start;
        if (WaitForSingleObject(stop,elapsed<20000 ? DWORD(20000-elapsed) : 1000)!=WAIT_TIMEOUT) break;
    }
    if (SUCCEEDED(hr)) RoUninitialize();
}
}
