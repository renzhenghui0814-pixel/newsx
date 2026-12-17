#pragma once
#include "market.h"
#include <string>
#include <vector>
#include <map>

namespace market {
struct Settings {
    Settings() : provider(Auto),headlineMinutes(10),hotMinutes(10) {}
    Provider provider;
    int headlineMinutes,hotMinutes;
    std::wstring directory;
    std::vector<std::string> fronts;
    std::map<std::wstring,std::wstring> names;
};
bool load(Settings& config, Symbols& s);
bool parseFronts(const std::wstring& raw,Settings& config);
bool add(Symbols& s,const std::wstring& code,bool favorite);
bool writeAtomic(const std::wstring& file,const void* data,DWORD size);
struct WatchName { wchar_t code[9],name[81]; };
bool saveNames(const Settings& config,const std::vector<WatchName>& names);
bool saveSettings(const Settings& config,const Symbols& s);


}
