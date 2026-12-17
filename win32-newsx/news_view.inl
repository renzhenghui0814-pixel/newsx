// Direct2D headline list. Text comes from the atomic board file; bitmaps are
// device-dependent and live only while their cards intersect the viewport.
namespace headlines {
ID2D1Bitmap* images[news::Limit]={};
unsigned tried[news::Limit]={};
unsigned revision=0;
bool choosing=false;
const int intervals[]={1,5,10,15,30,60};
int limit() { return std::max(0,int(56+flashBoard.count*FlashStep-footerY())); }
void clearImages() {
    for (int i=0;i<news::Limit;++i) {
        release(images[i]);
        tried[i]=0;
    }
}
int first() { return page==Flash && !inTray && !compact && !reading ? flashScroll/FlashStep : -1; }
void scroll(int offset) {
    flashScroll=std::max(0,std::min(limit(),offset));
    client.requestNews(first());
}
void sync() {
    unsigned next=client.newsStatus().revision;
    if (!next || next==revision) return;
    news::Board incoming={};
    if (news::load(client.directory(),incoming)) {
        if (flashScroll>0 && flashBoard.count) {
            int old=flashScroll/FlashStep;
            for (int i=0;i<incoming.count;++i) {
                if (incoming.items[i].id==flashBoard.items[old].id) {
                    flashScroll+=(i-old)*FlashStep;
                    break;
                }
            }
        }
        flashBoard=incoming;
        if (pressed>=StoryBase && pressed<StoryBase+news::Limit) pressed=None;
        clearImages();
        scroll(flashScroll);
    }
    revision=next;
}
void stamp(wchar_t (&out)[40],LONGLONG seconds,bool full) {
    out[0]=0;
    if (!seconds) return;
    __time64_t beijing=seconds+28800;
    tm t={};
    if (_gmtime64_s(&t,&beijing)) return;
    LONGLONG days=(_time64(NULL)+28800)/86400-beijing/86400;
    if (!full) swprintf_s(out,L"%02d:%02d",t.tm_hour,t.tm_min);
    else if (days==0 || days==1)
        swprintf_s(out,L"%s %02d:%02d",days ? L"昨天" : L"今天",t.tm_hour,t.tm_min);
    else swprintf_s(out,L"%02d/%02d %02d:%02d",t.tm_mon+1,t.tm_mday,t.tm_hour,t.tm_min);
}
void textBlock(PCWSTR value,Font font,float x,float top,float width,float h,UINT ink,bool wrap=false) {
    fonts[font]->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    IDWriteTextLayout* layout=NULL;
    if (FAILED(writeFactory->CreateTextLayout(value,UINT32(wcslen(value)),fonts[font],width,h,&layout))) return;
    layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    if (wrap) {
        layout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
        layout->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM,20,15);
    }
    IDWriteInlineObject* ellipsis=NULL;
    DWRITE_TRIMMING trim={DWRITE_TRIMMING_GRANULARITY_CHARACTER,0,0};
    if (SUCCEEDED(writeFactory->CreateEllipsisTrimmingSign(fonts[font],&ellipsis))) {
        layout->SetTrimming(&trim,ellipsis);
        release(ellipsis);
    }
    canvas->DrawTextLayout(D2D1::Point2F(x,top),layout,color(ink),D2D1_DRAW_TEXT_OPTIONS_CLIP);
    release(layout);
}
PCWSTR emptyText() {
    if (client.state()==market::Stopped || client.state()==market::StartError) return L"资讯服务未启动";
    return client.newsStatus().failed ? L"财联社加载失败，请稍后刷新" : L"正在加载财联社快讯…";
}
ID2D1Bitmap* cover(int i) {
    if (!flashBoard.items[i].image[0]) return NULL;
    unsigned serial=client.newsStatus().covers+1;
    if (!images[i] && tried[i]!=serial) {
        tried[i]=serial;
        news::Cover data;
        if (news::read(news::path(client.directory(),i),data) && data.id==flashBoard.items[i].id) {
            D2D1_BITMAP_PROPERTIES props=D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED));
            canvas->CreateBitmap(D2D1::SizeU(news::CoverWidth,news::CoverHeight),data.pixels,
                news::CoverWidth*4,props,&images[i]);
        }
    }
    return images[i];
}
void footer(bool busy,bool failed,int minutes,LONGLONG fetched,PCWSTR source);
void draw() {
    float bottom=footerY();
    if (!flashBoard.count) label(emptyText(),Body,12,(bottom+50)/2,368,ui.muted,center);
    canvas->PushAxisAlignedClip(D2D1::RectF(0,50,392,bottom),D2D1_ANTIALIAS_MODE_ALIASED);
    for (int i=0;i<flashBoard.count;++i) {
        Bounds b=bounds(StoryBase+i);
        if (b.y+b.h<=50 || b.y>=bottom) { release(images[i]); tried[i]=0; continue; }
        const news::Article& item=flashBoard.items[i];
        bool over=hover==StoryBase+i;
        box(b.x,b.y,b.w,b.h,11,over ? ui.highlight : ui.panel);
        box(b.x,b.y,b.w,b.h,11,over ? ui.accent : ui.line,true);
        float x=b.x+11;
        ID2D1Bitmap* image=cover(i);
        if (image) {
            canvas->DrawBitmap(image,D2D1::RectF(x,b.y+11,x+82,b.y+87));
            x+=92;
        }
        float w=b.x+b.w-11-x;
        textBlock(item.title,Heading,x,b.y+8,w,40,over ? ui.accent : ui.ink,true);
        if (*item.brief) textBlock(item.brief,Label,x,b.y+50,w,18,ui.muted);
        wchar_t when[40],reads[48]={};
        stamp(when,item.published,true);
        if (item.reads>=100000000) swprintf_s(reads,L"阅读 %.1f亿",item.reads/1e8);
        else if (item.reads>=10000) swprintf_s(reads,L"阅读 %.1f万",item.reads/1e4);
        else if (item.reads>=0) swprintf_s(reads,L"阅读 %I64d",item.reads);
        label(reads,Small,x,b.y+81,120,ui.muted);
        label(when,Small,x+w-104,b.y+81,104,ui.muted,right);
    }
    canvas->PopAxisAlignedClip();
    if (limit()) {
        float h=(bottom-58)*(bottom-58)/(flashBoard.count*FlashStep);
        box(386,54+(bottom-58-h)*flashScroll/limit(),3,h,1.5f,ui.muted);
    }
    const market::NewsStatus& state=client.newsStatus();
    footer(state.busy,state.failed,state.minutes,flashBoard.fetched,L"财联社");
}
void footer(bool busy,bool failed,int minutes,LONGLONG fetched,PCWSTR source) {
    float bottom=footerY();
    stroke(12,bottom,380,bottom,ui.line,1);
    icons::button(icons::Sliders,FlashSettings,bounds(FlashSettings),choosing,ui.ink);
    icons::button(icons::Refresh,FlashRefresh,bounds(FlashRefresh),busy,ui.ink);
    wchar_t status[100],time[40];
    stamp(time,fetched,true);
    failed=failed || client.state()==market::Stopped || client.state()==market::StartError;
    PCWSTR note=failed ? (fetched ? L"刷新失败 · 缓存" : L"刷新失败") :
                busy ? L"正在刷新…" : source;
    swprintf_s(status,L"%s  %s",note,time);
    label(status,Small,90,bottom+23,284,failed ? ui.orange : ui.muted,right);
    if (choosing) {
        box(12,bottom-225,162,222,10,ui.panel);
        box(12,bottom-225,162,222,10,ui.line,true);
        label(L"自动刷新间隔",Label,26,bottom-206,132,ui.muted);
        for (int i=0;i<int(_countof(intervals));++i) {
            Bounds b=bounds(IntervalBase+i);
            if (hover==IntervalBase+i) box(b.x,b.y,b.w,b.h,6,ui.highlight);
            wchar_t value[24];
            swprintf_s(value,L"%d 分钟",intervals[i]);
            bool current=intervals[i]==minutes;
            label(value,Body,b.x+9,b.y+14,102,current ? ui.accent : ui.ink);
            if (current) icons::draw(icons::Check,b.x+123,b.y+14,ui.accent,16);
        }
    }
}
void setInterval(HWND hwnd,int i) {
    market::Settings config;
    market::Symbols symbols;
    market::initialize(symbols);
    bool ok=market::load(config,symbols);
    if (page==Hot) config.hotMinutes=intervals[i];
    else config.headlineMinutes=intervals[i];
    if (ok && market::saveSettings(config,symbols)) {
        if (page==Hot) client.requestHot(config.hotMinutes);
        else client.requestNews(first(),false,config.headlineMinutes);
    }
    else MessageBoxW(hwnd,L"刷新间隔保存失败",app,MB_ICONWARNING);
}
}
#include "reader.inl"