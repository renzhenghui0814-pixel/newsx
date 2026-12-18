#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "market_store.h"
#include "intraday.h"
#include "catalog.h"
#include "news.h"
#include "stock_logo.h"
#include <imm.h>
#pragma comment(lib,"imm32.lib")
#include <thread>
#include <roapi.h>
#include <algorithm>
#pragma warning(push)
#pragma warning(disable:4100 4819)
#include <TORATstpXMdApi.h>
#pragma warning(pop)

namespace market {
using namespace TORALEV1API;
namespace {
template<size_t N,size_t M>
void decode(wchar_t (&dest)[N],const char (&src)[M]) {
    size_t len=strnlen_s(src,M);
    while (len && src[len-1]==' ') --len;
    int n=MultiByteToWideChar(936,0,src,int(len),dest,N-1);
    dest[n]=0;
}
int tradingDay(const char* day) {
    int value=0;
    for (int i=0;i<8;++i) {
        if (day[i]<'0' || day[i]>'9') return 0;
        value=value*10+day[i]-'0';
    }
    return value;
}
class Feed : public CTORATstpXMdSpi {
    CTORATstpXMdApi* api_;
    Feed(const Feed&);
    Feed& operator=(const Feed&);
    Snapshot& data_;
    HANDLE mutex_;
    HANDLE wake_;
    bool namesDirty_;
    void status(State state) {
        Lock lock(mutex_);
        data_.state=state;
        SetEvent(wake_);
        if (state==Disconnected || state==Connecting)
            for (int i=0;i<data_.count;++i) if (!cross(i)) data_.rows[i].fresh=false;
    }
    void OnFrontConnected() override {
        status(Connecting);
        CTORATstpReqUserLoginField request={};
        if (api_->ReqUserLogin(&request,1)) status(LoginError);
    }
    void OnFrontDisconnected(int) override { status(Disconnected); }
    void OnRspUserLogin(CTORATstpRspUserLoginField*,CTORATstpRspInfoField* info,int) override {
        if (info && info->ErrorID) { status(LoginError); return; }
        Symbols current;
        { Lock lock(mutex_); data_.state=Subscribed; current=data_; }
        SetEvent(wake_);
        for (int i=0;i<current.count;++i)
            if (!cross(i)) subscribe(current.codes[i],true);
    }
    void subscribe(PCWSTR symbol,bool enable) {
        if (!api_ || !*symbol || american(symbol)) return;
        char code[7]={};
        for (int j=0;j<6;++j) code[j]=char(symbol[j+2]);
        char* ids[]={code};
        char exchange=symbol[0]==L'B' ? '4' : symbol[1]==L'H' ? '1' : '2';
        int rc=enable ? api_->SubscribeMarketData(ids,1,exchange) : api_->UnSubscribeMarketData(ids,1,exchange);
        if (rc) status(SubscriptionError);
    }
    void OnRspSubMarketData(CTORATstpSpecificSecurityField*,CTORATstpRspInfoField* info) override {
        if (info && info->ErrorID) status(SubscriptionError);
    }
    void OnRtnMarketData(CTORATstpMarketDataField* d) override {
        if (!d) return;
        const wchar_t* prefix=d->ExchangeID=='1' ? L"SH" : d->ExchangeID=='2' ? L"SZ" :
                              d->ExchangeID=='4' ? L"BJ" : NULL;
        if (!prefix) return;
        wchar_t code[32],symbol[9];
        decode(code,d->SecurityID);
        if (wcslen(code)!=6) return;
        swprintf_s(symbol,L"%s%s",prefix,code);

        int day=tradingDay(d->TradingDay);
        wchar_t time[9];
        decode(time,d->UpdateTime);
        Lock lock(mutex_);
        int id=data_.find(symbol);
        if (id<0) return;
        Quote& q=data_.rows[id];
        bool current=day==beijingDay();
        // A replay can supply a missing name without restoring yesterday's prices.
        if (id>=Fixed && d->SecurityName[0] && (current || !q.name[0])) {
            wchar_t name[81]={};
            decode(name,d->SecurityName);
            if (*name && wcscmp(name,q.name)) {
                wcscpy_s(q.name,name);
                namesDirty_=true;
                SetEvent(wake_);
            }
        }
        if (!current || (!valid(d->LastPrice) && !valid(d->BidPrice1) && !valid(d->AskPrice1))) return;
        if (day==q.day && *time && wcscmp(time,q.time)<0) return;
        Depth& depth=data_.depth[id];
        depth.open=valid(d->OpenPrice) ? d->OpenPrice : 0;
        depth.high=valid(d->HighestPrice) ? d->HighestPrice : 0;
        depth.low=valid(d->LowestPrice) ? d->LowestPrice : 0;
        depth.volume=valid(double(d->Volume)) ? double(d->Volume) : 0;
        depth.upper=valid(d->UpperLimitPrice) ? d->UpperLimitPrice : 0;
        depth.lower=valid(d->LowerLimitPrice) ? d->LowerLimitPrice : 0;
        const double bids[]={d->BidPrice1,d->BidPrice2,d->BidPrice3,d->BidPrice4,d->BidPrice5};
        const double asks[]={d->AskPrice1,d->AskPrice2,d->AskPrice3,d->AskPrice4,d->AskPrice5};
        const double bidSizes[]={double(d->BidVolume1),double(d->BidVolume2),double(d->BidVolume3),double(d->BidVolume4),double(d->BidVolume5)};
        const double askSizes[]={double(d->AskVolume1),double(d->AskVolume2),double(d->AskVolume3),double(d->AskVolume4),double(d->AskVolume5)};
        for (int i=0;i<5;++i) {
            depth.bids[i].price=valid(bids[i]) ? bids[i] : 0;
            depth.bids[i].size=valid(bidSizes[i]) ? bidSizes[i] : 0;
            depth.asks[i].price=valid(asks[i]) ? asks[i] : 0;
            depth.asks[i].size=valid(askSizes[i]) ? askSizes[i] : 0;
        }
        // During the opening auction the book may arrive before the first trade.
        if (valid(d->LastPrice)) q.price=d->LastPrice;
        else if (q.day!=day) q.price=0;
        q.previous=valid(d->PreClosePrice) ? d->PreClosePrice : 0;
        q.turnover=valid(d->Turnover) ? d->Turnover : 0;
        q.day=day;
        q.fresh=true;
        wcscpy_s(q.time,time);
        const Quote& latest=data_.rows[data_.latest];
        if (day>latest.day || (day==latest.day && wcscmp(time,latest.time)>=0)) data_.latest=id;
        SetEvent(wake_);
    }
public:
    Feed(Snapshot& data,HANDLE wake,HANDLE mutex) : api_(NULL),data_(data),mutex_(mutex),wake_(wake),namesDirty_(false) {}
    void flushNames(Settings& config) {
        std::vector<WatchName> records;
        {
            Lock lock(mutex_);
            if (!namesDirty_) return;
            namesDirty_=false;
            records.reserve(data_.watchCount);
            for (int i=0;i<data_.watchCount;++i) {
                int id=data_.watch[i];
                if (id<Fixed) continue;
                WatchName item={};
                wcscpy_s(item.code,data_.codes[id]);
                wcscpy_s(item.name,data_.rows[id].name);
                records.push_back(item);
            }
        }
        bool changed=false;
        for (size_t i=0;i<records.size();++i) {
            WatchName& item=records[i];
            auto it=config.names.find(item.code);
            if (!item.name[0] && it!=config.names.end())
                wcsncpy_s(item.name,it->second.c_str(),_TRUNCATE);
            if (item.name[0] && (it==config.names.end() || it->second!=item.name)) changed=true;
        }
        if (changed && saveNames(config,records)) {
            config.names.clear();
            for (size_t i=0;i<records.size();++i)
                if (records[i].name[0]) config.names[records[i].code]=records[i].name;
        }
    }
    void start(Settings& settings) {
        if (settings.fronts.empty()) { status(NoFront); return; }
        api_=CTORATstpXMdApi::CreateTstpXMdApi();
        if (!api_) { status(StartError); return; }
        api_->RegisterSpi(this);
        for (size_t i=0;i<settings.fronts.size();++i)
            api_->RegisterFront(&settings.fronts[i][0]);
        status(Connecting);
        api_->Init();
    }
    void update(Channel& channel,const Symbols& command) {
        Symbols before,after;
        bool live;
        {
            Lock lock(mutex_);
            before=data_;
            after=command;
            live=data_.state==Subscribed || data_.state==SubscriptionError;
            for (int i=Fixed;i<Capacity;++i) {
                if (!wcscmp(before.codes[i],after.codes[i])) continue;
                ZeroMemory(&data_.rows[i],sizeof(Quote));
                ZeroMemory(&data_.depth[i],sizeof(Depth));
                ZeroMemory(&channel.history[i],sizeof(HistoryInfo));
                ZeroMemory(&channel.breadth[i],sizeof(Breadth));
                channel.minutes[i]=Loading;
                ++channel.minuteRevision[i];
                identify(data_.rows[i],after,i);
                if (data_.latest==i) data_.latest=0;
            }
            static_cast<Symbols&>(data_)=after;
        }
        if (!live) return;
        for (int i=Fixed;i<Capacity;++i) {
            if (!wcscmp(before.codes[i],after.codes[i])) continue;
            subscribe(before.codes[i],false);
            subscribe(after.codes[i],true);
        }
    }
    void stop() {
        if (!api_) return;
        api_->RegisterSpi(NULL);
        api_->Release();
        api_=NULL;
    }
};

int run(Channel* channel,HANDLE mutex,HANDLE changed,HANDLE stop,HANDLE request,Commands* commands,HANDLE historyRequest,HANDLE catalogRequest,HANDLE watchRequest,HANDLE newsRequest,HANDLE hotRequest,HANDLE logoRequest) {
    LONG* selected=commands->selected;
    Settings config;
    Symbols symbols;
    initialize(symbols);
    bool configured=load(config,symbols);
    int sessionDay=beijingDay();
    Snapshot& data=channel->snapshot;
    {
        Lock lock(mutex);
        static_cast<Symbols&>(data)=symbols;
        for (int i=0;i<data.count;++i) identify(data.rows[i],data,i);
        data.state=configured ? Starting : InvalidConfig;
        data.version=Version;
    }
    SetEvent(changed);
    HANDLE wake=CreateEventW(NULL,FALSE,FALSE,NULL);
    if (!wake) return 3;
    HANDLE signals[]={stop,watchRequest,wake};
    Feed feed(data,wake,mutex);
    if (configured) feed.start(config);
    ChartWorker charts={channel,mutex,changed,stop,request,selected,config.directory,config.provider};
    stocklogo::Worker logos={channel,commands,mutex,changed,stop,logoRequest,config.directory};
    std::thread logoThread(&stocklogo::Worker::run,&logos);
    std::thread usThread(&ChartWorker::runUsStocks,&charts);
    std::thread quotesThread(&ChartWorker::runQuotes,&charts);
    std::thread chartThread(&ChartWorker::run,&charts);
    ChartWorker history={channel,mutex,changed,stop,historyRequest,selected+1,config.directory,config.provider};
    std::thread historyThread(&ChartWorker::runHistory,&history);
    news::Worker hot={channel,mutex,changed,stop,hotRequest,commands,config.directory,config.hotMinutes};
    std::thread hotThread(&news::Worker::runHot,&hot);
    news::Worker headlines={channel,mutex,changed,stop,newsRequest,commands,config.directory,config.headlineMinutes};
    std::thread newsThread(&news::Worker::run,&headlines);
    CatalogWorker catalog={channel,mutex,changed,stop,catalogRequest,selected+2,config.directory,{}};
    std::thread catalogThread(&CatalogWorker::run,&catalog);
    if (!config.directory.empty() && InterlockedCompareExchange(selected+2,1,0)==0)
        SetEvent(catalogRequest);
    // Coalesce bursts without copying quote data or delaying SDK callbacks.
    for (;;) {
        DWORD untilMidnight=0;
        int today=beijingDay(&untilMidnight);
        if (sessionDay!=today) {
            {
                Lock lock(mutex);
                data.latest=0;
                for (int i=0;i<data.count;++i) {
                    Quote& q=data.rows[i];
                    if (usStock(q.symbol)) continue; // US trading date spans Beijing midnight.
                    // A new-day tick may already have arrived on another thread.
                    if (q.day!=today) {
                        clearPrices(q);
                        ZeroMemory(&data.depth[i],sizeof(Depth));
                    } else if (!cross(i) && wcscmp(q.time,data.rows[data.latest].time)>=0) {
                        data.latest=i;
                    }
                    if (channel->breadth[i].day!=today)
                        ZeroMemory(&channel->breadth[i],sizeof(Breadth));
                }
            }
            sessionDay=today;
            SetEvent(changed);
        }
        // Also recheck after sleep or a manual system-clock adjustment.
        DWORD r=WaitForMultipleObjects(3,signals,FALSE,std::min<DWORD>(untilMidnight,60000));
        if (r==WAIT_TIMEOUT) continue;
        if (r==WAIT_OBJECT_0+1) {
            feed.update(*channel,commands->list);
            SetEvent(request);
            SetEvent(historyRequest);
            SetEvent(changed);
            continue;
        }
        if (r!=WAIT_OBJECT_0+2) break;
        if (WaitForSingleObject(stop,150)!=WAIT_TIMEOUT) break;
        SetEvent(changed);
        feed.flushNames(config);
    }
    feed.stop();
    feed.flushNames(config);
    CloseHandle(wake);
    SetEvent(stop);
    logoThread.join();
    usThread.join();
    quotesThread.join();
    chartThread.join();
    historyThread.join();
    catalogThread.join();
    hotThread.join();
    newsThread.join();
    return 0;
}
}
}
int wmain(int argc,wchar_t** argv) {
    ImmDisableIME(0);
    if (argc!=14 || wcstoul(argv[13],NULL,10)!=market::Version) return 1;
    HANDLE handles[12];
    for (int i=0;i<12;++i) handles[i]=reinterpret_cast<HANDLE>(_wcstoui64(argv[i+1],NULL,16));
    market::Channel* view=static_cast<market::Channel*>(
        MapViewOfFile(handles[0],FILE_MAP_WRITE,0,0,sizeof(market::Channel)));
    market::Commands* selected=static_cast<market::Commands*>(MapViewOfFile(handles[5],FILE_MAP_WRITE,0,0,sizeof(market::Commands)));
    if (!view || !selected) return 2;
    HRESULT hr=RoInitialize(RO_INIT_MULTITHREADED);
    int rc=market::run(view,handles[1],handles[2],handles[3],handles[4],selected,handles[6],handles[7],handles[8],handles[9],handles[10],handles[11]);
    if (SUCCEEDED(hr)) RoUninitialize();
    UnmapViewOfFile(selected);
    UnmapViewOfFile(view);
    return rc;
}
