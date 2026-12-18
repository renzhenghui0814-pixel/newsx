#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "stock_logo.h"
#include "chart_http.h"
#include "market_store.h"
#include <wincodec.h>
#include <algorithm>
#include <map>

namespace stocklogo {
namespace {
using namespace market::chartapi;

bool decode(IWICImagingFactory* factory,std::string& bytes,Tile& tile) {
    if (bytes.size()<32 || bytes.size()>1024*1024 || memcmp(bytes.data(),"\x89PNG\r\n\x1a\n",8)) return false;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICBitmapScaler> scaler;
    ComPtr<IWICFormatConverter> converter;
    UINT w=0,h=0;
    if (FAILED(factory->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromMemory(reinterpret_cast<BYTE*>(&bytes[0]),DWORD(bytes.size()))) ||
        FAILED(factory->CreateDecoderFromStream(stream.Get(),NULL,WICDecodeMetadataCacheOnDemand,&decoder)) ||
        FAILED(decoder->GetFrame(0,&frame)) || FAILED(frame->GetSize(&w,&h)) ||
        w<8 || h<8 || w>2048 || h>2048) return false;
    const UINT side=std::max(w,h);
    UINT width=std::max(1u,w*Edge/side),height=std::max(1u,h*Edge/side);
    ZeroMemory(&tile,sizeof(tile));
    UINT offset=(Edge-height)/2*Edge+(Edge-width)/2;
    if (FAILED(factory->CreateBitmapScaler(&scaler)) ||
        FAILED(scaler->Initialize(frame.Get(),width,height,WICBitmapInterpolationModeFant)) ||
        FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(scaler.Get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,
            NULL,0,WICBitmapPaletteTypeCustom)) ||
        FAILED(converter->CopyPixels(NULL,Edge*4,UINT(sizeof(tile))-offset*4,
            reinterpret_cast<BYTE*>(tile.pixels+offset)))) return false;
    // Transparent white marks can be rendered on a dark backing.
    int visible=0,opaque=0,clear=0;
    for (UINT i=0;i<Edge*Edge;++i) {
        const BYTE* p=reinterpret_cast<const BYTE*>(&tile.pixels[i]);
        if (p[3]>192) ++opaque;
        if (p[3]<16) ++clear;
        if (std::min(p[0],std::min(p[1],p[2]))+24<p[3]) ++visible;
    }
    return visible>32 || (opaque>128 && clear>512);
}

bool fetchUS(IWICImagingFactory* factory,PCWSTR code,HANDLE stop,Tile& tile) {
    std::wstring ticker=code+2;
    std::replace(ticker.begin(),ticker.end(),L'-',L'.');
    std::wstring url=L"/ticker/"+ticker+L".png?size=128&fallback=none";
    Object unused;
    std::string bytes;
    if (!download(L"logoapi.sh",url.c_str(),NULL,stop,unused,NULL,&bytes) ||
        !decode(factory,bytes,tile)) return false;
    // Avoid replacing an existing symbol with an illegible horizontal banner.
    int top=Edge,bottom=-1;
    for (int i=0;i<int(Edge*Edge);++i) if ((tile.pixels[i]>>24)>=64) {
        top=std::min(top,i/int(Edge));
        bottom=i/int(Edge);
    }
    return bottom-top+1>=int(Edge/4);
}

bool fetch(IWICImagingFactory* factory,PCWSTR symbol,HANDLE stop,Tile& tile) {
    std::wstring ticker=symbol+2;
    if (!market::american(symbol)) ticker+=symbol[0]==L'B' ? L".BJ" : symbol[1]==L'H' ? L".SS" : L".SZ";
    const wchar_t* hosts[]={L"financialmodelingprep.com",L"companiesmarketcap.com"};
    const wchar_t* prefix[]={L"/image-stock/",L"/img/company-logos/png/64/"};
    for (int i=0;i<2 && WaitForSingleObject(stop,0)==WAIT_TIMEOUT;++i) {
        Object unused;
        std::string bytes;
        std::wstring url=prefix[i]+ticker+L".png";
        if (download(hosts[i],url.c_str(),NULL,stop,unused,NULL,&bytes) && decode(factory,bytes,tile)) return true;
    }
    return false;
}
bool current(const std::wstring& file,bool allowExpired=false) {
    WIN32_FILE_ATTRIBUTE_DATA meta={};
    if (!GetFileAttributesExW(file.c_str(),GetFileExInfoStandard,&meta) ||
        meta.nFileSizeHigh || meta.nFileSizeLow!=sizeof(Tile)) return false;
    if (allowExpired) return true;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    ULARGE_INTEGER stamp,clock;
    stamp.LowPart=meta.ftLastWriteTime.dwLowDateTime;
    stamp.HighPart=meta.ftLastWriteTime.dwHighDateTime;
    clock.LowPart=now.dwLowDateTime;
    clock.HighPart=now.dwHighDateTime;
    return clock.QuadPart-stamp.QuadPart<30ULL*86400*10000000;
}
}
void Worker::run() {
    if (directory.empty() || FAILED(CoInitializeEx(NULL,COINIT_MULTITHREADED))) return;
    ComPtr<IWICImagingFactory> factory;
    HANDLE signals[]={stop,request};
    std::map<std::wstring,ULONGLONG> retry;
    while (WaitForMultipleObjects(2,signals,FALSE,INFINITE)==WAIT_OBJECT_0+1) {
        market::LogoList list;
        { market::Lock lock(mutex); list=commands->logos; }
        for (int i=0;i<list.count && i<int(_countof(list.codes));++i) {
            if (WaitForSingleObject(stop,0)!=WAIT_TIMEOUT) break;
            PCWSTR code=list.codes[i];
            if (code[8] || !company(code)) continue;
            const bool us=market::usStock(code);
            std::wstring file=us ? apiPath(directory,code) : path(directory,code);
            if (current(file) || retry[code]>GetTickCount64()) continue;
            if (!factory && FAILED(CoCreateInstance(CLSID_WICImagingFactory,NULL,CLSCTX_INPROC_SERVER,
                                                      IID_PPV_ARGS(&factory)))) break;
            Tile tile;
            bool found=us && fetchUS(factory.Get(),code,stop,tile);
            if (us && !found) {
                retry[code]=GetTickCount64()+30*60*1000;
                // Keep a previously successful LogoAPI image on transient errors.
                if (!current(file,true)) {
                    file=path(directory,code);
                    if (!current(file)) found=fetch(factory.Get(),code,stop,tile);
                }
            } else if (!us) found=fetch(factory.Get(),code,stop,tile);
            if (found && market::writeAtomic(file,&tile,sizeof(tile))) {
                { market::Lock lock(mutex); ++view->logoRevision; }
                SetEvent(changed);
            } else retry[code]=GetTickCount64()+30*60*1000;
            // Switch to the most recent visible page after an in-flight request.
            { market::Lock lock(mutex); if (memcmp(&list,&commands->logos,sizeof(list))) break; }
        }
    }
    factory.Reset();
    CoUninitialize();
}
}
