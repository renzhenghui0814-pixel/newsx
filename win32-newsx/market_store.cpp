#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "market_store.h"
#include <shlobj.h>
#include <wrl.h>
#include <wrl/wrappers/corewrappers.h>
#include <windows.data.json.h>
#include <sstream>
#include <algorithm>

namespace market {
namespace {
using namespace Microsoft::WRL;
using namespace Microsoft::WRL::Wrappers;
using namespace ABI::Windows::Data::Json;
typedef ComPtr<IJsonObject> Object;
typedef ComPtr<IJsonArray> Array;

bool readFile(const std::wstring& file,std::vector<char>& bytes) {
    HANDLE h=CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,
                         NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    if (h==INVALID_HANDLE_VALUE) return false;
    DWORD size=GetFileSize(h,NULL),read=0;
    if (size>0 && size<=4*1024*1024) {
        bytes.resize(size);
        ReadFile(h,&bytes[0],size,&read,NULL);
    }
    CloseHandle(h);
    return read && read==size;
}
template<class Factory,class Value>
bool parse(const std::wstring& path,PCWSTR type,ComPtr<Value>& value) {
    std::vector<char> bytes;
    if (!readFile(path,bytes)) return false;
    int size=int(bytes.size());
    std::wstring wide(size,L'\0');
    int count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,&bytes[0],size,&wide[0],size);
    if (!count) return false;
    int skip=wide[0]==0xfeff ? 1 : 0;
    HString text;
    ComPtr<Factory> factory;
    return SUCCEEDED(text.Set(wide.c_str()+skip,count-skip)) &&
        SUCCEEDED(RoGetActivationFactory(HStringReference(type).Get(),IID_PPV_ARGS(&factory))) &&
        SUCCEEDED(factory->Parse(text.Get(),&value));
}
std::wstring field(const Object& obj,PCWSTR key) {
    HString str;
    if (FAILED(obj->GetNamedString(HStringReference(key).Get(),str.GetAddressOf()))) return L"";
    return str.GetRawBuffer(NULL);
}
Array array(const Object& obj,PCWSTR key) {
    Array result;
    obj->GetNamedArray(HStringReference(key).Get(),&result);
    return result;
}
}
bool parseFronts(const std::wstring& raw,Settings& config) {
    std::wistringstream input(raw);
    std::wstring item;
    while (std::getline(input,item,L',')) {
        item.erase(0,item.find_first_not_of(L" \t"));
        item.erase(item.find_last_not_of(L" \t")+1);
        size_t colon=item.rfind(L':');
        if (item.compare(0,6,L"tcp://") || colon==std::wstring::npos || colon<=6 ||
            item.substr(6,colon-6).find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-_")!=std::wstring::npos)
            return false;
        std::wstring port=item.substr(colon+1);
        if (port.size()>5 || port.find_first_not_of(L"0123456789")!=std::wstring::npos ||
            _wtoi(port.c_str())<=0 || _wtoi(port.c_str())>65535) return false;
        std::string front;
        for (size_t i=0;i<item.size();++i) front+=char(item[i]);
        config.fronts.push_back(front);
    }
    return true;
}
bool add(Symbols& s,const std::wstring& code,bool favorite) {
    if (code.size()!=8 || (code.substr(0,2)!=L"SH" && code.substr(0,2)!=L"SZ" && code.substr(0,2)!=L"BJ")
        || code.find_first_not_of(L"0123456789",2)!=std::wstring::npos) return false;
    int id=s.find(code.c_str());
    if (id>=0 && std::find(s.watch,s.watch+s.watchCount,id)!=s.watch+s.watchCount) return true;
    if (s.watchCount==MaxWatch) return false;
    if (id<0) {
        id=s.count++;
        wcscpy_s(s.codes[id],code.c_str());
    }
    s.watch[s.watchCount]=id;
    s.favorite[s.watchCount++]=favorite;
    return true;
}
// Only identifiers and names are persisted, never quote or depth fields.
static void loadNames(Settings& config,const Symbols& symbols) {
    std::vector<char> bytes;
    if (!readFile(config.directory+L"\\watch-names-v1.bin",bytes) ||
        bytes.size()%sizeof(WatchName) || bytes.size()>MaxWatch*sizeof(WatchName)) return;
    for (size_t pos=0;pos<bytes.size();pos+=sizeof(WatchName)) {
        WatchName item;
        memcpy(&item,&bytes[pos],sizeof(item));
        if (item.code[8] || item.name[80] || !item.name[0]) continue;
        int id=symbols.find(item.code);
        if (id>=Fixed && symbols.watched(id)) config.names[item.code]=item.name;
    }
}
bool saveNames(const Settings& config,const std::vector<WatchName>& names) {
    if (config.directory.empty() || names.empty()) return false;
    return writeAtomic(config.directory+L"\\watch-names-v1.bin",&names[0],DWORD(names.size()*sizeof(WatchName)));
}
bool load(Settings& config,Symbols& s) {
    wchar_t path[MAX_PATH];
    if (FAILED(SHGetFolderPathW(NULL,CSIDL_APPDATA,NULL,0,path))) return false;
    config.directory=std::wstring(path)+L"\\NewsXWin32";
    CreateDirectoryW(config.directory.c_str(),NULL);
    std::wstring legacy=std::wstring(path)+L"\\NewsXTauri";
    std::wstring source=config.directory+L"\\config.json";
    if (GetFileAttributesW(source.c_str())==INVALID_FILE_ATTRIBUTES) source=legacy+L"\\config.json";
    if (GetFileAttributesW(source.c_str())!=INVALID_FILE_ATTRIBUTES) {
        Object root;
        if (!parse<IJsonObjectStatics>(source,RuntimeClass_Windows_Data_Json_JsonObject,root)
            || !parseFronts(field(root,L"tora_front"),config)) return false;
        double minutes=0;
        if (SUCCEEDED(root->GetNamedNumber(HStringReference(L"headline_refresh_minutes").Get(),&minutes))
            && minutes>=1 && minutes<=1440) config.headlineMinutes=int(minutes);
        if (SUCCEEDED(root->GetNamedNumber(HStringReference(L"hot_refresh_minutes").Get(),&minutes))
            && minutes>=1 && minutes<=1440) config.hotMinutes=int(minutes);
        std::wstring provider=field(root,L"chart_source");
        config.provider=provider==L"tencent" ? Tencent : provider==L"eastmoney" ? Eastmoney : Auto;
        Array list=array(root,L"symbols");
        Object row;
        for (unsigned i=0;list && SUCCEEDED(list->GetObjectAt(i,row.ReleaseAndGetAddressOf()));++i) {
            boolean followed=false;
            row->GetNamedBoolean(HStringReference(L"followed").Get(),&followed);
            std::wstring code=field(row,L"symbol"),name=field(row,L"name");
            if (!add(s,code,followed!=0)) return false;
            if (!name.empty() && name.size()<=80) config.names[code]=name;
        }
    } else {
        add(s,L"SH600519",false);
        add(s,L"SZ000001",false);
        config.names[L"SH600519"]=L"贵州茅台";
        config.names[L"SZ000001"]=L"平安银行";
    }
    loadNames(config,s);
    return true;
}
bool writeAtomic(const std::wstring& file,const void* data,DWORD size) {
    wchar_t suffix[32];
    swprintf_s(suffix,L".%lu.tmp",GetCurrentProcessId());
    std::wstring tmp=file+suffix;
    HANDLE h=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,NULL,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    if (h==INVALID_HANDLE_VALUE) return false;
    DWORD written=0;
    bool ok=WriteFile(h,data,size,&written,NULL) && written==size;
    CloseHandle(h);
    if (ok && MoveFileExW(tmp.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING)) return true;
    DeleteFileW(tmp.c_str());
    return false;
}
bool saveSettings(const Settings& config,const Symbols& s) {
    std::ostringstream out;
    out<<"{\"hot_refresh_minutes\":"<<config.hotMinutes<<",\"headline_refresh_minutes\":"<<config.headlineMinutes<<",\"tora_front\":\"";
    for (size_t i=0;i<config.fronts.size();++i) out<<(i ? "," : "")<<config.fronts[i];
    out<<"\",\"chart_source\":\""<<(config.provider==Tencent ? "tencent" : config.provider==Eastmoney ? "eastmoney" : "auto")
       <<"\",\"symbols\":[";
    for (int i=0;i<s.watchCount;++i) {
        const wchar_t* code=s.codes[s.watch[i]];
        out<<(i ? "," : "")<<"{\"symbol\":\"";
        for (int j=0;j<8;++j) out<<char(code[j]);
        auto name=config.names.find(code);
        if (name!=config.names.end() && !name->second.empty()) {
            out<<"\",\"name\":\"";
            // Escaping UTF-16 code units keeps the settings stream ASCII-only.
            for (size_t j=0;j<name->second.size();++j) {
                char escaped[7];
                sprintf_s(escaped,"\\u%04x",unsigned(name->second[j]));
                out<<escaped;
            }
        }
        out<<"\",\"followed\":"<<(s.favorite[i] ? "true" : "false")<<"}";
    }
    out<<"]}";
    std::string json=out.str();
    return writeAtomic(config.directory+L"\\config.json",json.data(),DWORD(json.size()));
}
}
