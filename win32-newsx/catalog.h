#pragma once
#include "market.h"
#include <string>
#include <map>
namespace market {
const unsigned CatalogMagic=0x4E584302;
enum Group : unsigned short { Stocks, IndicesList, Etfs, Lofs, ClosedFunds, Bonds, UsList, Beijing, Bshares, GroupCount };
inline PCWSTR groupName(int group) {
    const wchar_t* labels[]={L"A 股",L"指数",L"ETF",L"LOF",L"封闭基金",L"债券",L"美股",L"北交所",L"B 股"};
    return group>=0 && group<GroupCount ? labels[group] : L"证券";
}
const unsigned CatalogMax=150000;
struct Security { wchar_t symbol[9],name[47]; Group group; };
typedef std::map<std::wstring,Security> UsNames;
void loadUsNames(const std::wstring& directory,UsNames& names);
inline bool chinese(PCWSTR name) {
    for (;*name;++name) if (*name>=0x4e00 && *name<=0x9fff) return true;
    return false;
}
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
    UsNames translations;
    PCWSTR nameOf(PCWSTR code) const {
        if (usStock(code)) {
            UsNames::const_iterator it=translations.find(code);
            if (it!=translations.end()) return it->second.name;
        }
        return originalName(code);
    }
    PCWSTR originalName(PCWSTR code) const {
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
    bool open(const std::wstring& directory,bool localize=true) {
        if (localize) loadUsNames(directory,translations);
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
        bool legacy=next->magic==0x4E584301;
        bool ok=(legacy || next->magic==CatalogMagic) && next->count && next->count<=CatalogMax &&
            size==sizeof(*next)+next->count*sizeof(Security);
        Security* items=reinterpret_cast<Security*>(next+1);
        if (legacy) next->day=0;
        for (unsigned i=0;ok && i<next->count;++i) {
            Security& item=items[i];
            if (legacy) {
                // The old 48th name character was always a terminator.
                item.name[46]=0;
                item.group=!wcsncmp(item.symbol,L"SH000",5) || !wcsncmp(item.symbol,L"SZ399",5) ||
                    !wcsncmp(item.symbol,L"BJ899",5) ? IndicesList : item.symbol[0]==L'B' ? Beijing : Stocks;
            }
            ok=!item.symbol[8] && !item.name[46] && item.name[0] && validSymbol(item.symbol) && item.group<GroupCount;
        }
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
