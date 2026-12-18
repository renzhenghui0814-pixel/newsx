#define NOMINMAX
#include "market_client.h"
#include <algorithm>
#include "market_store.h"
#include "catalog.h"
#include <shlobj.h>

namespace market {
Client::Client() : job_(NULL),process_(NULL),mapping_(NULL),mutex_(NULL),
    changed_(NULL),stop_(NULL),request_(NULL),command_(NULL),historyRequest_(NULL),catalogRequest_(NULL),selected_(NULL),shared_(NULL),hotRequest_(NULL),newsRequest_(NULL),watchRequest_(NULL),logoRequest_(NULL),commands_(NULL) {
    reset();
}
void Client::reset() {
    ZeroMemory(&requestedLogos_,sizeof(requestedLogos_));
    logoRevision_=0;
    ZeroMemory(minuteRevision_,sizeof(minuteRevision_));
    ZeroMemory(minutes_,sizeof(minutes_));
    ZeroMemory(&bars_,sizeof(bars_));
    ZeroMemory(&hot_,sizeof(hot_));
    ZeroMemory(&news_,sizeof(news_));
    initialize(symbols_);
    listEdited_=false;
    for (int i=0;i<Capacity;++i) names_[i].clear();
    ready_=false;
    state_=Starting;
    ZeroMemory(&catalog_,sizeof(catalog_));
    ZeroMemory(&history_,sizeof(history_));
    history_.id=-1;
    wchar_t path[MAX_PATH];
    if (SUCCEEDED(SHGetFolderPathW(NULL,CSIDL_APPDATA,NULL,0,path)))
        directory_=std::wstring(path)+L"\\NewsXWin32";
}
Client::~Client() { stop(); }

void Client::readCatalogNames() {
    CatalogView catalog;
    if (directory_.empty()) return;
    catalog.open(directory_);
    for (int i=Fixed;i<symbols_.count;++i) {
        if (!symbols_.codes[i][0]) continue;
        PCWSTR name=catalog.nameOf(symbols_.codes[i]);
        if (*name && (!usStock(symbols_.codes[i]) || chinese(name) || !chinese(names_[i].c_str()))) names_[i]=name;
    }
}

bool Client::start() {
    reset();
    // Show the saved watch list even if the feed has not started yet.
    {
        Settings config;
        Symbols saved;
        initialize(saved);
        if (load(config,saved)) {
            symbols_=saved;
            for (int i=Fixed;i<symbols_.count;++i) {
                auto it=config.names.find(symbols_.codes[i]);
                if (it!=config.names.end()) names_[i]=it->second;
            }
            readCatalogNames();
        }
    }
    state_=StartError;
    wchar_t path[MAX_PATH];
    DWORD n=GetModuleFileNameW(NULL,path,MAX_PATH);
    if (!n || n>=MAX_PATH) return false;
    std::wstring dir(path,n);
    dir.resize(dir.find_last_of(L'\\')+1);
    std::wstring exe=dir+L"worker\\newsx-xmd.exe";

    job_=CreateJobObjectW(NULL,NULL);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits={};
    limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!job_ || !SetInformationJobObject(job_,JobObjectExtendedLimitInformation,&limits,sizeof(limits))) return false;

    SECURITY_ATTRIBUTES sa={sizeof(sa),NULL,TRUE};
    mapping_=CreateFileMappingW(INVALID_HANDLE_VALUE,&sa,PAGE_READWRITE,0,sizeof(Channel),NULL);
    mutex_=CreateMutexW(&sa,FALSE,NULL);
    changed_=CreateEventW(&sa,TRUE,FALSE,NULL);
    stop_=CreateEventW(&sa,TRUE,FALSE,NULL);
    request_=CreateEventW(&sa,FALSE,FALSE,NULL);
    historyRequest_=CreateEventW(&sa,FALSE,FALSE,NULL);
    catalogRequest_=CreateEventW(&sa,FALSE,FALSE,NULL);
    hotRequest_=CreateEventW(&sa,FALSE,FALSE,NULL);
    newsRequest_=CreateEventW(&sa,FALSE,FALSE,NULL);
    logoRequest_=CreateEventW(&sa,FALSE,FALSE,NULL);
    watchRequest_=CreateEventW(&sa,FALSE,FALSE,NULL);
    command_=CreateFileMappingW(INVALID_HANDLE_VALUE,&sa,PAGE_READWRITE,0,sizeof(Commands),NULL);
    if (!logoRequest_ || !hotRequest_ || !newsRequest_ || !watchRequest_ || !mapping_ || !mutex_ || !changed_ || !stop_ || !request_ || !command_ || !historyRequest_ || !catalogRequest_) return false;
    commands_=static_cast<Commands*>(MapViewOfFile(command_,FILE_MAP_WRITE,0,0,sizeof(Commands)));
    if (!commands_) return false;
    commands_->newsFirst=-1;
    selected_=commands_->selected;
    selected_[0]=selected_[1]=-1;
    shared_=static_cast<const Channel*>(MapViewOfFile(mapping_,FILE_MAP_READ,0,0,sizeof(Channel)));
    if (!shared_) return false;

    wchar_t args[2*MAX_PATH];
    swprintf_s(args,L"\"%s\" %p %p %p %p %p %p %p %p %p %p %p %p %u",exe.c_str(),mapping_,mutex_,changed_,stop_,request_,command_,historyRequest_,catalogRequest_,watchRequest_,newsRequest_,hotRequest_,logoRequest_,Version);
    STARTUPINFOW si={};
    si.cb=sizeof(si);
    PROCESS_INFORMATION pi={};
    if (!CreateProcessW(exe.c_str(),args,NULL,NULL,TRUE,CREATE_SUSPENDED|CREATE_NO_WINDOW,
                        NULL,dir.c_str(),&si,&pi)) return false;
    bool ok=AssignProcessToJobObject(job_,pi.hProcess) && ResumeThread(pi.hThread)!=DWORD(-1);
    CloseHandle(pi.hThread);
    if (!ok) {
        TerminateProcess(pi.hProcess,1); // Still suspended, no SDK code has run.
        CloseHandle(pi.hProcess);
        return false;
    }
    process_=pi.hProcess;
    state_=Starting;
    return true;
}

void Client::select(int id,Period period) {
    if (!process_ || !selected_) return;
    if (id>=data().count) return;
    InterlockedExchange(selected_+1,id<0 ? -1 : id*4+period);
    if (id<0 || period==Minute) history_.id=-1;
    else if (history_.id!=id) {
        { Lock lock(mutex_); if (!wcscmp(symbols_.codes[id],shared_->snapshot.codes[id])) history_=shared_->history[id]; else ZeroMemory(&history_,sizeof(history_)); }
        history_.id=id;
        if (!history_.revision && !directory_.empty()) {
            for (int p=Daily;p<=Monthly;++p)
                history_.counts[p]=barCountOnDisk(chartPath(directory_,data().codes[id],Period(p)));
        }
    }
    SetEvent(historyRequest_);
    InterlockedExchange(selected_,id);
    SetEvent(request_);
}

unsigned Client::requestArticle(LONGLONG id) {
    if (!commands_ || !process_) return 0;
    unsigned serial;
    {
        Lock lock(mutex_);
        commands_->articleId=id;
        serial=++commands_->articleRequest;
    }
    SetEvent(newsRequest_);
    return serial;
}
void Client::requestHot(int minutes) {
    if (!process_ || !commands_) return;
    if (minutes) InterlockedExchange(&commands_->hotMinutes,minutes);
    else InterlockedExchange(&commands_->hotRefresh,1);
    SetEvent(hotRequest_);
}
void Client::requestNews(int first,bool refresh,int minutes) {
    if (!commands_ || !process_) return;
    LONG previous=InterlockedExchange(&commands_->newsFirst,first);
    if (refresh) InterlockedExchange(&commands_->newsRefresh,1);
    if (minutes) InterlockedExchange(&commands_->newsMinutes,minutes);
    if (first!=previous || refresh || minutes) SetEvent(newsRequest_);
}
bool Client::requestCatalog(bool force) {
    if (!process_ || !selected_ || catalog_.state==CatalogBusy) return false;
    if (InterlockedCompareExchange(selected_+2,force ? 2 : 1,0)!=0) return false;
    catalog_.state=CatalogBusy;
    return SetEvent(catalogRequest_)!=FALSE;
}

void Client::requestLogos(const LogoList& list) {
    if (!process_ || !commands_ || !memcmp(&list,&requestedLogos_,sizeof(list))) return;
    requestedLogos_=list;
    { Lock lock(mutex_); commands_->logos=list; }
    SetEvent(logoRequest_);
}
bool Client::refresh() {
    if (!process_) return false;
    bool updated=false,readNames=false;
    if (WaitForSingleObject(changed_,0)==WAIT_OBJECT_0) {
        DWORD result=WaitForSingleObject(mutex_,0);
        if (result==WAIT_OBJECT_0 || result==WAIT_ABANDONED) {
            ResetEvent(changed_);
            if (result==WAIT_OBJECT_0 && shared_->snapshot.version==Version) {
                if (!ready_ && !listEdited_) {
                    const Symbols& incoming=shared_->snapshot;
                    for (int i=Fixed;i<incoming.count;++i) {
                        if (wcscmp(incoming.codes[i],symbols_.codes[i])) {
                            names_[i].clear();
                            readNames=true;
                        }
                    }
                    symbols_=incoming;
                }
                if ((shared_->catalog.state==CatalogDone || shared_->catalog.state==CatalogFailed) && shared_->catalog.revision!=catalog_.revision)
                    readNames=true;
                ready_=true;
                state_=shared_->snapshot.state;
                catalog_=shared_->catalog;
                news_=shared_->news;
                logoRevision_=shared_->logoRevision;
                memcpy(minuteRevision_,shared_->minuteRevision,sizeof(minuteRevision_));
                hot_=shared_->hot;
                int id=history_.id;
                if (id>=0 && !wcscmp(symbols_.codes[id],shared_->snapshot.codes[id]) && shared_->history[id].revision) history_=shared_->history[id];
            }
            else state_=StartError;
            ReleaseMutex(mutex_);
            updated=true;
        } else SetEvent(changed_);
    }
    if (readNames) readCatalogNames();
    if (WaitForSingleObject(process_,0)==WAIT_OBJECT_0) {
        CloseHandle(process_);
        process_=NULL;
        state_=Stopped;
        return true;
    }
    return updated;
}

// Stable slots let the UI append immediately while XMD changes its subscriptions.
void Client::watchList(const Symbols& list,PCWSTR name) {
    Symbols next;
    initialize(next);
    next.count=symbols_.count;
    for (int i=Fixed;i<symbols_.count;++i) {
        int id=list.find(symbols_.codes[i]);
        if (id>=0 && list.watched(id)) wcscpy_s(next.codes[i],symbols_.codes[i]);
    }
    listEdited_=true;
    for (int i=0;i<list.watchCount;++i) {
        PCWSTR code=list.codes[list.watch[i]];
        int slot=next.find(code);
        if (slot<0) {
            slot=Fixed;
            while (slot<Capacity && next.codes[slot][0]) ++slot;
            if (slot>=Capacity) return;
            wcscpy_s(next.codes[slot],code);
            if (slot>=next.count) next.count=slot+1;
            names_[slot]=name;
        }
        next.watch[i]=slot;
        next.favorite[i]=list.favorite[i];
        ++next.watchCount;
    }
    for (int i=Fixed;i<next.count;++i)
        if (!next.codes[i][0]) names_[i].clear();
    bars_.period=Minute;
    symbols_=next;
    if (!process_ || !commands_) return;
    { Lock lock(mutex_); commands_->list=next; }
    SetEvent(watchRequest_);
}
Quote Client::quote(int id,Depth* depth) const {
    Quote q={};
    if (depth) ZeroMemory(depth,sizeof(*depth));
    if (id<0 || id>=data().count) return q;
    if (!ready_) identify(q,symbols_,id);
    else {
        Lock lock(mutex_);
        if (!wcscmp(symbols_.codes[id],shared_->snapshot.codes[id])) {
            q=shared_->snapshot.rows[id];
            if (!usStock(q.symbol) && q.day!=beijingDay()) clearPrices(q);
            else if (depth) *depth=shared_->snapshot.depth[id];
        } else identify(q,symbols_,id);
    }
    if ((id==Dow || id==Nasdaq) && valid(q.price) && !q.time[0]) {
        // Prefer the last published minute to the local polling clock.
        const Intraday& series=minute(id);
        for (int i=slots(q.symbol)-1;i>=0;--i) {
            if (!valid(series.prices[i])) continue;
            int m=clockMinute(q.symbol,i,series.day);
            swprintf_s(q.time,L"%02d:%02d:00",m/60,m%60);
            break;
        }
    }
    if (cross(id) && state_==Stopped) q.fresh=false;
    if (!q.name[0] && !names_[id].empty()) wcsncpy_s(q.name,names_[id].c_str(),_TRUNCATE);
    if (usStock(q.symbol) && !chinese(q.name)) {
        // Keep the original directory name intact for English search.
        const wchar_t* suffixes[]={L" - ",L" Common Stock",L" Ordinary Shares",L" American Depositary",L" Class "};
        for (int i=0;i<int(_countof(suffixes));++i) {
            wchar_t* pos=wcsstr(q.name,suffixes[i]);
            if (pos && pos>q.name) *pos=0;
        }
    }
    return q;
}
Quote Client::latest() const {
    if (!ready_) return quote(0);
    Lock lock(mutex_);
    Quote q=shared_->snapshot.rows[shared_->snapshot.latest];
    if (q.day!=beijingDay()) clearPrices(q);
    return q;
}
Breadth Client::breadth(int id) const {
    Breadth b={};
    if (ready_ && id>=0 && id<data().count) {
        Lock lock(mutex_);
        if (!wcscmp(symbols_.codes[id],shared_->snapshot.codes[id])) b=shared_->breadth[id];
    }
    if (b.day && b.day!=beijingDay()) b.state=Unavailable;
    return b;
}
const Intraday& Client::minute(int id) const {
    static const Intraday empty={};
    if (id<0 || id>=data().count || !*data().codes[id] || directory_.empty()) return empty;
    PCWSTR code=data().codes[id];
    const int day=cross(id) || american(code) ? 0 : beijingDay();
    MinuteCache& entry=minutes_[id<Fixed ? id : Fixed];
    Intraday& result=entry.data;
    if (entry.day==day && entry.revision==minuteRevision_[id] && !wcscmp(result.symbol,code)) return result;
    entry.day=day;
    entry.revision=minuteRevision_[id];
    ZeroMemory(&result,sizeof(result));
    wcscpy_s(result.symbol,code);
    result.day=day;
    ChartState state=Loading;
    if (ready_) { Lock lock(mutex_); if (!wcscmp(symbols_.codes[id],shared_->snapshot.codes[id])) state=shared_->minutes[id]; }
    if (readMinute(chartPath(directory_,result.symbol,Minute),result)) {
        // The quote worker may finish after the chart file was written.
        if (ready_ && (id==Dow || id==Nasdaq)) {
            Lock lock(mutex_);
            shared_->usVolume[id-Dow].apply(result);
        }
        if (state==Ready) result.state=Ready;
    } else if (state!=Loading) result.state=Unavailable;
    return result;
}
const BarWindow* Client::bars(Period p,int first,int last) const {
    if (history_.id<0 || history_.id>=symbols_.count || p<Daily || p>Monthly ||
        first<0 || first>last || last>=barCount(p)) return NULL;
    PCWSTR code=symbols_.codes[history_.id];
    const int start=first>29 ? first-29 : 0;
    if (bars_.period==p && bars_.revision==history_.revision && !wcscmp(bars_.symbol,code) &&
        bars_.data.start<=start && bars_.last>=last) return &bars_.data;
    bars_.period=Minute; // A failed or partial read must not leave a valid cache key.
    // Use spare capacity on either side so small pans stay in memory.
    const int capacity=int(_countof(bars_.data.rows));
    int begin=start-(capacity-(last-start+1))/2;
    begin=std::max(0,std::min(begin,barCount(p)-capacity));
    int end=std::min(barCount(p)-1,begin+capacity-1);
    if (!readBars(p,begin,end,bars_.data)) return NULL;
    wcscpy_s(bars_.symbol,code);
    bars_.revision=history_.revision;
    bars_.period=p;
    bars_.last=end;
    return &bars_.data;
}
bool Client::readBars(Period p,int first,int last,BarWindow& window) const {
    if (history_.id<0 || directory_.empty() || first<0 || first>last || last>=barCount(p)) return false;
    window.start=first;
    int count=last-window.start+1;
    if (count>int(_countof(window.rows))) return false;
    std::wstring path=chartPath(directory_,data().codes[history_.id],p);
    HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,NULL,
                            OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    if (file==INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER offset;
    offset.QuadPart=sizeof(DWORD)+window.start*sizeof(Bar);
    DWORD bytes=DWORD(count*sizeof(Bar)),got=0;
    bool ok=SetFilePointerEx(file,offset,NULL,FILE_BEGIN) &&
            ReadFile(file,window.rows,bytes,&got,NULL) && got==bytes;
    CloseHandle(file);
    if (!ok) return false;
    for (int i=0;i<count;++i) {
        const Bar& b=window.rows[i];
        if (!valid(b.open) || !valid(b.close) || !valid(b.high) || !valid(b.low) ||
            b.high<b.low || !_finite(b.volume) || b.volume<0 || (i && b.day<=window.rows[i-1].day)) return false;
    }
    return true;
}
void Client::stop() {
    ready_=false;
    if (stop_) SetEvent(stop_);
    if (process_ && WaitForSingleObject(process_,1200)==WAIT_TIMEOUT) {
        TerminateJobObject(job_,0);
        WaitForSingleObject(process_,300);
    }
    if (shared_) UnmapViewOfFile(shared_);
    shared_=NULL;
    if (commands_) UnmapViewOfFile(commands_);
    commands_=NULL;
    selected_=NULL;
    HANDLE* handles[]={&job_,&process_,&mapping_,&mutex_,&changed_,&stop_,&request_,&command_,&historyRequest_,&catalogRequest_,&watchRequest_,&newsRequest_,&hotRequest_,&logoRequest_};
    for (size_t i=0;i<_countof(handles);++i) {
        if (*handles[i]) CloseHandle(*handles[i]);
        *handles[i]=NULL;
    }
}
}
