#pragma once
#include <windows.h>
#include <float.h>
#include <ctime>

namespace market {
const unsigned Version=0x4E58000D;
const int Indices=3, Gold=3, Dow=4, Nasdaq=5, Fixed=6, MaxWatch=256, Capacity=MaxWatch+Fixed;
enum State { Starting, NoFront, Connecting, Subscribed, Disconnected, LoginError,
             SubscriptionError, StartError, Stopped, InvalidConfig };

inline int beijingDay(DWORD* untilMidnight=NULL) {
    __time64_t now=_time64(NULL)+28800;
    if (untilMidnight) *untilMidnight=DWORD(86400-now%86400)*1000;
    tm date={};
    _gmtime64_s(&date,&now);
    return (date.tm_year+1900)*10000+(date.tm_mon+1)*100+date.tm_mday;
}

// Fixed-size records only. No process-local pointers, SDK objects or STL types.
struct Quote {
    wchar_t symbol[9], name[81], time[9];
    int day;
    double price, previous, turnover;
    bool fresh;
};
// Symbol and display name survive the session boundary.
inline void clearPrices(Quote& q) {
    ZeroMemory(q.time,sizeof(q.time));
    q.day=0;
    q.price=q.previous=q.turnover=0;
    q.fresh=false;
}
struct Level { double price, size; };
struct Depth {
    double open, high, low, volume, upper, lower;
    Level bids[5], asks[5];
    double overnight;
    __time64_t overnightTime;
};
inline bool cross(int id) { return id>=Gold && id<Fixed; }
inline bool gold(PCWSTR code) { return !wcscmp(code,L"AU9999"); }
inline bool american(PCWSTR code) { return !wcsncmp(code,L"US",2); }
inline bool usIndex(PCWSTR code) { return !wcscmp(code,L"USDJI") || !wcscmp(code,L"USIXIC"); }
inline bool usStock(PCWSTR code) { return american(code) && !usIndex(code); }
inline bool validTicker(PCWSTR ticker) {
    size_t n=wcslen(ticker);
    if (!n || n>6 || ticker[0]<L'A' || ticker[0]>L'Z' || ticker[n-1]==L'-') return false;
    for (size_t i=1;i<n;++i)
        if ((ticker[i]<L'A' || ticker[i]>L'Z') && (ticker[i]!=L'-' || ticker[i-1]==L'-')) return false;
    return true;
}
inline bool validSymbol(PCWSTR code) {
    if (american(code)) return validTicker(code+2);
    return wcslen(code)==8 && (!wcsncmp(code,L"SH",2) || !wcsncmp(code,L"SZ",2) ||
        !wcsncmp(code,L"BJ",2)) && wcsspn(code+2,L"0123456789")==6;
}
inline PCWSTR yahooTicker(PCWSTR code) {
    return !wcscmp(code,L"USDJI") ? L"^DJI" : !wcscmp(code,L"USIXIC") ? L"^IXIC" : code+2;
}
inline int venue(PCWSTR code) {
    return american(code) ? 4 : code[0]==L'B' ? 3 : code[1]==L'H' ? 1 : 2;
}
const int Minutes=663;
inline int slots(PCWSTR code) { return gold(code) ? Minutes : american(code) ? 391 : 242; }
// US regular trading hours fall entirely on one side of a DST transition.
// Use the session date, not today's offset (weekends and cached charts).
inline int usOpenBeijing(int day) {
    tm date={};
    date.tm_year=day/10000-1900;
    date.tm_mon=day/100%100-1;
    date.tm_mday=day%100;
    if (_mkgmtime64(&date)<0) return 1350;
    int month=date.tm_mon+1,lastSunday=date.tm_mday-date.tm_wday;
    bool summer=(month>3 && month<11) || (month==3 && lastSunday>=8) ||
                (month==11 && lastSunday<1);
    return summer ? 1290 : 1350;
}
inline int clockMinute(PCWSTR code,int i,int day) {
    if (gold(code)) return i<391 ? (1200+i)%1440 : i<542 ? 540+i-391 : 810+i-542;
    if (american(code)) return (usOpenBeijing(day)+i)%1440;
    return i<=120 ? 570+i : 780+i-121;
}
inline int goldSlot(int m) {
    if (m<0 || m>=1440) return -1;
    return m>=1200 || m<=150 ? (m+240)%1440 :
           m>=540 && m<=690 ? m-540+391 : m>=810 && m<=930 ? m-810+542 : -1;
}
// Both 11:30 and 13:00 have their own slot.
inline int minuteSlot(int hour,int minute) {
    if (minute<0 || minute>=60) return -1;
    int time=hour*60+minute;
    if (time>=570 && time<=690) return time-570;
    if (time>=780 && time<=900) return time-780+121;
    return -1;
}
enum ChartState { Loading, Cached, Ready, Unavailable };
struct Intraday {
    wchar_t symbol[9];
    int day;
    ChartState state;
    bool east, saveFailed;
    double previous, prices[Minutes], volumes[Minutes];
};
struct Symbols {
    int count,watchCount;
    int watch[MaxWatch];
    bool favorite[MaxWatch];
    wchar_t codes[Capacity][9];
    bool watched(int id) const {
        for (int i=0;i<watchCount;++i) if (watch[i]==id) return true;
        return false;
    }
    int find(const wchar_t* symbol) const {
        for (int i=0;i<count;++i)
            if (!wcscmp(codes[i],symbol)) return i;
        return -1;
    }
};
struct LogoList {
    int count;
    wchar_t codes[16][9];
};
struct Commands {
    LogoList logos;
    LONGLONG articleId;
    unsigned articleRequest;
    LONG selected[3];
    LONG newsRefresh,newsFirst,newsMinutes,hotRefresh,hotMinutes;
    Symbols list;
};
struct Snapshot : Symbols {
    unsigned version;
    State state;
    int latest;
    Quote rows[Capacity];
    Depth depth[Capacity];
};
enum Period { Minute, Daily, Weekly, Monthly };
struct Bar {
    int day;
    double open, high, low, close, volume, amount;
};
const int MaxBars=49152;
struct HistoryInfo {
    unsigned revision;
    int id, counts[4];
    ChartState state;
    bool east, saveFailed;
};
enum Provider { Auto, Tencent, Eastmoney };
struct Breadth {
    int up, flat, down, day;
    ChartState state;
};
enum CatalogState { CatalogIdle, CatalogBusy, CatalogDone, CatalogFailed };
struct CatalogStatus {
    CatalogState state;
    unsigned revision;
    int group, page, pages;
    wchar_t error[76];
};
struct NewsStatus {
    unsigned revision,covers;
    unsigned articleRequest,articleImages;
    bool articleFailed,articleComplete;
    int minutes;
    bool busy,failed;
};
struct HotStatus {
    unsigned revision;
    int minutes;
    bool busy,failed;
};
// 391 price timestamps bound 390 one-minute volume intervals.
const int UsIntervals=390;
struct UsVolume {
    int day;
    double bars[UsIntervals];
    void apply(Intraday& chart) const {
        if (!day || day!=chart.day) return;
        for (int i=0;i<UsIntervals;++i)
            if (bars[i]>0) chart.volumes[i]=bars[i];
    }
};
struct Channel {
    unsigned logoRevision;
    UsVolume usVolume[2];
    HotStatus hot;
    NewsStatus news;
    CatalogStatus catalog;
    Breadth breadth[Capacity];
    Snapshot snapshot;
    ChartState minutes[Capacity];
    unsigned minuteRevision[Capacity];
    HistoryInfo history[Capacity];
};
inline bool valid(double value) { return _finite(value) && value>0 && value<1e15; }
inline void initialize(Symbols& s) {
    ZeroMemory(&s,sizeof(s));
    s.count=Fixed;
    wcscpy_s(s.codes[0],L"SH000001");
    wcscpy_s(s.codes[1],L"SZ399001");
    wcscpy_s(s.codes[2],L"SZ399006");
    wcscpy_s(s.codes[Gold],L"AU9999");
    wcscpy_s(s.codes[Dow],L"USDJI");
    wcscpy_s(s.codes[Nasdaq],L"USIXIC");
}
inline void identify(Quote& q,const Symbols& symbols,int id) {
    wcscpy_s(q.symbol,symbols.codes[id]);
    const wchar_t* names[]={L"上证指数",L"深证成指",L"创业板指",L"现货黄金",L"道指",L"纳指"};
    if (id<Fixed) wcscpy_s(q.name,names[id]);
}
class Lock {
    HANDLE held_;
    Lock(const Lock&);
    Lock& operator=(const Lock&);
public:
    explicit Lock(HANDLE mutex) : held_(NULL) {
        DWORD r=WaitForSingleObject(mutex,INFINITE);
        if (r==WAIT_OBJECT_0 || r==WAIT_ABANDONED) held_=mutex;
    }
    ~Lock() { if (held_) ReleaseMutex(held_); }
};
}
