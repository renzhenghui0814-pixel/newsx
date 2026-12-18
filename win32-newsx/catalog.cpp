#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "catalog.h"
#include "chart_http.h"
#include "market_store.h"
#include <algorithm>
#include <ctime>

#include <vector>
#include <sstream>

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
    if (!std::is_sorted(items.begin(),items.end(),lessSymbol))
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
        if (code.size()==8 && validSymbol(code.c_str()) && !name.empty()) {
            append(items,code,name);
            items.back().group=!code.compare(0,5,L"SH000") || !code.compare(0,5,L"SZ399") ||
                !code.compare(0,5,L"BJ899") ? IndicesList : code[0]==L'B' ? Beijing : Stocks;
        }
    }
    return persist(directory,items,day==today() ? 0 : day);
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
        bool bj=group==Beijing || (group==IndicesList && code.substr(0,3)==L"899");
        append(batch,(exchange==1 ? L"SH" : bj ? L"BJ" : L"SZ")+code,name);
    }
    if (!received || received>PageSize) return false;
    // Some endpoints cap the page size below the requested 100.
    if (page==1 && received<int(n) && (received==20 || received==50)) size=received;
    if (received!=std::min(size,int(n)-(page-1)*size)) return false;
    total=int(n);
    return true;
}
bool eastGroup(CatalogWorker& worker,int group,Items& items) {
    const wchar_t* filters[]={
        L"m:0+t:6,m:0+t:80,m:1+t:2,m:1+t:23",
        L"m:1+t:1,m:0+t:5,i:0.899050",L"b:MK0021,b:MK0022,b:MK0023,b:MK0024,b:MK0827",
        NULL,NULL,NULL,NULL,L"m:0+t:81+s:262144",L"m:0+t:7,m:1+t:3"};
    if (!filters[group]) return false;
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
    const wchar_t* label=groupName(group);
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
        for (int attempt=0;attempt<3;++attempt) {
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
bool sameCode(const Security& a,const Security& b) { return !wcscmp(a.symbol,b.symbol); }
bool nasdaq(CatalogWorker& worker,Items& out) {
    Object unused;
    std::string body;
    if (!download(L"www.nasdaqtrader.com",L"/dynamic/SymDir/nasdaqtraded.txt",
                  L"https://www.nasdaqtrader.com/",worker.stop,unused,NULL,&body)) return false;
    std::istringstream input(body);
    std::string line;
    if (!std::getline(input,line) || line.find("Nasdaq Traded|Symbol|Security Name|Listing Exchange|")!=0) return false;
    while (std::getline(input,line)) {
        if (!line.compare(0,18,"File Creation Time")) return out.size()>1000;
        if (line.empty() || line[0]!='Y') continue;
        std::istringstream row(line);
        std::string fields[8];
        for (int i=0;i<8;++i) if (!std::getline(row,fields[i],'|')) return false;
        if (fields[7]!="N" || fields[2].empty()) continue;
        std::wstring ticker(fields[1].begin(),fields[1].end());
        std::replace(ticker.begin(),ticker.end(),L'.',L'-');
        if (!validTicker(ticker.c_str()) || usIndex((L"US"+ticker).c_str())) continue;
        std::wstring name(fields[2].size(),L' ');
        int n=MultiByteToWideChar(CP_UTF8,0,fields[2].data(),int(fields[2].size()),&name[0],int(name.size()));
        if (!n) continue;
        name.resize(n);
        append(out,L"US"+ticker,name);
        if (out.size()>CatalogMax) return false;
    }
    return false;
}
bool sinaUtf8(const std::string& body,std::string& json) {
    if (body.empty()) return false;
    json=body;
    if (!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,body.data(),int(body.size()),NULL,0)) {
        std::wstring wide(body.size(),L' ');
        int n=MultiByteToWideChar(936,MB_ERR_INVALID_CHARS,body.data(),int(body.size()),&wide[0],int(wide.size()));
        if (!n) return false;
        json.resize(wide.size()*3);
        n=WideCharToMultiByte(CP_UTF8,0,wide.data(),n,&json[0],int(json.size()),NULL,NULL);
        if (!n) return false;
        json.resize(n);
    }
    return true;
}
// Supplement the Nasdaq directory independently. Only names of existing
// symbols are accepted; no prices from this endpoint are used.
void refreshUsNames(CatalogWorker& worker,const Items& items) {
    UsNames names;
    loadUsNames(worker.directory,names);
    int size=500,total=0,received=0,added=0;
    for (int page=1;page<=120;++page) {
        if (WaitForSingleObject(worker.stop,page==1 ? 0 : 200)!=WAIT_TIMEOUT) return;
        wchar_t path[240];
        swprintf_s(path,L"/usstock/api/jsonp.php/callback/US_CategoryService.getList?page=%d&num=%d&sort=symbol&asc=1&market=&id=",page,size);
        Object root;
        std::string raw,json;
        if (!download(L"stock.finance.sina.com.cn",path,L"https://finance.sina.com.cn/",worker.stop,root,NULL,&raw) ||
            !sinaUtf8(raw,json)) break;
        size_t a=json.find('{'),b=json.rfind('}');
        if (a==std::string::npos || b<=a || !parseJson(json.substr(a,b-a+1),root)) break;
        Array list=rows(root,L"data");
        double count=number(root,L"count");
        if (!list || !(count>0 && count<=CatalogMax)) break;
        total=int(count);
        Object row;
        int n=0;
        for (;n<size && SUCCEEDED(list->GetObjectAt(n,row.ReleaseAndGetAddressOf()));++n) {
            std::wstring ticker=text(row,L"symbol"),name=text(row,L"cname");
            if (!chinese(name.c_str())) name=text(row,L"name");
            if (ticker.empty() || !chinese(name.c_str())) continue;
            _wcsupr_s(&ticker[0],ticker.size()+1);
            std::replace(ticker.begin(),ticker.end(),L'.',L'-');
            if (!validTicker(ticker.c_str())) continue;
            Security item={};
            swprintf_s(item.symbol,L"US%s",ticker.c_str());
            if (!std::binary_search(items.begin(),items.end(),item,lessSymbol)) continue;
            wcsncpy_s(item.name,name.c_str(),_TRUNCATE);
            item.group=UsList;
            names[item.symbol]=item;
            ++added;
        }
        received+=n;
        if (!n || received>=total || (page==1 && !added)) break;
        if (page==1) size=n;
        worker.report(CatalogBusy,UsList,page,(total+size-1)/size);
    }
    if (!added) return;
    Items records;
    for (UsNames::const_iterator it=names.begin();it!=names.end();++it)
        if (std::binary_search(items.begin(),items.end(),it->second,lessSymbol)) records.push_back(it->second);
    if (!records.empty()) writeAtomic(worker.directory+L"\\us-names-v1.bin",records.data(),DWORD(records.size()*sizeof(Security)));
}
bool sinaPage(const std::string& body,Array& list) {
    std::string json;
    if (!sinaUtf8(body,json)) return false;
    Object root;
    if (!parseJson("{\"list\":"+json+"}",root)) {
        // Older Sina nodes send JS object literals. Quote bare field names
        // outside string values without evaluating any server-provided code.
        std::string fixed;
        bool quoted=false,key=false;
        for (size_t i=0;i<json.size();++i) {
            char c=json[i];
            if (quoted && c=='\\' && i+1<json.size()) {
                fixed+=c;
                fixed+=json[++i];
                continue;
            }
            if (!quoted && key && ((c>='a' && c<='z') || (c>='A' && c<='Z') || c=='_')) {
                size_t end=json.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_",i);
                if (end!=std::string::npos && json[end]==':') {
                    fixed+='"';
                    fixed.append(json,i,end-i);
                    fixed+='"';
                    i=end-1;
                    key=false;
                    continue;
                }
            }
            if (!quoted && c!=' ' && c!='\t' && c!='\r' && c!='\n') key=c=='{' || c==',';
            if (c=='"') quoted=!quoted;
            fixed+=c;
        }
        if (!parseJson("{\"list\":"+fixed+"}",root)) return false;
    }
    list=rows(root,L"list");
    return list!=NULL;
}
bool sinaGroup(CatalogWorker& worker,int group,bool simple,Items& out) {
    const wchar_t* nodes[]={L"hs_a",L"hs_s",L"etf_hq_fund",L"lof_hq_fund",L"close_fund",
                           L"hs_z",NULL,L"bjs_root",L"hs_b"};
    PCWSTR host=L"vip.stock.finance.sina.com.cn",referer=L"https://vip.stock.finance.sina.com.cn/mkt/";
    PCWSTR suffix=simple ? L"Simple" : L"";
    wchar_t path[320];
    Object unused;
    std::string body;
    int total=0;
    // Some nodes only expose the regular count, even for Simple data.
    for (int pass=0;pass<=(simple ? 1 : 0) && !total;++pass) {
        swprintf_s(path,L"/quotes_service/api/json_v2.php/Market_Center.getHQNodeStockCount%s?node=%s",
                   pass ? L"" : suffix,nodes[group]);
        if (!download(host,path,referer,worker.stop,unused,NULL,&body)) continue;
        size_t start=body.find_first_not_of(" \t\r\n\"");
        if (start!=std::string::npos && body.find_first_not_of("0123456789\" \r\n",start)==std::string::npos)
            total=atoi(body.c_str()+start);
    }
    if (total<=0 || total>int(CatalogMax)) return false;
    int size=simple ? 1000 : 80;
    out.clear();
    for (int page=1,received=0;received<total;++page) {
        if (WaitForSingleObject(worker.stop,page==1 ? 0 : 120)!=WAIT_TIMEOUT) return false;
        worker.report(CatalogBusy,group,page,(total+size-1)/size);
        swprintf_s(path,L"/quotes_service/api/json_v2.php/Market_Center.getHQNodeData%s?node=%s&page=%d&num=%d&sort=symbol&asc=1",
                   suffix,nodes[group],page,size);
        Array list;
        for (int attempt=0;attempt<2;++attempt) {
            if (attempt && WaitForSingleObject(worker.stop,500)!=WAIT_TIMEOUT) return false;
            if (download(host,path,referer,worker.stop,unused,NULL,&body) && sinaPage(body,list)) break;
        }
        if (!list) return false;
        Object row;
        int n=0;
        for (;n<=size && SUCCEEDED(list->GetObjectAt(n,row.ReleaseAndGetAddressOf()));++n) {
            std::wstring code=text(row,L"symbol"),name=text(row,L"name");
            if (code.empty() || name.empty()) return false;
            _wcsupr_s(&code[0],code.size()+1);
            if (code.size()==6 && group==Beijing) code=L"BJ"+code;
            if (code.size()!=8 || !validSymbol(code.c_str()) || american(code.c_str())) continue;
            if (group==Beijing || (group==IndicesList && !code.compare(2,3,L"899"))) code.replace(0,2,L"BJ");
            append(out,code,name);
        }
        if (page==1 && n<total && n<size && (n==20 || n==40 || n==50 || n==80 || n==100)) size=n;
        if (n!=std::min(total-received,size)) return false;
        received+=n;
    }
    if (out.size()<size_t(total/2)) return false;
    std::sort(out.begin(),out.end(),lessSymbol);
    return !out.empty() && std::adjacent_find(out.begin(),out.end(),sameCode)==out.end();
}
bool refreshGroup(CatalogWorker& worker,int group,Items& batch) {
    if (group==UsList) return nasdaq(worker,batch);
    if (sinaGroup(worker,group,true,batch) || sinaGroup(worker,group,false,batch)) return true;
    batch.clear();
    return WaitForSingleObject(worker.stop,0)==WAIT_TIMEOUT && eastGroup(worker,group,batch);
}
bool ensure(CatalogWorker& worker,bool force) {
    int day=today();
    CatalogView existing;
    if (!existing.open(worker.directory,false) && importLegacy(worker.directory)) {
        existing.open(worker.directory,false);
        worker.report(CatalogBusy);
    }
    if (!force && existing.day()==day) return true;
    Items items;
    for (unsigned i=0;i<existing.count();++i) items.push_back(existing[i]);
    existing.close();
    const Group order[]={IndicesList,Beijing,UsList,Stocks,Etfs,Lofs,Bshares,ClosedFunds,Bonds};
    std::wstring failed;
    bool changed=false;
    for (int k=0;k<GroupCount;++k) {
        Group group=order[k];
        worker.report(CatalogBusy,group,1);
        Items batch;
        bool ok=refreshGroup(worker,group,batch);
        if (WaitForSingleObject(worker.stop,0)!=WAIT_TIMEOUT) return false;
        if (today()!=day) { wcscpy_s(worker.error,L"日期已切换，请重新刷新"); return false; }
        if (!ok || batch.empty()) {
            if (!failed.empty()) failed+=L"、";
            failed+=groupName(group);
            continue;
        }
        if (group==IndicesList) append(batch,L"BJ899050",L"北证50");
        for (size_t j=0;j<batch.size();++j)
            batch[j].group=group==Stocks && batch[j].symbol[0]==L'B' ? Beijing : group;
        for (size_t j=0;j<items.size();++j)
            if (items[j].group!=group) batch.push_back(items[j]);
        std::stable_sort(batch.begin(),batch.end(),lessSymbol);
        batch.erase(std::unique(batch.begin(),batch.end(),sameCode),batch.end());
        items.swap(batch);
        changed=true;
        // Publish complete groups immediately, without marking a partial refresh current.
        if (!persist(worker.directory,items,k==GroupCount-1 && failed.empty() ? day : 0)) {
            swprintf_s(worker.error,L"保存目录失败 · Windows 错误 %lu",GetLastError());
            return false;
        }
        worker.report(CatalogBusy,group);
    }
    if (!items.empty() && WaitForSingleObject(worker.stop,0)==WAIT_TIMEOUT) {
        worker.report(CatalogBusy,UsList,1);
        refreshUsNames(worker,items);
    }
    if (failed.empty()) return true;
    if (!changed) wcscpy_s(worker.error,L"目录暂不可用，仍可使用缓存或输入代码");
    else swprintf_s(worker.error,L"%s未更新，已保留原有数据",failed.c_str());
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


