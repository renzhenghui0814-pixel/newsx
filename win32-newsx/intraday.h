#pragma once
#include "market.h"
#include <string>

namespace market {
bool crossMinutes(int id,HANDLE stop,Intraday& chart);
struct ChartWorker {
    Channel* view;
    HANDLE mutex,changed,stop,request;
    const volatile LONG* selected;
    std::wstring directory;
    Provider provider;
    void sync(Symbols& local,ULONGLONG* next,ULONGLONG* breadth=NULL) {
        Lock lock(mutex);
        for (int i=0;i<view->snapshot.count;++i) {
            if (!wcscmp(local.codes[i],view->snapshot.codes[i])) continue;
            next[i]=0;
            if (breadth) breadth[i]=0;
        }
        local=view->snapshot;
    }
    void runQuotes();
    void runUsStocks();
    void run();
    void runHistory();
};
}