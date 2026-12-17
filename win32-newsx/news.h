#pragma once
#include "market.h"
#include <string>
#include <ctime>

namespace news {
const int Limit=30, CoverWidth=164, CoverHeight=152;
struct Article {
    LONGLONG id,published,reads;
    wchar_t title[180],brief[128],image[512];
};
struct Board {
    LONGLONG fetched;
    int count;
    Article items[Limit];
};
struct Cover {
    LONGLONG id;
    DWORD pixels[CoverWidth*CoverHeight];
};
inline std::wstring path(const std::wstring& dir,int index=-1) {
    if (index<0) return dir+L"\\cls-v1.bin";
    wchar_t suffix[40];
    swprintf_s(suffix,L"\\cls-cover-v1-%02d.bin",index);
    return dir+suffix;
}
template<typename T> bool read(const std::wstring& file,T& data) {
    HANDLE h=CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,NULL,OPEN_EXISTING,0,NULL);
    if (h==INVALID_HANDLE_VALUE) return false;
    DWORD bytes=0;
    bool ok=ReadFile(h,&data,sizeof(data),&bytes,NULL) && bytes==sizeof(data);
    CloseHandle(h);
    return ok;
}
inline bool load(const std::wstring& dir,Board& result) {
    Board data={};
    if (dir.empty() || !read(path(dir),data) || data.count<1 || data.count>Limit ||
        data.fetched<=0 || data.fetched>4102444800LL) return false;
    for (int i=0;i<data.count;++i) {
        Article& a=data.items[i];
        if (a.id<=0 || a.published<0 || a.published>4102444800LL || !a.title[0] ||
            a.title[179] || a.brief[127] || a.image[511]) return false;
    }
    result=data;
    return true;
}
const int MaxPictures=10, PictureWidth=512, PictureHeight=1280;
struct Body {
    LONGLONG id,published;
    wchar_t title[256],source[96],content[65536];
};
struct Picture {
    LONGLONG id;
    int width,height;
};
inline std::wstring articlePath(const std::wstring& dir,int index=-1) {
    if (index<0) return dir+L"\\cls-body-v1.bin";
    wchar_t suffix[40];
    swprintf_s(suffix,L"\\cls-body-img-%02d.bin",index);
    return dir+suffix;
}
const int HotLimit=60;
struct Topic {
    int rank;
    wchar_t title[160],query[192],heat[24],tag[8];
};
struct HotBoard {
    LONGLONG fetched;
    int count;
    bool snapshot;
    Topic items[HotLimit];
};
inline std::wstring hotPath(const std::wstring& dir) { return dir+L"\\weibo-v1.bin"; }
inline bool loadHot(const std::wstring& dir,HotBoard& board) {
    HotBoard data={};
    if (dir.empty() || !read(hotPath(dir),data) || data.count<1 || data.count>HotLimit ||
        data.fetched<=0 || data.fetched>4102444800LL) return false;
    for (int i=0;i<data.count;++i) {
        const Topic& t=data.items[i];
        if (t.rank<1 || t.rank>99 || !t.title[0] || t.title[159] || t.query[191] || t.heat[23] || t.tag[7]) return false;
    }
    board=data;
    return true;
}
struct Worker {
    market::Channel* view;
    HANDLE mutex,changed,stop,request;
    market::Commands* commands;
    std::wstring directory;
    int minutes;
    void run();
    void runHot();
};
}