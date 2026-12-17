#pragma once
#include "market.h"
#include <string>
namespace market {
const unsigned CatalogMagic=0x4E584301;
const unsigned CatalogMax=50000;
struct Security { wchar_t symbol[9],name[48]; };
struct CatalogHeader { unsigned magic,count; int day; };
inline std::wstring catalogPath(const std::wstring& directory) {
    return directory+L"\\securities-v1.bin";
}
// Keep the compact search snapshot only while the panel is open. Do not
// retain a file mapping that can block replacing the cache on Windows.
class CatalogView {
    CatalogHeader* header_;
    CatalogView(const CatalogView&);
    CatalogView& operator=(const CatalogView&);
public:
    CatalogView() : header_(NULL) {}
    ~CatalogView() { close(); }
    void close() { if (header_) VirtualFree(header_,0,MEM_RELEASE); header_=NULL; }
    int day() const { return header_ ? header_->day : 0; }
    unsigned count() const { return header_ ? header_->count : 0; }
    const Security& operator[](size_t i) const { return reinterpret_cast<const Security*>(header_+1)[i]; }
    // persist() writes securities in symbol order.
    PCWSTR nameOf(PCWSTR code) const {
        unsigned first=0,last=count();
        while (first<last) {
            unsigned mid=first+(last-first)/2;
            int cmp=wcscmp((*this)[mid].symbol,code);
            if (!cmp) return (*this)[mid].name;
            if (cmp<0) first=mid+1;
            else last=mid;
        }
        return L"";
    }
    bool open(const std::wstring& directory) {
        HANDLE f=CreateFileW(catalogPath(directory).c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,
                             NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
        if (f==INVALID_HANDLE_VALUE) return false;
        DWORD size=GetFileSize(f,NULL);
        CatalogHeader* next=NULL;
        if (size>=sizeof(CatalogHeader) && size<=sizeof(CatalogHeader)+CatalogMax*sizeof(Security))
            next=static_cast<CatalogHeader*>(VirtualAlloc(NULL,size,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
        DWORD got=0;
        bool read=next && ReadFile(f,next,size,&got,NULL) && got==size;
        CloseHandle(f);
        if (!read) {
            if (next) VirtualFree(next,0,MEM_RELEASE);
            return false;
        }
        bool ok=next->magic==CatalogMagic && next->count && next->count<=CatalogMax &&
            size==sizeof(*next)+next->count*sizeof(Security);
        const Security* items=reinterpret_cast<const Security*>(next+1);
        for (unsigned i=0;ok && i<next->count;++i)
            ok=items[i].symbol[8]==0 && items[i].name[47]==0 && items[i].name[0] && wcslen(items[i].symbol)==8;
        if (!ok) { VirtualFree(next,0,MEM_RELEASE); return false; }
        close();
        header_=next;
        return true;
    }
};
struct CatalogWorker {
    Channel* view;
    HANDLE mutex,changed,stop,request;
    volatile LONG* command;
    std::wstring directory;
    void run();
    wchar_t error[76];
    void report(CatalogState state,int group=0,int page=0,int pages=0);
};
}
