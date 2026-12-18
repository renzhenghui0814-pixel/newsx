#pragma once
#include "chart_files.h"

namespace market {
class Client {
public:
    Client();
    ~Client();
    bool start();
    void stop();
    bool refresh();
    const NewsStatus& newsStatus() const { return news_; }
    const std::wstring& directory() const { return directory_; }
    unsigned requestArticle(LONGLONG id);
    const HotStatus& hotStatus() const { return hot_; }
    void requestHot(int minutes=0);
    void requestNews(int first,bool refresh=false,int minutes=0);
    bool requestCatalog(bool force);
    void requestLogos(const LogoList& list);
    unsigned logoRevision() const { return logoRevision_; }
    const CatalogStatus& catalog() const { return catalog_; }
    void select(int id,Period period=Minute);
    State state() const { return state_; }
    Quote quote(int id,Depth* depth=NULL) const;
    Quote latest() const;
    Breadth breadth(int id) const;
    unsigned minuteRevision(int id) const { return minuteRevision_[id]; }
    const Intraday& minute(int id) const;
    const HistoryInfo& history() const { return history_; }
    int barCount(Period p) const { return history_.counts[p]; }
    const BarWindow* bars(Period p,int first,int last) const;
    DWORD signals(HANDLE (&out)[2]) const {
        if (!process_) return 0;
        out[0]=changed_;
        out[1]=process_;
        return 2;
    }
    const Symbols& data() const { return symbols_; }
    void watchList(const Symbols& list,PCWSTR name=L"");
private:
    void reset();
    void readCatalogNames();
    Client(const Client&);
    Client& operator=(const Client&);
    HANDLE job_, process_, mapping_, mutex_, changed_, stop_;
    HANDLE request_, command_, historyRequest_, catalogRequest_;
    CatalogStatus catalog_;
    LONG* selected_;
    const Channel* shared_;
    Symbols symbols_;
    NewsStatus news_;
    HotStatus hot_;
    HANDLE hotRequest_;
    HANDLE newsRequest_,watchRequest_;
    HANDLE logoRequest_;
    LogoList requestedLogos_;
    unsigned logoRevision_;
    Commands* commands_;
    bool listEdited_;
    std::wstring names_[Capacity];
    State state_;
    bool ready_;
    std::wstring directory_;
    HistoryInfo history_;
    unsigned minuteRevision_[Capacity];
    // Six overview charts and one non-overview selection, independent of list size.
    struct MinuteCache {
        Intraday data;
        unsigned revision;
        int day;
    };
    mutable MinuteCache minutes_[Fixed+1];
    struct BarCache {
        BarWindow data;
        wchar_t symbol[9];
        Period period;
        unsigned revision;
        int last;
    };
    mutable BarCache bars_;
    bool readBars(Period p,int first,int last,BarWindow& window) const;
};
}
