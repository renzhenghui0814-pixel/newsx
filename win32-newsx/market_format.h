#pragma once
#include "market.h"

namespace market {
inline const wchar_t* stateText(State state) {
    switch (state) {
    case Starting: return L"加载中";
    case NoFront: return L"未配置前置";
    case Connecting: return L"连接中";
    case Subscribed: return L"已订阅";
    case Disconnected: return L"已断开";
    case LoginError: return L"登录失败";
    case SubscriptionError: return L"订阅异常";
    case InvalidConfig: return L"配置错误";
    case Stopped: return L"服务退出";
    default: return L"启动失败";
    }
}
inline bool received(State state,const Quote& q) {
    return q.fresh && (state==Subscribed || state==SubscriptionError);
}
inline int precision(const wchar_t* symbol) {
    return !wcsncmp(symbol,L"SH5",3) || !wcsncmp(symbol,L"SH1",3) ||
           !wcsncmp(symbol,L"SZ1",3) || !wcsncmp(symbol,L"SH900",5) ? 3 : 2;
}
inline bool isIndex(const wchar_t* symbol) {
    return !wcsncmp(symbol,L"SH000",5) || !wcsncmp(symbol,L"SZ399",5) || !wcsncmp(symbol,L"BJ899",5);
}
struct Formatted {
    wchar_t price[40], change[80], percent[48], turnover[40];
    int direction;
    explicit Formatted(const Quote& q) : direction(0) {
        wcscpy_s(price,L"-");
        wcscpy_s(change,L"-");
        wcscpy_s(percent,L"-");
        wcscpy_s(turnover,L"-");
        if (valid(q.turnover)) {
            if (q.turnover>=1e8) swprintf_s(turnover,L"%.2f亿",q.turnover/1e8);
            else if (q.turnover>=1e4) swprintf_s(turnover,L"%.1f万",q.turnover/1e4);
            else swprintf_s(turnover,L"%.0f",q.turnover);
        }
        if (!valid(q.price)) return;
        swprintf_s(price,L"%.*f",precision(q.symbol),q.price);
        if (q.previous<0.000001 || !valid(q.previous)) return;
        double delta=q.price-q.previous;
        direction=delta>0 ? 1 : delta<0 ? -1 : 0;
        swprintf_s(percent,L"%+.2f%%",100*delta/q.previous);
        swprintf_s(change,L"%+.2f   %s",delta,percent);
    }
};
}
