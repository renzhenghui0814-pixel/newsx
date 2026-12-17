#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "news.h"
#include "chart_http.h"
#include "market_store.h"
#include <wincodec.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace news {
namespace {
using namespace market::chartapi;
const wchar_t endpoint[]=L"/v3/depth/home/assembled/1000?appName=CailianpressWeb&os=web&sv=8.7.9&sign=10bdc2da403ad7415bb639aa22dc6cd3";
LONGLONG integer(const Object& row,PCWSTR key,LONGLONG fallback=0) {
    double n=0;
    if (FAILED(row->GetNamedNumber(HStringReference(key).Get(),&n))) {
        std::wstring raw=text(row,key);
        if (raw.empty() || raw.find_first_not_of(L"0123456789")!=std::wstring::npos) return fallback;
        n=_wtof(raw.c_str());
    }
    return n>=0 && n<9e15 ? LONGLONG(n) : fallback;
}
std::wstring clean(std::wstring s) {
    for (size_t i=0;i<s.size();++i) if (s[i]<32) s[i]=L' ';
    s.erase(0,s.find_first_not_of(L" 　"));
    s.erase(s.find_last_not_of(L" 　")+1);
    return s;
}
bool fetch(HANDLE stop,Board& board) {
    Object root;
    if (!download(L"www.cls.cn",endpoint,L"https://www.cls.cn/",stop,root)) return false;
    Object data=child(root,L"data");
    PCWSTR keys[]={L"top_article",L"depth_list"};
    for (int k=0;k<2;++k) {
        Array list=rows(data,keys[k]);
        for (unsigned i=0;list && i<512;++i) {
            Object row;
            if (FAILED(list->GetObjectAt(i,&row))) break;
            boolean ad=false;
            row->GetNamedBoolean(HStringReference(L"is_ad").Get(),&ad);
            Article a={};
            a.id=integer(row,L"id");
            if (!a.id || ad || integer(row,L"is_ad")) continue;
            std::wstring title=clean(text(row,L"title"));
            if (title.empty()) continue;
            int pos=0;
            while (pos<board.count && board.items[pos].id!=a.id) ++pos;
            if (pos<board.count) continue;
            a.published=integer(row,L"ctime");
            if (a.published>1000000000000LL) a.published/=1000;
            if (a.published>4102444800LL) continue;
            a.reads=integer(row,L"reading_num",-1);
            wcsncpy_s(a.title,title.c_str(),_TRUNCATE);
            wcsncpy_s(a.brief,clean(text(row,L"brief")).c_str(),_TRUNCATE);
            std::wstring image=text(row,L"image");
            if (image.empty()) image=text(row,L"img");
            if (image.size()<_countof(a.image)) wcscpy_s(a.image,image.c_str());
            pos=0;
            while (pos<board.count && board.items[pos].published>=a.published) ++pos;
            if (pos>=Limit) continue;
            if (board.count<Limit) ++board.count;
            for (int j=board.count-1;j>pos;--j) board.items[j]=board.items[j-1];
            board.items[pos]=a;
        }
    }
    board.fetched=_time64(NULL);
    return board.count>0;
}
#include "article.inl"
#include "weibo.inl"
// Bound both source and output dimensions before allocating pixel buffers.
bool decodeImage(std::wstring url,HANDLE stop,Cover* cover,LONGLONG id,const std::wstring& file) {
    if (url.find(L"//")==0) url=L"https:"+url;
    if (url.find(L"http://")==0) url.replace(0,4,L"https");
    if (url.find(L"https://")!=0 || url.find_first_of(L"\r\n\\")!=std::wstring::npos) return false;
    size_t slash=url.find(L'/',8);
    if (slash==std::wstring::npos) return false;
    std::wstring host=url.substr(8,slash-8);
    if (host.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-")!=std::wstring::npos ||
        (host!=L"cls.cn" && (host.size()<7 || host.substr(host.size()-7)!=L".cls.cn"))) return false;
    Object ignored;
    std::string bytes;
    if (!download(host.c_str(),url.c_str()+slash,L"https://www.cls.cn/",stop,ignored,NULL,&bytes)) return false;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICBitmapClipper> clip;
    ComPtr<IWICBitmapScaler> scaler;
    ComPtr<IWICFormatConverter> converter;
    UINT w=0,h=0;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory,NULL,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromMemory(reinterpret_cast<BYTE*>(&bytes[0]),DWORD(bytes.size()))) ||
        FAILED(factory->CreateDecoderFromStream(stream.Get(),NULL,WICDecodeMetadataCacheOnDemand,&decoder)) ||
        FAILED(decoder->GetFrame(0,&frame)) || FAILED(frame->GetSize(&w,&h)) ||
        !w || !h || w>8192 || h>8192 || w*h>16000000) return false;
    int cw=std::min(int(w),int(h)*CoverWidth/CoverHeight),ch=std::min(int(h),int(w)*CoverHeight/CoverWidth);
    WICRect rect={(int(w)-cw)/2,(int(h)-ch)/2,cw,ch};
    int targetW=CoverWidth,targetH=CoverHeight;
    std::vector<BYTE> data;
    if (cover) cover->id=id;
    else {
        rect.X=rect.Y=0;
        rect.Width=w;
        rect.Height=h;
        double ratio=std::min(1.0,std::min(double(PictureWidth)/w,double(PictureHeight)/h));
        targetW=std::max(1,int(w*ratio));
        targetH=std::max(1,int(h*ratio));
        Picture info={id,targetW,targetH};
        data.resize(sizeof(info)+targetW*targetH*4);
        memcpy(&data[0],&info,sizeof(info));
    }
    BYTE* pixels=cover ? reinterpret_cast<BYTE*>(cover->pixels) : &data[sizeof(Picture)];
    bool decoded=SUCCEEDED(factory->CreateBitmapClipper(&clip)) && SUCCEEDED(clip->Initialize(frame.Get(),&rect)) &&
        SUCCEEDED(factory->CreateBitmapScaler(&scaler)) &&
        SUCCEEDED(scaler->Initialize(clip.Get(),targetW,targetH,WICBitmapInterpolationModeLinear)) &&
        SUCCEEDED(factory->CreateFormatConverter(&converter)) &&
        SUCCEEDED(converter->Initialize(scaler.Get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,
                                       NULL,0,WICBitmapPaletteTypeCustom)) &&
        SUCCEEDED(converter->CopyPixels(NULL,targetW*4,targetW*targetH*4,pixels));
    if (!decoded) return false;
    if (!cover) return market::writeAtomic(file,&data[0],DWORD(data.size()));
    // Round once at thumbnail resolution, keeping the pixels premultiplied.
    const int radius=14;
    for (int y=0;y<radius;++y) for (int x=0;x<radius;++x) {
        double dx=radius-x-0.5,dy=radius-y-0.5;
        double opacity=radius+0.5-std::sqrt(dx*dx+dy*dy);
        if (opacity>=1) continue;
        for (int corner=0;corner<4;++corner) {
            int row=corner&1 ? CoverHeight-1-y : y;
            int col=corner&2 ? CoverWidth-1-x : x;
            BYTE* px=reinterpret_cast<BYTE*>(&cover->pixels[row*CoverWidth+col]);
            for (int c=0;c<4;++c) px[c]=BYTE(px[c]*std::max(0.0,opacity));
        }
    }
    return true;
}
}
void Worker::runHot() {
    if (directory.empty()) return;
    HRESULT hr=RoInitialize(RO_INIT_MULTITHREADED);
    HANDLE signals[]={stop,request};
    HotBoard board={};
    LONGLONG now=_time64(NULL);
    bool cached=loadHot(directory,board);
    LONGLONG due=cached && board.fetched<=now ? board.fetched+minutes*60 : now;
    market::HotStatus status={cached ? 1u : 0u,minutes,false,false};
    auto publish=[&]() {
        { market::Lock lock(mutex); view->hot=status; }
        SetEvent(changed);
    };
    publish();
    while (WaitForSingleObject(stop,0)==WAIT_TIMEOUT) {
        now=_time64(NULL);
        LONG interval=InterlockedExchange(&commands->hotMinutes,0);
        if (interval>=1 && interval<=1440) {
            status.minutes=interval;
            if (!status.failed && due>now) due=now+interval*60;
            publish();
        }
        if (InterlockedExchange(&commands->hotRefresh,0) || now>=due) {
            status.busy=true;
            publish();
            ZeroMemory(&board,sizeof(board));
            status.failed=!fetchHot(stop,board) || !market::writeAtomic(hotPath(directory),&board,sizeof(board));
            status.busy=false;
            if (!status.failed) ++status.revision;
            publish();
            due=_time64(NULL)+(status.failed ? 60 : status.minutes*60);
            continue;
        }
        DWORD wait=DWORD(std::min<LONGLONG>(due-now,86400)*1000);
        if (WaitForMultipleObjects(2,signals,FALSE,wait)==WAIT_FAILED) break;
    }
    if (SUCCEEDED(hr)) RoUninitialize();
}
void Worker::run() {
    if (directory.empty()) return;
    HRESULT hr=RoInitialize(RO_INIT_MULTITHREADED);
    HANDLE signals[]={stop,request};
    Board board={};
    bool cached=load(directory,board);
    LONGLONG now=_time64(NULL);
    LONGLONG due=cached && board.fetched<=now ? board.fetched+minutes*60 : now;
    market::NewsStatus status={};
    status.minutes=minutes;
    status.revision=1;
    { market::Lock lock(mutex); view->news=status; }
    SetEvent(changed);
    unsigned attempted=0;
    Pictures pictures;
    size_t image=0;
    while (WaitForSingleObject(stop,0)==WAIT_TIMEOUT) {
        unsigned serial;
        LONGLONG id;
        {
            market::Lock lock(mutex);
            serial=commands->articleRequest;
            id=commands->articleId;
        }
        if (serial!=status.articleRequest) {
            pictures.clear();
            image=0;
            status.articleImages=0;
            status.articleFailed=id>0 && !fetchArticle(id,stop,directory,pictures);
            status.articleRequest=serial;
            if (status.articleFailed) pictures.clear();
            status.articleComplete=pictures.empty();
            { market::Lock lock(mutex); view->news=status; }
            SetEvent(changed);
            continue;
        }
        if (image<pictures.size()) {
            int index=int(image++);
            bool ok=decodeImage(pictures[index],stop,NULL,id,articlePath(directory,index));
            if (ok) status.articleImages|=1u<<index;
            status.articleComplete=image==pictures.size();
            if (ok || status.articleComplete) {
                { market::Lock lock(mutex); view->news=status; }
                SetEvent(changed);
            }
            continue;
        }
        now=_time64(NULL);
        LONG interval=InterlockedExchange(&commands->newsMinutes,0);
        if (interval>=1 && interval<=1440) {
            status.minutes=minutes=interval;
            due=now+minutes*60;
            { market::Lock lock(mutex); view->news=status; }
            SetEvent(changed);
        }
        if (InterlockedExchange(&commands->newsRefresh,0) || now>=due) {
            status.busy=true;
            { market::Lock lock(mutex); view->news=status; }
            SetEvent(changed);
            Board fresh={};
            status.failed=!fetch(stop,fresh) || !market::writeAtomic(path(directory),&fresh,sizeof(fresh));
            status.busy=false;
            if (!status.failed) {
                board=fresh;
                ++status.revision;
            }
            attempted=0;
            ++status.covers;
            { market::Lock lock(mutex); view->news=status; }
            SetEvent(changed);
            due=_time64(NULL)+(status.failed ? 60 : minutes*60);
            continue;
        }
        int first=InterlockedCompareExchange(&commands->newsFirst,0,0);
        int i=first;
        if (first>=0 && first<board.count) {
            for (;i<board.count && i<first+10;++i) {
                if (!board.items[i].image[0] || (attempted&(1u<<i))) continue;
                attempted|=1u<<i;
                Cover cover;
                std::wstring file=path(directory,i);
                if (read(file,cover) && cover.id==board.items[i].id) continue;
                if (decodeImage(board.items[i].image,stop,&cover,board.items[i].id,file) && market::writeAtomic(file,&cover,sizeof(cover))) {
                    ++status.covers;
                    { market::Lock lock(mutex); view->news=status; }
                    SetEvent(changed);
                }
                break;
            }
            if (i<board.count && i<first+10) continue;
        }
        DWORD wait=DWORD(std::min<LONGLONG>(due-now,86400)*1000);
        if (WaitForMultipleObjects(2,signals,FALSE,wait)==WAIT_FAILED) break;
    }
    if (SUCCEEDED(hr)) RoUninitialize();
}
}