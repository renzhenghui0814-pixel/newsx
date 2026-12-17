#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "chart_http.h"
#include <winhttp.h>
#include <wrl.h>
#include <wrl/wrappers/corewrappers.h>
#include <windows.data.json.h>
#include <algorithm>
#include <sstream>
#include <map>
#include <ctime>

namespace market {
namespace chartapi {
using namespace Microsoft::WRL;
using namespace Microsoft::WRL::Wrappers;
using namespace ABI::Windows::Data::Json;
typedef ComPtr<IJsonObject> Object;
typedef ComPtr<IJsonArray> Array;

struct Http {
    HINTERNET handle;
    explicit Http(HINTERNET h) : handle(h) {}
    ~Http() { if (handle) WinHttpCloseHandle(handle); }
private:
    Http(const Http&);
    Http& operator=(const Http&);
};

int today() {
    __time64_t now=_time64(NULL)+8*3600;
    tm local={};
    _gmtime64_s(&local,&now);
    return (local.tm_year+1900)*10000+(local.tm_mon+1)*100+local.tm_mday;
}
int dateOf(const std::wstring& text) {
    int value=0,count=0;
    for (size_t i=0;i<text.size() && count<8;++i) {
        if (text[i]>=L'0' && text[i]<=L'9') {
            value=value*10+text[i]-L'0';
            ++count;
        }
    }
    return value;
}
Object child(const Object& obj,PCWSTR key) {
    Object result;
    if (obj) obj->GetNamedObject(HStringReference(key).Get(),&result);
    return result;
}
Array rows(const Object& obj,PCWSTR key) {
    Array result;
    if (obj) obj->GetNamedArray(HStringReference(key).Get(),&result);
    return result;
}
std::wstring text(const Object& obj,PCWSTR key) {
    HString value;
    if (!obj || FAILED(obj->GetNamedString(HStringReference(key).Get(),value.GetAddressOf()))) return L"";
    return value.GetRawBuffer(NULL);
}
double number(const Object& obj,PCWSTR key) {
    double value=0;
    if (obj && SUCCEEDED(obj->GetNamedNumber(HStringReference(key).Get(),&value))) return value;
    return _wtof(text(obj,key).c_str());
}
static Http session(NULL);
bool download(PCWSTR host,PCWSTR path,PCWSTR referer,HANDLE stop,Object& root,DWORD* failure,std::string* raw,
              PCWSTR headers,const char* form) {
    // A single thread-safe session shares the WinHTTP connection pool. The
    // catalog endpoint still gets a fresh connection per page like the old app.
    static INIT_ONCE once=INIT_ONCE_STATIC_INIT;

    if (failure) *failure=0;
    PVOID ignored=NULL;
    BOOL pending=FALSE;
    if (!InitOnceBeginInitialize(&once,0,&pending,&ignored)) return false;
    if (pending) {
        session.handle=WinHttpOpen(L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 Chrome/131.0.0.0 Safari/537.36",
            WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,NULL,NULL,0);
        if (session.handle) WinHttpSetTimeouts(session.handle,4000,4000,6000,12000);
        InitOnceComplete(&once,session.handle ? 0 : INIT_ONCE_INIT_FAILED,NULL);
    }
    if (!session.handle) { if (failure) *failure=GetLastError(); return false; }
    Http connection(WinHttpConnect(session.handle,host,INTERNET_DEFAULT_HTTPS_PORT,0));
    if (!connection.handle) { if (failure) *failure=GetLastError(); return false; }
    Http request(WinHttpOpenRequest(connection.handle,form ? L"POST" : L"GET",path,NULL,referer,NULL,
                                    WINHTTP_FLAG_SECURE|WINHTTP_FLAG_REFRESH|WINHTTP_FLAG_ESCAPE_DISABLE_QUERY|WINHTTP_FLAG_ESCAPE_DISABLE));
    if (!request.handle) { if (failure) *failure=GetLastError(); return false; }
    DWORD decompression=WINHTTP_DECOMPRESSION_FLAG_GZIP|WINHTTP_DECOMPRESSION_FLAG_DEFLATE;
    WinHttpSetOption(request.handle,WINHTTP_OPTION_DECOMPRESSION,&decompression,sizeof(decompression));
    if (failure) {
        DWORD disable=WINHTTP_DISABLE_KEEP_ALIVE;
        WinHttpSetOption(request.handle,WINHTTP_OPTION_DISABLE_FEATURE,&disable,sizeof(disable));
    }
    DWORD bytes=form ? DWORD(strlen(form)) : 0;
    if (!WinHttpSendRequest(request.handle,headers,headers ? DWORD(-1) : 0,
                            const_cast<char*>(form),bytes,bytes,0) ||
        !WinHttpReceiveResponse(request.handle,NULL)) {
        if (failure) *failure=GetLastError();
        return false;
    }
    DWORD status=0,length=sizeof(status);
    if (!WinHttpQueryHeaders(request.handle,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,
        NULL,&status,&length,NULL) || status!=200) {
        if (failure) *failure=status ? status : GetLastError();
        return false;
    }
    std::string body;
    char buffer[8192];
    const size_t limit=failure ? 1024*1024 : 8*1024*1024;
    while (body.size()<limit) {
        DWORD read=0;
        if (WaitForSingleObject(stop,0)!=WAIT_TIMEOUT) return false;
        if (!WinHttpReadData(request.handle,buffer,sizeof(buffer),&read)) {
            if (failure) *failure=GetLastError();
            return false;
        }
        if (!read) break;
        body.append(buffer,read);
    }
    if (raw && !body.empty() && body.size()<limit) {
        raw->swap(body);
        return true;
    }
    if (body.empty() || body.size()>=limit || !parseJson(body,root)) {
        if (failure) *failure=ERROR_INVALID_DATA;
        return false;
    }
    return true;
}
bool parseJson(const std::string& body,Object& root) {
    if (body.empty()) return false;
    std::wstring json(body.size(),L'\0');
    int size=MultiByteToWideChar(CP_UTF8,0,body.data(),int(body.size()),&json[0],int(json.size()));
    HString raw;
    ComPtr<IJsonObjectStatics> parser;
    return size && SUCCEEDED(raw.Set(json.c_str(),size)) &&
        SUCCEEDED(RoGetActivationFactory(HStringReference(RuntimeClass_Windows_Data_Json_JsonObject).Get(),
                                        IID_PPV_ARGS(&parser))) && SUCCEEDED(parser->Parse(raw.Get(),&root));
}
}
}