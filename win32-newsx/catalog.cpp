#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "catalog.h"
#include "chart_http.h"
#include "market_store.h"
#include <algorithm>
#include <ctime>

#include <vector>

namespace market {
namespace {
using namespace chartapi;
typedef std::vector<Security> Items;
const int PageSize=100;
bool lessSymbol(const Security& a,const Security& b) { return wcscmp(a.symbol,b.symbol)<0; }
void append(Items& items,const std::wstring& code,const std::wstring& name) {
    Security row={};
    wcscpy_s(row.symbol,code.c_str());
    wcsncpy_s(row.name,name.c_str(),_TRUNCATE);
    items.push_back(row);
}
bool persist(const std::wstring& directory,Items& items,int day) {
    if (items.empty() || items.size()>CatalogMax || directory.empty()) return false;
    std::sort(items.begin(),items.end(),lessSymbol);
    CatalogHeader header={CatalogMagic,unsigned(items.size()),day};
    std::wstring path=catalogPath(directory);
    wchar_t suffix[40];
    swprintf_s(suffix,L".%lu.tmp",GetCurrentProcessId());
    std::wstring tmp=path+suffix;
    HANDLE f=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,NULL,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    if (f==INVALID_HANDLE_VALUE) return false;
    DWORD written=0,size=DWORD(items.size()*sizeof(Security));
    bool ok=WriteFile(f,&header,sizeof(header),&written,NULL) && written==sizeof(header) &&
            WriteFile(f,items.data(),size,&written,NULL) && written==size;
    CloseHandle(f);
    if (ok && MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING)) return true;
    DWORD error=GetLastError();
    DeleteFileW(tmp.c_str());
    SetLastError(error);
    return false;
}
bool importLegacy(const std::wstring& directory) {
    std::wstring path=directory+L"\\..\\NewsXTauri\\securities.json";
    HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,NULL,
                            OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    if (file==INVALID_HANDLE_VALUE) return false;
    DWORD size=GetFileSize(file,NULL),n=0;
    std::string json;
    if (size && size<=8*1024*1024) {
        json.resize(size);
        ReadFile(file,&json[0],size,&n,NULL);
    }
    CloseHandle(file);
    Object root;
    if (!n || n!=size || !parseJson(json,root)) return false;
    double stamp=number(root,L"updated_at");
    if (stamp<=0 || stamp>4102444800.0) return false;
    __time64_t time=__time64_t(stamp)+28800;
    tm d={};
    if (_gmtime64_s(&d,&time)) return false;
    int day=(d.tm_year+1900)*10000+(d.tm_mon+1)*100+d.tm_mday;
    Array list=rows(root,L"items");
    Object row;
    Items items;
    for (unsigned i=0;list && SUCCEEDED(list->GetObjectAt(i,row.ReleaseAndGetAddressOf()));++i) {
        std::wstring code=text(row,L"symbol"),name=text(row,L"name");
        if (code.size()==8 && !name.empty()) append(items,code,name);
    }
    return persist(directory,items,day);
}
// Quote providers may shorten a page, return a numeric exchange as text,
// or reset a connection. Commit a page only after the entire page validates.
bool decodePage(const Object& root,int group,int page,int& total,int& size,Items& batch) {
    Object data=child(root,L"data");
    double n=number(data,L"total");
    if (!(n>0 && n<=CatalogMax) || n!=int(n) || (total && total!=int(n))) return false;
    Array list=rows(data,L"diff");
    if (!list) return false;
    int received=0;
    batch.clear();
    Object row;
    for (;received<=PageSize && SUCCEEDED(list->GetObjectAt(received,row.ReleaseAndGetAddressOf()));++received) {
        std::wstring code=text(row,L"f12"),name=text(row,L"f14");
        if (code.empty()) return false;
        if (code.size()!=6 || code.find_first_not_of(L"0123456789")!=std::wstring::npos) continue;
        double exchange=-1;
        if (FAILED(row->GetNamedNumber(HStringReference(L"f13").Get(),&exchange))) {
            std::wstring raw=text(row,L"f13");
            if (raw==L"0" || raw==L"1") exchange=raw[0]-L'0';
        }
        if ((exchange!=0 && exchange!=1) || name.empty() || name==L"-") return false;
        bool bj=group ? code.substr(0,3)==L"899" : wcschr(L"489",code[0])!=NULL;
        append(batch,(exchange==1 ? L"SH" : bj ? L"BJ" : L"SZ")+code,name);
    }
    if (!received || received>PageSize) return false;
    // Some endpoints cap the page size below the requested 100.
    if (page==1 && received<int(n) && (received==20 || received==50)) size=received;
    if (received!=std::min(size,int(n)-(page-1)*size)) return false;
    total=int(n);
    return true;
}
bool fetchGroup(CatalogWorker& worker,int group,Items& items) {
    const wchar_t* filters[]={
        L"m:0+t:6+f:!2,m:0+t:80+f:!2,m:1+t:2+f:!2,m:1+t:23+f:!2,m:0+t:81+s:262144+f:!2,m:0+t:7+f:!2,m:1+t:3+f:!2",
        L"m:1+t:1,m:0+t:5,i:0.899050"};
    const wchar_t* hosts[]={L"push2.eastmoney.com",L"82.push2.eastmoney.com",L"push2delay.eastmoney.com"};
    std::wstring filter;
    for (PCWSTR p=filters[group];*p;++p) {
        if (*p>=L'0' && *p<=L'9' || *p>=L'a' && *p<=L'z' || *p==L'.') filter+=*p;
        else {
            wchar_t escaped[5];
            swprintf_s(escaped,L"%%%02X",unsigned(*p));
            filter+=escaped;
        }
    }
    const wchar_t* label=group ? L"指数" : L"股票";
    int total=0,pages=1,size=PageSize;
    size_t before=items.size();
    Items batch;
    batch.reserve(PageSize);
    int preferred=0;
    for (int page=1;page<=pages;++page) {
        if (WaitForSingleObject(worker.stop,page==1 ? 0 : 200)!=WAIT_TIMEOUT) return false;
        worker.report(CatalogBusy,group,page,total ? pages : 0);
        wchar_t url[512];
        swprintf_s(url,L"/api/qt/clist/get?pn=%d&pz=%d&po=0&np=1&fid=f12&fs=%s&fields=f12%%2Cf13%%2Cf14",
                   page,size,filter.c_str());
        bool ok=false;
        for (int attempt=0;attempt<5;++attempt) {
            if (attempt && WaitForSingleObject(worker.stop,attempt*800)!=WAIT_TIMEOUT) return false;
            int host=(preferred+attempt)%3;
            Object root;
            DWORD error=0;
            if (!download(hosts[host],url,L"https://quote.eastmoney.com/",worker.stop,root,&error)) {
                if (error==ERROR_INVALID_DATA) swprintf_s(worker.error,L"%s第 %d 页 · 数据源返回空内容或无效格式",label,page);
                else swprintf_s(worker.error,L"%s第 %d 页 · %s %lu",label,page,
                    error>=100 && error<=599 ? L"HTTP" : L"网络错误",error);
                continue;
            }
            if (!decodePage(root,group,page,total,size,batch)) {
                swprintf_s(worker.error,L"%s第 %d 页 · 分页不完整或数据格式变化",label,page);
                continue;
            }
            preferred=host;
            ok=true;
            break;
        }
        if (!ok) return false;
        pages=(total+size-1)/size;
        if (page==1 && before+total>items.capacity()) items.reserve(before+total);
        items.insert(items.end(),batch.begin(),batch.end());
    }
    std::sort(items.begin()+before,items.end(),lessSymbol);
    for (size_t i=before+1;i<items.size();++i) {
        if (!wcscmp(items[i-1].symbol,items[i].symbol)) {
            swprintf_s(worker.error,L"%s目录出现重复分页，已保留旧缓存",label);
            return false;
        }
    }
    return items.size()>before;
}
bool ensure(CatalogWorker& worker,bool force) {
    int day=today();
    CatalogView existing;
    if (!existing.open(worker.directory) && importLegacy(worker.directory)) {
        existing.open(worker.directory);
        worker.report(CatalogBusy);
    }
    if (!force && existing.day()==day) return true;
    size_t expected=existing.count();
    existing.close();
    Items items;
    items.reserve(std::max<size_t>(expected,8192));
    if (!fetchGroup(worker,0,items) || !fetchGroup(worker,1,items)) return false;
    if (today()!=day) { wcscpy_s(worker.error,L"日期已切换，请重新刷新"); return false; }
    if (persist(worker.directory,items,day)) return true;
    swprintf_s(worker.error,L"保存目录失败 · Windows 错误 %lu",GetLastError());
    return false;
}
}
void CatalogWorker::report(CatalogState state,int group,int page,int pages) {
    DWORD r=WaitForSingleObject(mutex,INFINITE);
    if (r!=WAIT_OBJECT_0 && r!=WAIT_ABANDONED) return;
    CatalogStatus& s=view->catalog;
    if (state==CatalogFailed) wcscpy_s(s.error,error);
    else s.error[0]=0;
    s.state=state; s.group=group; s.page=page; s.pages=pages;
    if (!page) ++s.revision;
    ReleaseMutex(mutex);
    SetEvent(changed);
}
void CatalogWorker::run() {
    HANDLE signals[]={stop,request};
    while (WaitForMultipleObjects(2,signals,FALSE,INFINITE)==WAIT_OBJECT_0+1) {
        error[0]=0;
        bool force=*command==2;
        report(CatalogBusy);
        HRESULT hr=RoInitialize(RO_INIT_MULTITHREADED);
        bool ok=ensure(*this,force);
        if (SUCCEEDED(hr)) RoUninitialize();
        InterlockedExchange(command,0);
        report(ok ? CatalogDone : CatalogFailed);
    }
}
}


