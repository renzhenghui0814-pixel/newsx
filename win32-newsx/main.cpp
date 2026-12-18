#define UNICODE
#define _UNICODE
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <imm.h>
#include <roapi.h>
#include "settings.h"
#include <memory>
#include <vector>

#include <d2d1.h>
#include <dwrite.h>
#include <algorithm>
#include <cwchar>
#include "market_client.h"
#include "market_format.h"
#include "news.h"
#include "stock_logo.h"
#include <wincodec.h>
#include <wrl/client.h>
#include "site_view.h"
#include <cmath>

namespace {
const int width=454, FeedCount=5;
int height=936;
float dockY() { return float(height-56); }
float footerY() { return dockY()-46; }
float feedHeight() { return (dockY()-376)/2; }
float feedRow() { return (feedHeight()-49)/FeedCount; }
float feedTop(bool hot) { return hot ? 350 : 362+feedHeight(); }
int detail=-1;
float chartTop() { return 194.0f; }
float chartEnd() { return dockY()-232; }
float plotBottom() { return chartEnd()-91; }
std::unique_ptr<market::Editor> editing;
bool closing=false,inTray=false;
DWORD WINAPI closeDeadline(void*) {
    Sleep(3000);
    TerminateProcess(GetCurrentProcess(),0);
    return 0;
}
const int compactHeight=44;
const wchar_t app[]=L"NewsX";
struct Palette {
    UINT background, border, ink, muted, accent, line, panel, up, down;
    UINT highlight, active, warm, orange, red, gold, redTag, warmTag, logo, control, controlInk;
};
const Palette dark={
    0x000000,0x444444,0xF2F2F2,0xBDBDBD,0x8CC8EF,0x373737,0x171717,0xFF9DA5,0x80DCB9,
    0x252729,0x253640,0x332720,0xFFB987,0xFF737F,0xFFB45E,0x59373F,0x59483F,0x071724,
    0x232323,0xDEDEDE
};
const Palette light={
    0xFFFFFF,0xAEBFC9,0x213340,0x536672,0x216DA6,0xD8E2E8,0xFFFFFF,0xB54450,0x14765D,
    0xEAF2FC,0xD5E8FF,0xFFF0E5,0xA94409,0xB92945,0x94600C,0xFFE2E9,0xFFE3CE,0xFFFFFF,
    0xE1EAF5,0x233F60
};
Palette ui=dark;
bool lightMode=false, minimal=false, compact=false;
enum Timer { Slide=1, Fold, Unfold, WebHover, HintTimer, DockSlide, HoverFrame, BreadthFrame };
float progress=0;
DWORD frameTime=0;
market::Client client;
const int CardCount=market::Fixed;
const float WatchTop=123;
int MaxRows=11;
float watchStep() { return (footerY()-WatchTop-4)/MaxRows; }
int watchOffset=0,watchVenue=0;
const LPCWSTR venues[]={L"全部",L"沪",L"深",L"北",L"美股"};
const int VenueCount=_countof(venues);
int filteredWatch(int row=-1) {
    const market::Symbols& s=client.data();
    int count=0;
    for (int i=0;i<s.watchCount;++i) {
        int id=s.watch[i];
        if (watchVenue && market::venue(s.codes[id])!=watchVenue) continue;
        if (row==count++) return id;
    }
    return row<0 ? count : -1;
}
int visibleRows() { return std::max(0,std::min(MaxRows,filteredWatch()-watchOffset)); }
template<class T> void release(T*& p) { if (p) p->Release(); p = NULL; }
ID2D1Factory* factory;
IDWriteFactory* writeFactory;
ID2D1RenderTarget* canvas;
ID2D1SolidColorBrush* brush;
namespace sky { void clear(); }
ID2D1StrokeStyle* roundStroke;
enum Font { Tiny, Small, Label, Body, Heading, Number, Brand, Hero, MarkCN, MarkLatin, Count };
IDWriteTextFormat* fonts[Count];
float scale;
#include "panel_frame.inl"
enum Page { Home, Watch, Hot, Flash, Discover, PageCount };
Page page=Home;
float webTop() { return page==Discover ? 49.0f : 89.0f; }

float pointerX=-1,pointerY=-1;
enum Target { ScrollThumb=-2, None=-1, ModeButton=0, ThemeButton, CloseButton, TabBase, BackButton=8, DeleteWatch, PeriodBase=80, AddWatch=90, Fronts, CardBase=10, TopicBase=20, StoryBase=40, VenueBase=180, DelayBase=500, StockBase=200, MoreFlash=92, FlashSettings, FlashRefresh, ArticleRefresh, MoreHot, WebBack, OpenRedNote, IntervalBase=150 };
news::Board flashBoard={};
news::HotBoard hotBoard={};
unsigned hotRevision=0;
int hotOffset=0;
int hotRows() { return int((footerY()-60)/51); }
int hotLimit() { return std::max(0,hotBoard.count-hotRows()); }
int hotVisible() { return std::min(hotRows(),hotBoard.count-hotOffset); }
void scrollHot(int pos) { hotOffset=std::max(0,std::min(pos,hotLimit())); }
PCWSTR hotEmpty() {
    if (client.state()==market::Stopped || client.state()==market::StartError) return L"资讯服务未启动";
    return client.hotStatus().failed ? L"微博热搜加载失败，请稍后刷新" : L"正在加载微博热搜…";
}
const int FlashStep=112;
int flashScroll=0;
bool reading=false;
namespace reader { void discardImages(); }
namespace headlines { extern bool choosing; void clearImages(); }
int hover=None, pressed=None;
bool tracking=false,movingPanel=false,draggedPanel=false;
POINT dragOrigin={};

struct Bounds {
    float x,y,w,h;
    bool contains(float px,float py) const {
        return px>=x && px<x+w && py>=y && py<y+h;
    }
};
Bounds bounds(int id) {
    if (id>=DelayBase) return Bounds{141,WatchTop+watchStep()*(id-DelayBase+0.5f),20,20};
    if (id>=StockBase) return Bounds{12,WatchTop+watchStep()*(id-StockBase),430,watchStep()};
    if (id>=VenueBase) return Bounds{15+85.0f*(id-VenueBase),59,82,28};
    if (id>=IntervalBase) return Bounds{18,footerY()-189+30.0f*(id-IntervalBase),150,29};
    if (id==MoreFlash || id==MoreHot) return Bounds{363,feedTop(id==MoreHot)+4,70,32};
    if (id==FlashSettings || id==FlashRefresh) return Bounds{id==FlashSettings ? 12.0f : 50.0f,footerY()+6,34,34};
    if (id==AddWatch || id==Fronts) return Bounds{id==AddWatch ? 12.0f : 50.0f,footerY()+6,34,34};
    if (id<=CloseButton) return Bounds{340+36.0f*id,9,30,30};
    if (id>=PeriodBase && id<PeriodBase+4) return Bounds{23+50.0f*(id-PeriodBase),chartTop()+7,44,26};
    if (id==OpenRedNote) return Bounds{(width-152)*0.5f,49+(dockY()-49)*0.40f-70,152,140};
    if (id==WebBack) return Bounds{370,51,36,32};
    if (id==DeleteWatch || id==ArticleRefresh) return Bounds{408,51,36,32};
    if (id==BackButton) return Bounds{8,51,34,32};
    if (id<CardBase) return Bounds{7+88.0f*(id-TabBase),dockY(),88,56};
    if (id<TopicBase) return Bounds{15+216.0f*((id-CardBase)%2),56+94.0f*((id-CardBase)/2),208,86};
    if (id<StoryBase) {
        if (page==Home) return Bounds{20,feedTop(true)+44+feedRow()*(id-TopicBase),414,feedRow()};
        return Bounds{12,55+(footerY()-60)*(id-TopicBase)/hotRows(),430,(footerY()-60)/hotRows()};
    }
    if (page==Home) return Bounds{20,feedTop(false)+44+feedRow()*(id-StoryBase),414,feedRow()};
    return Bounds{14,56.0f+FlashStep*(id-StoryBase)-flashScroll,426,FlashStep-8};
}
namespace removal { bool active(); int hit(float x,float y); }
bool showDeleteWatch() {
    return tracking && !removal::active() && detail>=0 && client.data().watched(detail);
}
int editorHit(float x,float y);
bool onScrollThumb(float x,float y);
int hit(LPARAM pos) {
    const float x=GET_X_LPARAM(pos)/scale,y=GET_Y_LPARAM(pos)/scale;
    if (compact) return None;
    if (onScrollThumb(x,y)) return ScrollThumb;
    if (removal::active()) return removal::hit(x,y);
    if (editing) return editorHit(x,y);
    if (tracking)
        for (int id=ModeButton;id<=CloseButton;++id)
            if (bounds(id).contains(x,y)) return id;
    for (int i=0;i<PageCount;++i)
        if (bounds(TabBase+i).contains(x,y)) return TabBase+i;
    if (reading || siteview::active()) {
        if (page==Discover) return None;
        if (bounds(BackButton).contains(x,y)) return BackButton;
        if (siteview::canBack() && bounds(WebBack).contains(x,y)) return WebBack;
        if (bounds(ArticleRefresh).contains(x,y)) return ArticleRefresh;
        return None;
    }
    if (detail>=0) {
        for (int i=0;i<4;++i)
            if (bounds(PeriodBase+i).contains(x,y)) return PeriodBase+i;
        if (showDeleteWatch() && bounds(DeleteWatch).contains(x,y)) return DeleteWatch;
        return bounds(BackButton).contains(x,y) ? BackButton : None;
    }
    int first=0,count=0;
    switch (page) {
    case Discover: return bounds(OpenRedNote).contains(x,y) ? OpenRedNote : None;
    case Home:
        if (bounds(MoreHot).contains(x,y)) return MoreHot;
        if (bounds(MoreFlash).contains(x,y)) return MoreFlash;
        for (int i=0;i<CardCount;++i)
            if (bounds(CardBase+i).contains(x,y)) return CardBase+i;
        for (int i=0;i<FeedCount;++i) {
            if (i<hotBoard.count && bounds(TopicBase+i).contains(x,y)) return TopicBase+i;
            if (i<flashBoard.count && bounds(StoryBase+i).contains(x,y)) return StoryBase+i;
        }
        break;
    case Watch:
        for (int i=VenueBase;i<VenueBase+VenueCount;++i) if (bounds(i).contains(x,y)) return i;
        if (tracking && bounds(AddWatch).contains(x,y)) return AddWatch;
        if (tracking && bounds(Fronts).contains(x,y)) return Fronts;
        first=StockBase; count=visibleRows();
        for (int i=0;i<count;++i)
            if (bounds(DelayBase+i).contains(x,y) && market::usStock(client.data().codes[filteredWatch(watchOffset+i)]))
                return DelayBase+i;
        break;
    case Hot:
    case Flash:
        if (bounds(FlashSettings).contains(x,y)) return FlashSettings;
        if (bounds(FlashRefresh).contains(x,y)) return FlashRefresh;
        if (headlines::choosing) {
            for (int i=0;i<6;++i) if (bounds(IntervalBase+i).contains(x,y)) return IntervalBase+i;
            return FlashSettings;
        }
        if (y<50 || y>=footerY()) return None;
        if (page==Hot) { first=TopicBase; count=hotVisible(); }
        else { first=StoryBase; count=flashBoard.count; }
        break;
    default: break;
    }
    for (int i=0;i<count;++i)
        if (bounds(first+i).contains(x,y)) return first+i;
    return None;
}
bool isTab(int id) { return id>=TabBase && id<TabBase+PageCount; }
int hintTarget=None;
float hintX=0,hintY=0;
void updateHover(HWND hwnd,int id) {
    if (hover==id) return;
    hover=id;
    hintTarget=None;
    KillTimer(hwnd,HintTimer);
    if (id>=0) SetTimer(hwnd,HintTimer,460,NULL);
    InvalidateRect(hwnd,NULL,FALSE);
}


bool init() {
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,&factory)) ||
        FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(&writeFactory)))) return false;
    D2D1_STROKE_STYLE_PROPERTIES style=D2D1::StrokeStyleProperties();
    style.lineJoin=D2D1_LINE_JOIN_ROUND;
    style.startCap=style.endCap=D2D1_CAP_STYLE_ROUND;
    if (FAILED(factory->CreateStrokeStyle(style,NULL,0,&roundStroke))) return false;
    const float sizes[] = {10.5f,11.5f,12,13,14,17,15,27,14,15};
    for (int i=0; i<Count; ++i) {
        if (FAILED(writeFactory->CreateTextFormat(i==MarkLatin ? L"Segoe UI Black" : i==Number || i==Brand || i==Hero ? L"Segoe UI" : L"Microsoft YaHei UI",
            NULL,i>=MarkCN ? DWRITE_FONT_WEIGHT_BLACK : i>=Heading ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
            DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,sizes[i],L"zh-CN",&fonts[i]))) return false;
        fonts[i]->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        fonts[i]->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
    return true;
}
namespace badges { void clear(); }
void discard() {
    sky::clear();
    badges::clear();
    reader::discardImages();
    headlines::clearImages();
    release(brush);
    release(canvas);
    frame::clearSurface();
}
void useNativeChildren(HWND hwnd,bool native) {
    const bool wantLayered=!native;
    if (frame::layered==wantLayered) return;
    discard();
    frame::setLayered(hwnd,wantLayered);
}
bool prepare(HWND hwnd) {
    if (canvas) return true;
    RECT r;
    GetClientRect(hwnd,&r);
    if (frame::layered && !frame::createSurface(r)) frame::setLayered(hwnd,false);
    if (!frame::layered) {
        ID2D1HwndRenderTarget* target=NULL;
        if (FAILED(factory->CreateHwndRenderTarget(
            D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE),
            D2D1::HwndRenderTargetProperties(hwnd,D2D1::SizeU(r.right,r.bottom)),&target))) return false;
        canvas=target;
    }
    canvas->SetDpi(96,96);
    canvas->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    canvas->SetTransform(D2D1::Matrix3x2F::Scale(scale,scale));
    if (FAILED(canvas->CreateSolidColorBrush(D2D1::ColorF(ui.ink),&brush))) {
        discard();
        return false;
    }
    return true;
}
ID2D1Brush* color(UINT rgb,float alpha=1) {
    brush->SetColor(D2D1::ColorF(rgb,alpha));
    return brush;
}
void box(float x,float y,float w,float h,float radius,UINT rgb,bool outline=false) {
    D2D1_ROUNDED_RECT rect = D2D1::RoundedRect(D2D1::RectF(x,y,x+w,y+h),radius,radius);
    if (outline) canvas->DrawRoundedRectangle(rect,color(rgb));
    else canvas->FillRoundedRectangle(rect,color(rgb));
}
void stroke(float x,float y,float a,float b,UINT rgb,float weight=1.4f) {
    canvas->DrawLine(D2D1::Point2F(x,y),D2D1::Point2F(a,b),color(rgb),weight);
}
void label(LPCWSTR s,Font font,float x,float cy,float w,UINT rgb,
           DWRITE_TEXT_ALIGNMENT align=DWRITE_TEXT_ALIGNMENT_LEADING,float opacity=1.f) {
    fonts[font]->SetTextAlignment(align);
    canvas->DrawText(s,static_cast<UINT32>(wcslen(s)),fonts[font],
        D2D1::RectF(x,cy-(font==Hero ? 19 : 12),x+w,cy+(font==Hero ? 19 : 12)),color(rgb,opacity),D2D1_DRAW_TEXT_OPTIONS_CLIP);
}
const DWRITE_TEXT_ALIGNMENT center = DWRITE_TEXT_ALIGNMENT_CENTER, right = DWRITE_TEXT_ALIGNMENT_TRAILING;

#include "icons.inl"

UINT quoteColor(const market::Formatted& f) {
    return f.direction>0 ? ui.up : f.direction<0 ? ui.down : ui.ink;
}
// US quotes carry the Beijing fetch date, while minutes use the US session date.
double intradayClose(const market::Quote& q,const market::Intraday& data) {
    return market::valid(q.previous) ? q.previous : data.previous;
}
void sparkline(float x,float y,const market::Intraday& t,const market::Quote& q,UINT c) {
    const double previous=intradayClose(q,t);
    if (!market::valid(previous)) return;
    double range=std::max(0.02,previous*0.002);
    int last=-1;
    for (int i=0;i<market::Minutes;++i) {
        if (!market::valid(t.prices[i])) continue;
        range=std::max(range,1.06*fabs(t.prices[i]-previous));
        last=i;
    }
    if (last<0) return;
    // One continuous stroke avoids the disconnected dots produced by many
    // individual subpixel DrawLine calls. Keep the full trading-day time axis.
    const float w=73,h=39;
    const float base=y+h/2;
    for (float p=0;p<w-2;p+=5) canvas->DrawLine(D2D1::Point2F(x+p,base),
        D2D1::Point2F(x+p+2,base),color(ui.muted,0.74f),0.6f);
    D2D1_POINT_2F points[market::Minutes];
    int n=0;
    for (int i=0;i<=last;++i) {
        if (!market::valid(t.prices[i])) continue;
        float rise=float((t.prices[i]-previous)/range);
        points[n++]=D2D1::Point2F(x+w*i/(market::slots(t.symbol)-1),base-rise*h/2);
    }
    ID2D1PathGeometry* path=NULL;
    ID2D1GeometrySink* sink=NULL;
    if (n>1 && SUCCEEDED(factory->CreatePathGeometry(&path)) && SUCCEEDED(path->Open(&sink))) {
        sink->BeginFigure(points[0],D2D1_FIGURE_BEGIN_HOLLOW);
        sink->AddLines(points+1,n-1);
        sink->EndFigure(D2D1_FIGURE_END_OPEN);
        if (SUCCEEDED(sink->Close())) canvas->DrawGeometry(path,color(c),1.0f,roundStroke);
    }
    release(sink);
    release(path);
    canvas->FillEllipse(D2D1::Ellipse(points[n-1],1.5f,1.5f),color(c));
}
void marketCard(int index) {
    const Bounds b=bounds(CardBase+index);
    bool over=hover==CardBase+index;
    float x=b.x,y=b.y;
    box(x,y,b.w,b.h,12,ui.panel);
    box(x,y,b.w,b.h,12,over ? ui.accent : ui.line,true);
    market::Quote q=client.quote(index);
    market::Formatted f(q);
    UINT c=quoteColor(f);
    icons::draw(index==market::Gold ? icons::Bolt : icons::Trend,x+17,y+19,ui.muted,11);
    label(q.name,Body,x+29,y+19,92,ui.ink);
    if (*q.time) label(q.time,Tiny,x+132,y+19,65,ui.muted,right);
    label(f.price,Number,x+11,y+44,105,c);
    bool ready=market::valid(q.price);
    label(ready ? f.change : L"等待行情",Tiny,x+11,y+66,112,ready ? c : ui.muted);
    if (ready) sparkline(x+122,y+25,client.minute(index),q,c);
}

#include "news_view.inl"
#include "stock_badges.inl"
void topicRow(int i) {
    const int id=TopicBase+i;
    const Bounds b=bounds(id);
    const news::Topic& t=hotBoard.items[i+(page==Hot ? hotOffset : 0)];
    const float cy=b.y+b.h/2, x=b.x+7, end=b.x+b.w-7;
    const UINT ranks[]={ui.red,ui.orange,ui.gold};
    const UINT tone=t.rank<=3 ? ranks[t.rank-1] : ui.muted;
    if (hover==id) {
        box(b.x,b.y+1,b.w,b.h-2,7,ui.warm);
        box(b.x,cy-8,3,16,1.5f,ui.orange);
    }
    wchar_t rank[8];
    swprintf_s(rank,L"%02d",t.rank);
    label(rank,t.rank<=3 ? Brand : Label,x,cy,24,tone);
    headlines::textBlock(t.title,Body,x+29,cy-9,b.w-132,20,hover==id ? ui.orange : ui.ink);
    label(t.heat,Small,end-88,cy,60,tone,right);
    if (*t.tag) {
        bool fresh=*t.tag==L'新';
        box(end-20,cy-9,20,18,5,fresh ? ui.warmTag : ui.redTag);
        label(t.tag,Small,end-20,cy,20,fresh ? ui.orange : ui.red,center);
    }
}
void selectDetail(int id);
const float dialogShift=(width-392)*0.5f;
struct CenterDialog {
    D2D1::Matrix3x2F base;
    explicit CenterDialog(float shift=dialogShift) {
        canvas->GetTransform(&base);
        canvas->SetTransform(D2D1::Matrix3x2F::Translation(shift,0)*base);
    }
    ~CenterDialog() { canvas->SetTransform(base); }
};
#include "removal.inl"
void feed(float y,bool hot) {
    box(15,y,424,feedHeight(),12,ui.panel);
    box(15,y,424,feedHeight(),12,ui.line,true);
    label(hot ? L"微博热搜" : L"财联社快讯",Heading,28,y+22,130,ui.ink);
    bool more=hover==(hot ? MoreHot : MoreFlash);
    if (more) box(368,y+7,63,28,7,ui.highlight);
    UINT moreInk=more ? ui.accent : ui.controlInk;
    label(L"更多",Small,361,y+22,50,moreInk,right);
    icons::draw(icons::Next,421,y+22,moreInk,13);
    stroke(27,y+43,427,y+43,ui.line,1);
    for (int i=0;i<FeedCount;++i) {
        if (hot) {
            if (i>=hotBoard.count) {
                if (!i) label(hotEmpty(),Label,24,y+20+feedHeight()/2,406,ui.muted,center);
                break;
            }
            topicRow(i);
            continue;
        }
        if (i>=flashBoard.count) {
            if (!i) label(headlines::emptyText(),Label,24,y+20+feedHeight()/2,406,ui.muted,center);
            break;
        }
        const Bounds b=bounds(StoryBase+i);
        const float cy=b.y+b.h/2;
        const bool over=hover==StoryBase+i;
        if (over) {
            box(b.x,b.y+1,b.w,b.h-2,7,ui.highlight);
            box(b.x,cy-8,3,16,1.5f,ui.accent);
        }
        wchar_t clock[40];
        headlines::stamp(clock,flashBoard.items[i].published,false);
        label(clock,Small,27,cy,40,i && !over ? ui.muted : ui.accent);
        headlines::textBlock(flashBoard.items[i].title,Body,74,cy-9,353,20,over ? ui.accent : ui.ink);
    }
}
void venueTab(const Bounds& b,int i,bool selected,bool over) {
    if (over) box(b.x,b.y,b.w,b.h,7,ui.highlight);
    if (selected) box(b.x+b.w/2-12,b.y+b.h-2,24,2,1,ui.accent);
    label(venues[i],Label,b.x,b.y+b.h/2,b.w,selected || over ? ui.accent : ui.muted,center);
}
void watchList() {
    int count=filteredWatch();
    for (int i=0;i<VenueCount;++i)
        venueTab(bounds(VenueBase+i),i,i==watchVenue,hover==VenueBase+i);
    wchar_t title[32];
    swprintf_s(title,L"证券  %d",count);
    label(title,Small,18,107,135,ui.muted);
    label(L"最新价 / 涨跌幅",Small,203,107,98,ui.muted,right);
    label(L"成交额",Small,338,107,94,ui.muted,right);
    stroke(18,121,436,121,ui.line,0.8f);
    if (!count) label(L"暂无自选",Body,12,300,430,ui.muted,center);
    const int rows=visibleRows();
    for (int i=0;i<rows;++i) {
        int row=watchOffset+i;
        market::Quote q=client.quote(filteredWatch(row));
        market::Formatted f(q);
        const Bounds b=bounds(StockBase+i);
        const float cy=b.y+b.h/2;
        const UINT tone=quoteColor(f);
        const bool over=hover==StockBase+i || hover==DelayBase+i ||
            (removal::stage==removal::Menu && !wcscmp(q.symbol,removal::symbol));
        if (over) box(b.x,b.y+1,b.w,b.h-2,10,ui.highlight);
        if (i+1<rows)
            canvas->DrawLine(D2D1::Point2F(60,b.y+b.h),D2D1::Point2F(432,b.y+b.h),color(ui.line,0.48f),0.8f);
        badges::draw(q,18,cy-16,32);
        const bool us=market::usStock(q.symbol);
        PCWSTR name=*q.name ? q.name : us ? q.symbol+2 : q.symbol;
        headlines::textBlock(name,Heading,60,cy-19,144.0f,21,over ? ui.accent : ui.ink);
        if (wcslen(q.symbol)>=3) {
            wchar_t venue[3]={q.symbol[0],q.symbol[1],0};
            if (over) box(60,cy+3,21,14,4,ui.active);
            label(venue,Tiny,60,cy+10,21,over ? ui.accent : ui.muted,center);
            label(q.symbol+2,Small,86,cy+10,92,ui.muted);
        }
        if (us) {
            const Bounds icon=bounds(DelayBase+i);
            float x=icon.x+10,y=icon.y+10;
            UINT ink=hover==DelayBase+i ? ui.accent : ui.muted;
            canvas->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x,y),5.6f,5.6f),color(ink),1.2f);
            stroke(x,y-3.5f,x,y,ink,1.2f);
            stroke(x,y,x+2.7f,y+1.6f,ink,1.2f);
        }
        if (market::valid(q.price)) {
            bool change=market::valid(q.previous);
            label(f.price,Number,207,change ? cy-9 : cy,94,tone,right);
            if (change) label(f.percent,Label,207,cy+10,94,tone,right);
        } else label(L"—",Label,207,cy,94,ui.muted,right);
        if (market::valid(q.turnover)) label(f.turnover,Body,312,cy,120,ui.controlInk,right);
        else if (market::valid(q.price)) label(L"—",Label,312,cy,120,ui.muted,right);
    }
    market::Quote newest=client.latest();
    const market::Quote* latest=&newest;
    wchar_t timestamp[32]=L"";
    if (latest->day && latest->time[0]) swprintf_s(timestamp,L"%02d/%02d  %s",latest->day/100%100,latest->day%100,latest->time);
    stroke(12,footerY(),442,footerY(),ui.line,1);
    if (tracking || editing) {
        icons::button(icons::Add,AddWatch,bounds(AddWatch),editing && editing->adding,ui.ink);
        Bounds fronts=bounds(Fronts);
        icons::button(icons::Globe,Fronts,fronts,editing && !editing->adding);
    }
    if (watchVenue==4) {
        label(L"延迟行情 · 成交额为美元",Label,110,footerY()+23,327,ui.muted,right);
        return;
    }
    bool abnormal=client.state()!=market::Subscribed && client.state()!=market::Starting && client.state()!=market::Connecting;
    if (abnormal)
        label(market::stateText(client.state()),Small,151,footerY()+23,90,ui.orange);
    if (*timestamp) label(timestamp,Small,303,footerY()+23,129,ui.muted,right);
    else if (!abnormal) label(L"等待行情",Small,303,footerY()+23,129,ui.muted,right);
}
void discover() {
    Bounds b=bounds(OpenRedNote);
    bool over=hover==OpenRedNote;
    if (over) box(b.x,b.y,b.w,b.h,16,ui.highlight);
    float x=b.x+b.w/2,y=b.y+51;
    box(x-35,y-35,70,70,17,0xFF2442);
    ID2D1Bitmap* mark=badges::bitmap(L"REDNOTE").image;
    if (mark) canvas->DrawBitmap(mark,D2D1::RectF(x-29,y-29,x+29,y+29));
    else label(L"小红书",Heading,x-35,y,70,0xFFFFFF,center);
    label(L"点击进入小红书",Body,b.x,b.y+112,b.w,over ? ui.accent : ui.ink,center);
}
void board() {
    if (page==Discover) { discover(); return; }
    if (page==Watch) { watchList(); return; }
    if (page==Flash) { headlines::draw(); return; }
    if (!hotBoard.count) label(hotEmpty(),Label,12,300,430,ui.muted,center);
    for (int i=0;i<hotVisible();++i) topicRow(i);
    const market::HotStatus& state=client.hotStatus();
    headlines::footer(state.busy,state.failed,state.minutes,hotBoard.fetched,
        !hotBoard.count ? L"正在加载…" : hotBoard.snapshot ? L"微博 · 快照" : L"微博 · 官方");
}
namespace indicator {
float position=0,origin=0;
DWORD started=0;
void start(HWND hwnd) {
    origin=position;
    started=GetTickCount();
    if (origin==page || !SetTimer(hwnd,DockSlide,16,NULL)) {
        KillTimer(hwnd,DockSlide);
        position=float(page);
    }
}
void advance(HWND hwnd) {
    float t=std::min(1.0f,(GetTickCount()-started)/220.0f);
    position=origin+(page-origin)*t*t*(3-2*t);
    if (t>=1) {
        position=float(page);
        KillTimer(hwnd,DockSlide);
    }
    InvalidateRect(hwnd,NULL,FALSE);
}
}
void dock() {
    const LPCWSTR tabs[] = {L"概览",L"自选",L"热搜",L"快讯",L"发现"};
    const icons::Kind symbols[]={icons::Grid,icons::Trend,icons::Flame,icons::Bolt,icons::Compass};
    float top=dockY();
    box(0,top,float(width),56,0,ui.panel);
    stroke(0,top+0.5f,454,top+0.5f,ui.line,1);
    for (int i=0;i<PageCount;++i) {
        const Bounds b=bounds(TabBase+i);
        bool over=hover==TabBase+i;
        UINT ink=i==page ? ui.accent : over ? ui.ink : ui.muted;
        if (over) box(b.x+5,top+5,b.w-10,45,10,ui.highlight);
        icons::draw(symbols[i],b.x+b.w/2,top+19,ink,19);
        label(tabs[i],Small,b.x,top+38,b.w,ink,center);
    }
    Bounds first=bounds(TabBase);
    box(first.x+indicator::position*first.w,top+52,first.w,3,1.5f,ui.accent);
}
void toolbar() {
    icons::button(minimal ? icons::Expand : icons::Collapse,ModeButton,bounds(ModeButton),minimal);
    icons::button(lightMode ? icons::Moon : icons::Sun,ThemeButton,bounds(ThemeButton));
    icons::button(icons::Close,CloseButton,bounds(CloseButton));
}
#include "quote_detail.inl"
#include "panel_state.inl"
#include "settings_view.inl"
#include "panel_controls.inl"

void drawHeader() {
    float ease=progress*progress*(3-2*progress);
    float x=188-176*ease;
    box(x,11,26,26,8,ui.accent);
    // A continuous N with round joins stays crisp at small sizes.
    const D2D1_POINT_2F mark[]={
        D2D1::Point2F(x+8,30),D2D1::Point2F(x+8,18),
        D2D1::Point2F(x+18,30),D2D1::Point2F(x+18,18)
    };
    for (int i=1;i<4;++i) canvas->DrawLine(mark[i-1],mark[i],color(ui.logo),2.4f,roundStroke);
    label(L"NewsX",Brand,x+33,24,62,ui.ink);
    if (tracking || editing) {
        const LPCWSTR names[]={L"",L"自选行情",L"微博热搜",L"财联社快讯",L"发现"};
        if (progress==1 && (minimal || page!=Home)) {
            box(105,17,1,14,0.5f,ui.border);
            label(minimal ? L"极简模式" : names[page],Small,116,24,120,ui.muted);
        }
        toolbar();
    }
}
void draw(HWND hwnd) {
    badges::begin();
    if (compact) {
        const float cy=compactHeight*0.5f;
        const LPCWSTR titles[]={L"上证",L"深成",L"创业"};
        for (int i=0;i<market::Indices;++i) {
            market::Quote q=client.quote(i);
            market::Formatted f(q);
            float left=10+i*145.0f;
            UINT ink=market::received(client.state(),q) ? quoteColor(f) : ui.muted;
            label(titles[i],Label,left+20,cy,30,ui.controlInk,center);
            label(f.price,Brand,left+51,cy-7,72,ink,center);
            label(f.percent,Small,left+51,cy+9,72,ink,center);
            if (i) box(left-0.5f,cy-10,1,20,0.5f,ui.border);
        }
    } else {
        drawHeader();
        stroke(1,48.5f,453,48.5f,ui.line,1);
        if (siteview::active()) {
            if (page!=Discover) {
                icons::button(icons::Back,BackButton,bounds(BackButton),false,ui.ink);
                headlines::textBlock(siteview::title(),Heading,49,57,315,23,ui.ink);
                const Bounds back=bounds(WebBack);
                if (siteview::canBack()) icons::button(icons::WebBack,WebBack,back,false,ui.ink);
                else icons::draw(icons::WebBack,back.x+back.w/2,back.y+back.h/2,ui.line);
                icons::button(icons::Refresh,ArticleRefresh,bounds(ArticleRefresh),false,ui.ink);
            }
            if (siteview::message()) label(siteview::message(),Label,10,(webTop()+dockY())/2,434,ui.muted,center);
        } else if (reading) reader::draw();
        else if (detail>=0) drawDetail(hwnd);
        else if (page==Home) {
            for (int i=0;i<CardCount;++i) marketCard(i);
            feed(feedTop(true),true);
            feed(feedTop(false),false);
        } else board();
        dock();
        if (editing) drawEditor();
        if (removal::active()) removal::draw();
        scrollBar::paint();
        paintHint();
    }
    badges::finish();
    if (!frame::layered && !frame::rim) box(0.5f,0.5f,width-1,float(compact ? compactHeight : height)-1,frame::radius(),ui.border,true);
}

#include "aurora.inl"

void openSite(HWND hwnd,siteview::Site site,PCWSTR topic=L"");
// Keep the native panel in its existing Z order and at full size. Folding
// normally changes only the DIB contents, not the desktop window geometry.
void alignCapsule(HWND hwnd) {
    RECT bounds;
    if (!GetWindowRect(hwnd,&bounds)) return;
    MONITORINFO monitor={};
    monitor.cbSize=sizeof(monitor);
    if (!GetMonitorInfo(MonitorFromPoint(panelState::anchor,MONITOR_DEFAULTTONEAREST),&monitor)) return;
    int w=bounds.right-bounds.left,h=bounds.bottom-bounds.top;
    POINT capsule=panelState::fit(panelState::anchor,monitor.rcWork,w,frame::capsulePixels());
    POINT full=panelState::fit(capsule,monitor.rcWork,w,h);
    frame::stripTop=int(capsule.y-full.y);
    frame::destination=full;
    frame::reposition=full.x!=bounds.left || full.y!=bounds.top;
}
void resizePanel(HWND hwnd,bool fold) {
    if (compact==fold || movingPanel) return;
    RECT r;
    if (!GetWindowRect(hwnd,&r)) return;
    int w=r.right-r.left,h=int(height*scale+0.5f);
    if (!fold && r.bottom-r.top!=h) {
        // A non-layered rendering fallback may have used a short HWND.
        MONITORINFO monitor={};
        monitor.cbSize=sizeof(monitor);
        if (!GetMonitorInfo(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&monitor)) return;
        POINT pos=panelState::fit(panelState::anchor,monitor.rcWork,w,h);
        if (!SetWindowPos(hwnd,NULL,pos.x,pos.y,w,h,SWP_NOACTIVATE|SWP_NOREDRAW|
            SWP_NOZORDER|SWP_NOOWNERZORDER|SWP_NOSENDCHANGING)) return;
    }
    compact=fold;
    KillTimer(hwnd,Slide);
    progress=tracking ? 1.0f : 0.0f;
    if (fold) alignCapsule(hwnd);
    else frame::stripTop=0;
    if (fold && siteview::active()) {
        KillTimer(hwnd,WebHover);
        siteview::suspend();
    }
    discard();
    const bool layered=compact || !siteview::active();
    if (frame::layered!=layered) frame::setLayered(hwnd,layered);
    else if (!layered) frame::update(hwnd,w,h);
    if (!fold && siteview::active()) {
        siteview::resume();
        SetTimer(hwnd,WebHover,100,NULL);
    }
    headlines::choosing=false;
    client.requestNews(headlines::first());
    RedrawWindow(hwnd,NULL,NULL,RDW_INVALIDATE|RDW_UPDATENOW|RDW_NOERASE);
}
bool overWebPanel(HWND hwnd) {
    if (!siteview::active() || compact || inTray) return false;
    POINT pt;
    if (!GetCursorPos(&pt)) return false;
    HWND target=WindowFromPoint(pt);
    return target==hwnd || (frame::rim && target==frame::rim) || IsChild(hwnd,target);
}
void panelHover(HWND hwnd,bool inside) {
    if (movingPanel || scrollBar::dragView || tracking==inside) return;
    if (inside) {
        TRACKMOUSEEVENT event={sizeof(event),TME_LEAVE,hwnd,0};
        if (!TrackMouseEvent(&event)) return;
    }
    tracking=inside;
    if (!inside) { hover=None; draggedPanel=false; }
    frameTime=GetTickCount();
    if (!compact) SetTimer(hwnd,Slide,16,NULL);
    else progress=inside ? 1.0f : 0.0f;
    KillTimer(hwnd,Fold);
    KillTimer(hwnd,Unfold);
    if (minimal && inside && compact && !draggedPanel) SetTimer(hwnd,Unfold,260,NULL);
    if (!editing && !removal::active() && minimal && !inside && !compact) SetTimer(hwnd,Fold,230,NULL);
    if (!compact) InvalidateRect(hwnd,NULL,FALSE);
}
void tick(HWND hwnd,UINT_PTR timer) {
    if (timer==DockSlide) indicator::advance(hwnd);
    else if (timer==HintTimer) {
        KillTimer(hwnd,HintTimer);
        POINT pt;
        if (hover>=0 && pressed==None && GetCursorPos(&pt) && ScreenToClient(hwnd,&pt) &&
            hit(MAKELPARAM(pt.x,pt.y))==hover) {
            hintTarget=hover;
            hintX=pt.x/scale;
            hintY=pt.y/scale;
            InvalidateRect(hwnd,NULL,FALSE);
        }
    } else if (timer==WebHover) {
        // WebView2 owns its mouse messages, including direct entry from outside.
        if (siteview::active() && !compact) panelHover(hwnd,overWebPanel(hwnd));
    } else if (timer==Slide) {
        DWORD now=GetTickCount();
        float step=(now-frameTime)/240.0f;
        frameTime=now;
        progress=tracking ? std::min(1.0f,progress+step) : std::max(0.0f,progress-step);
        if (progress==(tracking ? 1.0f : 0.0f)) KillTimer(hwnd,Slide);
        InvalidateRect(hwnd,NULL,FALSE);
    } else if (timer==Fold || timer==Unfold) {
        if (movingPanel || (compact && draggedPanel)) {
            KillTimer(hwnd,timer);
            return;
        }
        if (timer==Unfold && compact) {
            RECT strip={};
            POINT mouse={};
            bool inside=GetWindowRect(hwnd,&strip) && GetCursorPos(&mouse);
            frame::visibleRect(strip);
            if (!inside || !PtInRect(&strip,mouse)) {
                KillTimer(hwnd,Unfold);
                panelHover(hwnd,false);
                return;
            }
        }
        if (timer==Fold && overWebPanel(hwnd)) {
            KillTimer(hwnd,Fold);
            panelHover(hwnd,true);
            return;
        }
        KillTimer(hwnd,timer);
        if (!editing && !removal::active() && minimal && tracking==(timer==Unfold)) resizePanel(hwnd,!tracking);
    }
}
bool clickable(int id) {
    if (removal::active()) return id>=removal::MenuDelete && id<=removal::Dismiss;
    if (editing) return id==AddWatch || id==Fronts || id>=CancelEdit;
    if (id>=VenueBase && id<VenueBase+VenueCount) return true;
    if (id>=DelayBase && id<DelayBase+visibleRows()) return true;
    if (id==MoreHot || (id>=TopicBase && id<StoryBase)) return true;
    if (id==OpenRedNote || id==WebBack || id==ArticleRefresh || id==MoreFlash || id==FlashRefresh || id==FlashSettings ||
        (id>=IntervalBase && id<IntervalBase+6) || (id>=StoryBase && id<StoryBase+flashBoard.count)) return true;
    return id==DeleteWatch || id==AddWatch || id==Fronts || (id>=PeriodBase && id<PeriodBase+4) || isTab(id) || id==BackButton || (id>=ModeButton && id<=CloseButton)
        || (id>=CardBase && id<CardBase+CardCount) || (id>=StockBase && id<StockBase+visibleRows());
}
void setPanelCursor(POINT pt,int target) {
    LPCWSTR shape=IDC_ARROW;
    if (detailView::dragging) shape=IDC_SIZEWE;
    else if (target==ScrollThumb || scrollBar::dragView || clickable(target)) shape=IDC_HAND;
    else if (!removal::active() && target==None && detailView::inPlot(pt.x/scale,pt.y/scale)) shape=IDC_CROSS;
    HCURSOR cursor=LoadCursorW(NULL,shape);
    if (cursor && GetCursor()!=cursor) SetCursor(cursor);
}
void selectDetail(int id) {
    detailView::breadthLayout.reset();
    detail=id;
    detailView::resetChart();
    hover=None;
    pointerX=pointerY=-1;
    client.select(id);
}
#include "tray.inl"

void openSite(HWND hwnd,siteview::Site site,PCWSTR topic) {
    RECT area={LONG(6*scale),LONG(webTop()*scale),LONG((width-6)*scale),LONG((dockY()-3)*scale)};
    hover=None;
    useNativeChildren(hwnd,true);
    siteview::open(hwnd,client.directory(),area,site,topic,lightMode);
    SetTimer(hwnd,WebHover,100,NULL);
}
void leaveSite(HWND hwnd) {
    KillTimer(hwnd,WebHover);
    if (tracking) {
        TRACKMOUSEEVENT event={sizeof(event),TME_LEAVE,hwnd,0};
        TrackMouseEvent(&event);
    }
    siteview::close();
    useNativeChildren(hwnd,false);
    hover=None;
    InvalidateRect(hwnd,NULL,FALSE);
}
void siteBack(HWND hwnd) {
    if (page==Discover && siteview::canBack()) siteview::back();
    else leaveSite(hwnd);
}
void activate(HWND hwnd,int id) {
    if (removal::active()) { removal::action(hwnd,id); return; }
    if (id==CloseButton) {
        tray::hide(hwnd);
        return;
    }
    if (editing) {
        if (id!=AddWatch && id!=Fronts) { editorAction(hwnd,id); return; }
        bool same=editing->adding==(id==AddWatch);
        editorAction(hwnd,CancelEdit);
        if (same) return;
    }
    if (id>=DelayBase) id=StockBase+(id-DelayBase);
    if (id==OpenRedNote) { openSite(hwnd,siteview::Xiaohongshu); return; }
    if (id==MoreHot) { hotOffset=0; id=TabBase+Hot; }
    if (id>=TopicBase && id<StoryBase) {
        int index=id-TopicBase+(page==Hot ? hotOffset : 0);
        if (index<hotBoard.count) openSite(hwnd,siteview::Weibo,hotBoard.items[index].title);
        return;
    }
    if (id>=VenueBase && id<VenueBase+VenueCount) {
        watchVenue=id-VenueBase;
        watchOffset=0;
        panelState::save(hwnd);
        InvalidateRect(hwnd,NULL,FALSE);
        return;
    }
    if (id==MoreFlash) { flashScroll=0; id=TabBase+Flash; }
    if (siteview::active() && id==BackButton) siteBack(hwnd);
    else if (siteview::active() && id==WebBack) siteview::back();
    else if (siteview::active() && id==ArticleRefresh) siteview::refresh();
    else if (reading && id==BackButton) reader::leave();
    else if (reading && id==ArticleRefresh) reader::start(-1);
    else if (id==FlashSettings) headlines::choosing=!headlines::choosing;
    else if (id>=IntervalBase && id<IntervalBase+6) {
        headlines::choosing=false;
        headlines::setInterval(hwnd,id-IntervalBase);
    } else if (id==FlashRefresh) {
        headlines::choosing=false;
        if (page==Hot) { if (!client.hotStatus().busy) client.requestHot(); }
        else if (!client.newsStatus().busy) client.requestNews(headlines::first(),true);
    } else if (id>=StoryBase && id<StoryBase+flashBoard.count) reader::start(id-StoryBase);
    else if (id==AddWatch || id==Fronts) {
        KillTimer(hwnd,Fold);
        hover=None;
        editing.reset(new market::Editor());
        editing->adding=id==AddWatch;
        editing->filter=watchVenue;
        if (!editing->open(hwnd,id==AddWatch,scale,editorShift()+55,editorTop(),ui.background,client)) {
            editing.reset();
            MessageBox(hwnd,L"无法打开设置，请检查配置文件。",app,MB_ICONWARNING);
        }
    } else if (id>=PeriodBase && id<PeriodBase+4) {
        detailView::changePeriod(market::Period(id-PeriodBase));
    } else if (id==ThemeButton) {
        lightMode=!lightMode;
        ui=lightMode ? light : dark;
        RECT bounds;
        if (!frame::layered && GetClientRect(hwnd,&bounds)) frame::update(hwnd,bounds.right,bounds.bottom);
        panelState::save(hwnd);
        if (siteview::active()) siteview::theme(lightMode);
    } else if (id==ModeButton) {
        panelState::rememberPosition(hwnd);
        minimal=!minimal;
        KillTimer(hwnd,Fold);
        KillTimer(hwnd,Unfold);
        if (!minimal) resizePanel(hwnd,false);
        panelState::save(hwnd);
    } else if (isTab(id)) {
        if (detail>=0) selectDetail(-1);
        if (siteview::active()) leaveSite(hwnd);
        Page target=static_cast<Page>(id-TabBase);
        if (page!=target) {
            page=target;
            indicator::start(hwnd);
        }
        panelState::save(hwnd);
        if (reading) reader::leave();
        headlines::choosing=false;
        if (page!=Flash) headlines::clearImages();
        headlines::scroll(flashScroll);
        hover=None;
    } else if (id==DeleteWatch) removal::show(hwnd,detail,removal::Confirm);
    else if (id==BackButton) selectDetail(-1);
    else if (id>=StockBase && id<StockBase+visibleRows())
        selectDetail(filteredWatch(watchOffset+id-StockBase));
    else if (id>=CardBase && id<CardBase+CardCount) selectDetail(id-CardBase);
    InvalidateRect(hwnd,NULL,FALSE);
}
#include "refresh_view.inl"
LRESULT CALLBACK procedure(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    if (tray::taskbarCreated && msg==tray::taskbarCreated && !closing) {
        tray::registered=false;
        if (!tray::install() && inTray) tray::show(hwnd);
        return 0;
    }
    switch (msg) {
    case WM_SHOWWINDOW:
        frame::show(wp!=0);
        if (editing && editing->host) ShowWindow(editing->host,wp ? SW_SHOWNOACTIVATE : SW_HIDE);
        break;
    case WM_MOVE:
        frame::move(hwnd);
        if (editing) editing->position(hwnd);
        siteview::moved();
        break;
    case siteview::DetachedMessage:
        if (siteview::detached(lp) && !closing && !inTray && !editing && GetActiveWindow()==hwnd)
            SetFocus(hwnd);
        return 0;
    case siteview::LinkMessage:
        if (siteview::current(lp)) siteview::follow();
        return 0;
    case siteview::KeyMessage:
        if (siteview::current(lp)) {
            if (wp==VK_ESCAPE) siteBack(hwnd);
            else if (wp==VK_F5) siteview::refresh();
        }
        return 0;
    case tray::callback:
        if (!closing) tray::notify(hwnd,wp,lp);
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wp)==WA_INACTIVE && removal::stage==removal::Menu) removal::close(hwnd);
        break;
    case WM_TIMECHANGE:
        InvalidateRect(hwnd,NULL,FALSE);
        return 0;
    case WM_POWERBROADCAST:
        if (wp==PBT_APMRESUMEAUTOMATIC || wp==PBT_APMRESUMESUSPEND)
            InvalidateRect(hwnd,NULL,FALSE);
        return TRUE;
    case WM_SYSCOMMAND:
        if ((wp&0xfff0)==SC_MINIMIZE) {
            tray::hide(hwnd);
            return 0;
        }
        if ((wp&0xfff0)==tray::exitCommand) {
            PostMessageW(hwnd,WM_CLOSE,0,0);
            return 0;
        }
        break;
    case WM_ENDSESSION:
        if (wp) SendMessageW(hwnd,WM_CLOSE,0,0);
        return 0;
    case WM_SETCURSOR: {
        // Select the client cursor before DefWindowProc can restore the class arrow.
        // Child controls (notably the search edit) manage their own cursors.
        if (HWND(wp)!=hwnd || LOWORD(lp)!=HTCLIENT) break;
        POINT pt;
        if (!GetCursorPos(&pt) || !ScreenToClient(hwnd,&pt)) break;
        setPanelCursor(pt,hit(MAKELPARAM(pt.x,pt.y)));
        return TRUE;
    }
    case WM_CTLCOLOREDIT:
        if (editing && HWND(lp)==editing->input) {
            HDC dc=HDC(wp);
            SetTextColor(dc,RGB(ui.ink>>16,(ui.ink>>8)&255,ui.ink&255));
            SetBkColor(dc,RGB(ui.background>>16,(ui.background>>8)&255,ui.background&255));
            return LRESULT(editing->background);
        }
        break;
    case WM_COMMAND:
        if (editing && HWND(lp)==editing->input && HIWORD(wp)==EN_CHANGE) {
            editing->search();
            InvalidateRect(hwnd,NULL,FALSE);
            return 0;
        }
        break;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd,&ps);
        chartHover::cancel(hwnd);
        if (detail>=0) chartHover::painted=GetTickCount();
        HRESULT hr=E_FAIL;
        if (prepare(hwnd)) {
            canvas->BeginDraw();
            canvas->Clear(D2D1::ColorF(compact ? ui.panel : ui.background));
            if (!compact) sky::header();
            draw(hwnd);
            hr=canvas->EndDraw();
            if (SUCCEEDED(hr) && frame::layered && !frame::present(hwnd)) {
                useNativeChildren(hwnd,true);
                hr=D2DERR_RECREATE_TARGET;
            }
            if (FAILED(hr)) discard();
        }
        EndPaint(hwnd,&ps);
        if (hr==D2DERR_RECREATE_TARGET) InvalidateRect(hwnd,NULL,FALSE);
        else if (FAILED(hr)) {
            MessageBox(hwnd,L"Direct2D 绘制失败",app,MB_ICONERROR);
            DestroyWindow(hwnd);
        }
        return 0;
    }
    case WM_TIMER:
        if (wp==BreadthFrame) {
            KillTimer(hwnd,BreadthFrame);
            if (!inTray && !compact && detail>=0 && detailView::breadthLayout.owner==detail)
                InvalidateRect(hwnd,NULL,FALSE);
        } else if (wp==HoverFrame) {
            if (chartHover::waiting && tracking && !inTray && !compact && detail>=0)
                InvalidateRect(hwnd,NULL,FALSE);
            chartHover::cancel(hwnd);
        } else if (!inTray) tick(hwnd,wp);
        return 0;
    case WM_MOUSEWHEEL: {
        if (scrollBar::dragView) return 0;
        updateHover(hwnd,None);
        if (siteview::active()) return 0;
        if (removal::active()) return 0;
        if (editing) {
            int last=std::max(0,int(editing->matches.size())-7);
            editing->offset=std::max(0,std::min(last,editing->offset-GET_WHEEL_DELTA_WPARAM(wp)/WHEEL_DELTA*3));
            InvalidateRect(hwnd,NULL,FALSE);
            return 0;
        }
        POINT pt={GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        ScreenToClient(hwnd,&pt);
        if (reading && !compact) {
            reader::scroll(reader::offset-GET_WHEEL_DELTA_WPARAM(wp)*78.0f/WHEEL_DELTA);
            InvalidateRect(hwnd,NULL,FALSE);
        } else if (detailView::inPlot(pt.x/scale,pt.y/scale)) {
            detailView::zoom(GET_WHEEL_DELTA_WPARAM(wp)>0,pt.x/scale);
            InvalidateRect(hwnd,NULL,FALSE);
        } else if (!compact && detail<0 && (page==Flash || page==Hot)) {
            headlines::choosing=false;
            if (page==Hot) scrollHot(hotOffset-GET_WHEEL_DELTA_WPARAM(wp)*3/WHEEL_DELTA);
            else headlines::scroll(flashScroll-GET_WHEEL_DELTA_WPARAM(wp)*FlashStep/WHEEL_DELTA);
            updateHover(hwnd,hit(MAKELPARAM(pt.x,pt.y)));
            InvalidateRect(hwnd,NULL,FALSE);
        } else if (!compact && detail<0 && page==Watch) {
            int last=std::max(0,filteredWatch()-MaxRows);
            watchOffset=std::max(0,std::min(last,watchOffset-GET_WHEEL_DELTA_WPARAM(wp)/WHEEL_DELTA*3));
            InvalidateRect(hwnd,NULL,FALSE);
        }
        return 0;
    }
    case WM_MOUSEMOVE: {
        if (scrollBar::dragView) { scrollBar::drag(hwnd,GET_Y_LPARAM(lp)/scale); return 0; }
        if (movingPanel) {
            POINT pt;
            if (GetCursorPos(&pt)) {
                RECT rect;
                if (!GetWindowRect(hwnd,&rect)) return 0;
                int x=pt.x-dragOrigin.x,y=pt.y-dragOrigin.y;
                if (compact) {
                    MONITORINFO monitor={};
                    monitor.cbSize=sizeof(monitor);
                    if (GetMonitorInfo(MonitorFromPoint(pt,MONITOR_DEFAULTTONEAREST),&monitor)) {
                        const RECT& work=monitor.rcWork;
                        x=std::max(int(work.left),std::min(x,int(work.right-(rect.right-rect.left))));
                        y=std::max(int(work.top),std::min(y+frame::stripTop,int(work.bottom)-frame::capsulePixels()))-frame::stripTop;
                    }
                }
                if (x!=rect.left || y!=rect.top) {
                    draggedPanel=true;
                    SetWindowPos(hwnd,NULL,x,y,0,0,SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOSIZE|SWP_NOOWNERZORDER|SWP_NOSENDCHANGING);
                }
            }
            return 0;
        }
        RECT r;
        GetClientRect(hwnd,&r);
        frame::visibleRect(r);
        POINT pt={GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        bool inside=PtInRect(&r,pt)!=FALSE;
        bool entered=inside && !tracking;
        panelHover(hwnd,inside);
        if (!compact && !removal::active() && detail>=0) {
            chartHover::move(hwnd,pt.x/scale,pt.y/scale);
        }
        updateHover(hwnd,inside ? hit(lp) : None);
        // Hover-only buttons appear on entry. During capture WM_SETCURSOR is suppressed.
        if (entered || GetCapture()==hwnd) setPanelCursor(pt,hover);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (!inTray) {
            updateHover(hwnd,None);
            POINT pt;
            if (editing && GetCursorPos(&pt) && WindowFromPoint(pt)==editing->input) {
                // WM_MOUSELEAVE consumed the tracking request. Re-arm it on
                // return from the input without starting a header animation.
                tracking=false;
                return 0;
            }
            panelHover(hwnd,overWebPanel(hwnd));
        }
        return 0;
    case WM_RBUTTONUP: {
        if (removal::stage==removal::Confirm || pressed!=None || detailView::dragging) return 0;
        if (removal::stage==removal::Menu) removal::close(hwnd);
        int id=hit(lp);
        if (!editing && detail<0 && page==Watch && id>=StockBase && id<StockBase+visibleRows())
            removal::show(hwnd,filteredWatch(watchOffset+id-StockBase),removal::Menu,
                          GET_X_LPARAM(lp)/scale,GET_Y_LPARAM(lp)/scale);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        KillTimer(hwnd,HintTimer);
        hintTarget=None;
        int id=hit(lp);
        if (editing && id==None && !insideEditor(GET_X_LPARAM(lp)/scale,GET_Y_LPARAM(lp)/scale)) {
            editorAction(hwnd,CancelEdit);
            return 0;
        }
        if (id==ScrollThumb) {
            scrollBar::Thumb t=scrollBar::layout();
            SetCapture(hwnd);
            if (GetCapture()==hwnd) {
                scrollBar::dragView=t.view;
                scrollBar::grab=GET_Y_LPARAM(lp)/scale-t.y;
                InvalidateRect(hwnd,NULL,FALSE);
            }
            return 0;
        }
        if (removal::active()) {
            if (id!=None) {
                pressed=id;
                SetCapture(hwnd);
            } else if (removal::stage==removal::Menu) removal::close(hwnd);
            return 0;
        }
        if (detailView::inPlot(GET_X_LPARAM(lp)/scale,GET_Y_LPARAM(lp)/scale)) {
            detailView::dragging=true;
            detailView::dragX=GET_X_LPARAM(lp)/scale;
            detailView::dragOffset=detailView::windows[detailView::period].offset;
            SetCapture(hwnd);
            POINT pt={GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
            setPanelCursor(pt,id);
        } else if (clickable(id)) {
            pressed=id;
            SetCapture(hwnd);
            InvalidateRect(hwnd,NULL,FALSE);
        } else if (editing) SetFocus(editing->input);
        else if (compact || GET_Y_LPARAM(lp)<48*scale) {
            // Capture only position changes. Do not expand during a capsule drag.
            RECT rect;
            POINT pt;
            if (GetWindowRect(hwnd,&rect) && GetCursorPos(&pt)) {
                KillTimer(hwnd,Fold);
                KillTimer(hwnd,Unfold);
                dragOrigin.x=pt.x-rect.left;
                dragOrigin.y=pt.y-rect.top;
                draggedPanel=false;
                SetCapture(hwnd);
                movingPanel=GetCapture()==hwnd;
            }
        }
        return 0;
    }
    case WM_LBUTTONUP:
        if (scrollBar::dragView || movingPanel || detailView::dragging) ReleaseCapture();
        else if (pressed!=None) {
            int id=hit(lp);
            bool click=pressed==id;
            ReleaseCapture();
            updateHover(hwnd,id);
            if (click) activate(hwnd,id);
        }
        return 0;
    case WM_CAPTURECHANGED: {
        if (scrollBar::dragView) {
            scrollBar::dragView=scrollBar::NoView;
            POINT p;
            RECT area;
            bool inside=GetCursorPos(&p) && ScreenToClient(hwnd,&p) &&
                GetClientRect(hwnd,&area) && PtInRect(&area,p);
            panelHover(hwnd,inside);
            if (inside) {
                TRACKMOUSEEVENT event={sizeof(event),TME_LEAVE,hwnd,0};
                TrackMouseEvent(&event);
            }
            updateHover(hwnd,inside ? hit(MAKELPARAM(p.x,p.y)) : None);
        }
        if (movingPanel) {
            if (draggedPanel && !closing) {
                panelState::save(hwnd);
                if (compact && frame::layered) {
                    alignCapsule(hwnd);
                    discard();
                }
            }
            movingPanel=false;
            RECT bounds={};
            POINT cursor={};
            bool inside=!closing && !inTray && GetWindowRect(hwnd,&bounds) && GetCursorPos(&cursor);
            if (inside) {
                if (frame::reposition) OffsetRect(&bounds,frame::destination.x-bounds.left,frame::destination.y-bounds.top);
                frame::visibleRect(bounds);
                inside=PtInRect(&bounds,cursor)!=FALSE;
            }
            if (inside) {
                TRACKMOUSEEVENT track={sizeof(track),TME_LEAVE,hwnd,0};
                TrackMouseEvent(&track);
            } else draggedPanel=false;
            panelHover(hwnd,inside);
            if (compact && inside && !draggedPanel) SetTimer(hwnd,Unfold,260,NULL);
        }
        detailView::dragging=false;
        POINT pt;
        if (!lp && GetCursorPos(&pt) && WindowFromPoint(pt)==hwnd && ScreenToClient(hwnd,&pt))
            setPanelCursor(pt,hit(MAKELPARAM(pt.x,pt.y)));
        InvalidateRect(hwnd,NULL,FALSE);
        pressed=None;
        return 0;
    }
    case WM_KEYDOWN:
        if (removal::active()) {
            if (wp==VK_ESCAPE || wp==VK_BACK) removal::close(hwnd);
            return 0;
        }
        if (siteview::active() && !compact) {
            if (wp==VK_ESCAPE || wp==VK_BACK) siteBack(hwnd);
            else if (wp==VK_F5) siteview::refresh();
            return 0;
        }
        if (reading) {
            if (wp==VK_ESCAPE || wp==VK_BACK) reader::leave();
            else if (wp==VK_F5) reader::start(-1);
            else if (wp==VK_HOME) reader::scroll(0);
            else if (wp==VK_END) reader::scroll(reader::extent());
            else if (wp==VK_UP || wp==VK_DOWN || wp==VK_NEXT || wp==VK_PRIOR) {
                float step=wp==VK_NEXT || wp==VK_PRIOR ? dockY()-130 : 52;
                reader::scroll(reader::offset+(wp==VK_UP || wp==VK_PRIOR ? -step : step));
            }
            InvalidateRect(hwnd,NULL,FALSE);
            return 0;
        }
        if (!compact && !editing && detail<0 && (page==Flash || page==Hot)) {
            if (wp==VK_F5) { activate(hwnd,FlashRefresh); return 0; }
            if (wp==VK_ESCAPE && headlines::choosing) { activate(hwnd,FlashSettings); return 0; }
            if (wp==VK_HOME || wp==VK_END || wp==VK_NEXT || wp==VK_PRIOR || wp==VK_UP || wp==VK_DOWN) {
                headlines::choosing=false;
                bool jump=wp==VK_NEXT || wp==VK_PRIOR;
                int direction=wp==VK_UP || wp==VK_PRIOR ? -1 : 1;
                if (page==Hot) scrollHot(wp==VK_HOME ? 0 : wp==VK_END ? hotLimit() :
                    hotOffset+direction*(jump ? hotRows() : 1));
                else headlines::scroll(wp==VK_HOME ? 0 : wp==VK_END ? headlines::limit() :
                    flashScroll+direction*(jump ? int(footerY()-60) : FlashStep));
                hover=None;
                InvalidateRect(hwnd,NULL,FALSE);
                return 0;
            }
        }
        if (detailView::key(wp)) InvalidateRect(hwnd,NULL,FALSE);
        else if (detail>=0 && (wp==VK_ESCAPE || wp==VK_BACK)) activate(hwnd,BackButton);
        else if (wp==VK_ESCAPE) tray::hide(hwnd);
        return 0;
    case WM_CLOSE: {
        if (closing) return 0;
        panelState::save(hwnd);
        closing=true;
        HANDLE deadline=CreateThread(NULL,0,closeDeadline,NULL,0,NULL);
        if (deadline) CloseHandle(deadline);
        KillTimer(hwnd,WebHover);
        frame::destroy();
        siteview::shutdown();
        editing.reset();
        if (GetCapture()==hwnd) ReleaseCapture();
        KillTimer(hwnd,Slide);
        KillTimer(hwnd,Fold);
        KillTimer(hwnd,Unfold);
        discard();
        DestroyWindow(hwnd);
        return 0;
    }
    case WM_DESTROY:
        siteview::shutdown();
        tray::removeIcon();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(hwnd,msg,wp,lp);
}
int run(HINSTANCE instance) {
    WNDCLASSEXW wc={};
    wc.cbSize=sizeof(wc);
    wc.hIcon=static_cast<HICON>(LoadImageW(instance,MAKEINTRESOURCEW(1),IMAGE_ICON,
        GetSystemMetrics(SM_CXICON),GetSystemMetrics(SM_CYICON),LR_SHARED));
    wc.hIconSm=static_cast<HICON>(LoadImageW(instance,MAKEINTRESOURCEW(1),IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON),GetSystemMetrics(SM_CYSMICON),LR_SHARED));
    wc.lpfnWndProc=procedure;
    wc.hInstance=instance;
    wc.hCursor=LoadCursor(NULL,IDC_ARROW);
    wc.lpszClassName=L"NewsXWin32";
    if (!RegisterClassExW(&wc)) return 1;
    RECT work;
    if (!SystemParametersInfo(SPI_GETWORKAREA,0,&work,0)) return 1;
    bool restored=panelState::restore(work);
    sky::initialize();
    indicator::position=float(page);
    float dpiX,dpiY;
    factory->GetDesktopDpi(&dpiX,&dpiY);
    height=std::max(824,std::min(936,int((work.bottom-work.top-24)*96.0f/dpiX)));
    MaxRows=std::max(1,int((footerY()-WatchTop-4)/53));
    scale=std::min(dpiX/96.0f,(work.bottom-work.top-24)/float(height));
    scale=std::min(scale,(work.right-work.left)/float(width));
    int w=int(width*scale+0.5f), h=int(height*scale+0.5f);
    if (!restored) {
        panelState::anchor.x=work.right-w-24;
        panelState::anchor.y=(work.bottom+work.top-h)/2;
    }
    panelState::anchor=panelState::fit(panelState::anchor,work,w,compact ? frame::capsulePixels() : h);
    POINT origin=panelState::fit(panelState::anchor,work,w,h);
    frame::stripTop=int(panelState::anchor.y-origin.y);
    HWND hwnd=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_TOPMOST,wc.lpszClassName,app,WS_POPUP|WS_SYSMENU|WS_CLIPCHILDREN,
        origin.x,origin.y,w,h,NULL,NULL,instance,NULL);
    if (!hwnd) return 1;
    // Direct2D panel has no text input. EDIT and browser children keep their own IME contexts.
    ImmAssociateContext(hwnd,NULL);
    frame::setLayered(hwnd,true);
    tray::init(hwnd,wc.hIconSm ? wc.hIconSm : wc.hIcon);
    client.start();
    news::load(client.directory(),flashBoard);
    news::loadHot(client.directory(),hotBoard);
    if (page==Flash) headlines::scroll(0);
    ShowWindow(hwnd,SW_SHOW);
    UpdateWindow(hwnd);
    MSG msg;
    for (;;) {
        HANDLE signals[2];
        DWORD n=client.signals(signals);
        // Normally the worker signals midnight. Keep the display date-safe if it stopped.
        DWORD timeout=INFINITE;
        if (!n) market::beijingDay(&timeout);
        DWORD result=MsgWaitForMultipleObjectsEx(n,signals,timeout,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        if (result==WAIT_TIMEOUT && !inTray) InvalidateRect(hwnd,NULL,FALSE);
        if (result==WAIT_FAILED) { DestroyWindow(hwnd); return 1; }
        if (result<n && client.refresh()) {
            unsigned revision=client.hotStatus().revision;
            if (revision && revision!=hotRevision && news::loadHot(client.directory(),hotBoard)) {
                hotRevision=revision;
                scrollHot(hotOffset);
                if (pressed>=TopicBase && pressed<StoryBase) {
                    pressed=None;
                    if (GetCapture()==hwnd) ReleaseCapture();
                }
            }
            headlines::sync();
            reader::sync();
            if (editing) editing->sync(client);
            watchOffset=std::min(watchOffset,std::max(0,filteredWatch()-MaxRows));
            if (!inTray && visibleDataChanged()) InvalidateRect(hwnd,NULL,FALSE);
        }
        while (!closing && PeekMessage(&msg,NULL,0,0,PM_REMOVE)) {
            if (msg.message==WM_QUIT) return int(msg.wParam);
            if (editing && msg.message==WM_KEYDOWN && !(GetKeyState(VK_PROCESSKEY)&0x8000)) {
                if (msg.wParam==VK_ESCAPE || msg.wParam==VK_RETURN) {
                    editorAction(hwnd,msg.wParam==VK_ESCAPE ? CancelEdit : SaveEdit);
                    continue;
                }
                if (editing->adding && (msg.wParam==VK_UP || msg.wParam==VK_DOWN)) {
                    editing->move(msg.wParam==VK_UP ? -1 : 1);
                    InvalidateRect(hwnd,NULL,FALSE);
                    continue;
                }
            }
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        if (closing) return 0;
    }
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR,int) {
    HRESULT runtime=RoInitialize(RO_INIT_SINGLETHREADED);
    SetProcessDPIAware();
    int result=1;
    if (init()) result=run(instance);
    else MessageBox(NULL,L"无法初始化 Direct2D 或 DirectWrite",app,MB_ICONERROR);
    reader::clear();
    discard();
    client.stop();
    for (int i=0;i<Count;++i) release(fonts[i]);
    release(writeFactory);
    icons::shutdown();
    release(roundStroke);
    release(factory);
    if (SUCCEEDED(runtime)) RoUninitialize();
    // All owned resources are released. Avoid hangs in DLL process-detach handlers.
    if (closing) TerminateProcess(GetCurrentProcess(),0);
    return result;
}
