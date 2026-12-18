#pragma once
#include <string>
#include <cwchar>
#include "market_format.h"

namespace stocklogo {
const UINT Edge=64;
struct Tile { DWORD pixels[Edge*Edge]; };
inline bool company(PCWSTR code) {
    if (!market::validSymbol(code) || market::isIndex(code)) return false;
    if (market::american(code)) return market::usStock(code);
    if (code[0]==L'B') return true;
    return code[1]==L'H' ? code[2]==L'6' || code[2]==L'9' : wcschr(L"023",code[2])!=NULL;
}
inline std::wstring path(const std::wstring& directory,PCWSTR code) {
    return directory+L"\\logo-v1-"+code+L".bin";
}
// Keep existing provider caches usable offline while upgrading US symbols.
inline std::wstring apiPath(const std::wstring& directory,PCWSTR code) {
    return directory+L"\\logo-us-v2-"+code+L".bin";
}
struct Worker {
    market::Channel* view;
    market::Commands* commands;
    HANDLE mutex,changed,stop,request;
    std::wstring directory;
    void run();
};
}
