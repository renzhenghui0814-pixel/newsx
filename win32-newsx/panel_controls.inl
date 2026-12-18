// Shared scroll geometry for painting, hit testing and pointer capture.
namespace scrollBar {
enum View { NoView, Stocks, Topics, Stories, Article, Matches };
View dragView=NoView;
float grab=0;
struct Thumb {
    View view;
    float x,top,travel,y,h,limit;
    bool contains(float px,float py) const {
        return view!=NoView && fabsf(px-x)<=6 && py>=y && py<=y+h;
    }
};
Thumb layout() {
    Thumb t={};
    if (compact || removal::active() || siteview::active() || detail>=0) return t;
    float visible=0,pos=0;
    t.x=width-6;
    if (editing) {
        if (!editing->adding) return t;
        t.view=Matches;
        t.x=editorShift()+348;
        t.top=editorTop()+182;
        visible=7;
        t.limit=float(editing->matches.size())-visible;
        pos=float(editing->offset);
    } else if (reading) {
        t.view=Article;
        t.top=reader::Top+4;
        visible=dockY()-t.top-6;
        t.limit=reader::extent();
        pos=reader::offset;
    } else if (page==Watch) {
        t.view=Stocks;
        t.top=WatchTop;
        visible=float(MaxRows);
        t.limit=filteredWatch()-visible;
        pos=float(watchOffset);
    } else if (!headlines::choosing && (page==Hot || page==Flash)) {
        t.top=55;
        if (page==Hot) {
            t.view=Topics;
            visible=float(hotRows());
            t.limit=float(hotLimit());
            pos=float(hotOffset);
        } else {
            t.view=Stories;
            visible=footerY()-60;
            t.limit=float(headlines::limit());
            pos=float(flashScroll);
        }
    }
    if (t.limit<=0) return Thumb();
    float track=t.view==Matches ? 237 : t.view==Article ? visible : footerY()-t.top-5;
    t.h=std::max(28.0f,track*visible/(visible+t.limit));
    t.travel=track-t.h;
    t.y=t.top+t.travel*std::min(1.0f,pos/t.limit);
    return t;
}
void paint() {
    Thumb t=layout();
    if (!t.view) return;
    bool over=hover==ScrollThumb || dragView!=NoView;
    float r=over ? 3.5f : 2.5f;
    canvas->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(t.x-r,t.y,t.x+r,t.y+t.h),r,r),
        color(dragView ? ui.accent : ui.muted,over ? 0.95f : 0.62f));
}
void drag(HWND hwnd,float y) {
    Thumb t=layout();
    if (t.view!=dragView || t.travel<=0) { ReleaseCapture(); return; }
    float pos=t.limit*std::max(0.0f,std::min(1.0f,(y-t.top-grab)/t.travel));
    int row=int(pos+0.5f);
    switch (t.view) {
    case Stocks: watchOffset=row; break;
    case Topics: scrollHot(row); break;
    case Stories: if (row!=flashScroll) headlines::scroll(row); break;
    case Article: reader::scroll(pos); break;
    case Matches: editing->offset=row; break;
    default: break;
    }
    InvalidateRect(hwnd,NULL,FALSE);
}
}
bool onScrollThumb(float x,float y) {
    if (x<width-12 && !editing) return false;
    return scrollBar::layout().contains(x,y);
}

PCWSTR buttonHint(int id) {
    if (removal::active()) {
        if (id==removal::Dismiss) return L"关闭";
        if (id==removal::Cancel) return L"取消";
        return L"删除自选";
    }
    if (editing && id!=AddWatch && id!=Fronts) {
        if (id==DismissEdit) return L"关闭";
        if (id==CancelEdit) return L"取消";
        if (id==SaveEdit) return editing->adding ? L"添加自选" : L"保存设置";
        if (id==RefreshList) return L"刷新列表";
        if (id>=MatchBase) return L"选择证券";
        if (id>=SourceBase) return L"切换数据源";
        if (id>=EditVenue && id<EditVenue+VenueCount) return venues[id-EditVenue];
        return NULL;
    }
    if (id==ModeButton) return minimal ? L"普通模式" : L"极简模式";
    if (id==ThemeButton) return lightMode ? L"深色主题" : L"浅色主题";
    if (id==CloseButton) return L"收起到托盘";
    if (id==BackButton) return L"返回";
    if (id==OpenRedNote) return L"进入小红书";
    if (id==WebBack) return L"网页后退";
    if (id==DeleteWatch) return L"删除自选";
    if (id==AddWatch) return L"添加自选";
    if (id==Fronts) return L"行情站点";
    if (id==FlashSettings) return L"刷新间隔";
    if (id==FlashRefresh || id==ArticleRefresh) return L"刷新";
    if (id==MoreFlash) return L"更多快讯";
    if (id==MoreHot) return L"更多热搜";
    if (isTab(id)) {
        const LPCWSTR names[]={L"概览",L"自选行情",L"微博热搜",L"财联社快讯",L"发现"};
        return names[id-TabBase];
    }
    if (id>=PeriodBase && id<PeriodBase+4) {
        const LPCWSTR names[]={L"分时图",L"日 K 线",L"周 K 线",L"月 K 线"};
        return names[id-PeriodBase];
    }
    if (id>=VenueBase && id<VenueBase+VenueCount) return venues[id-VenueBase];
    if (id>=IntervalBase && id<IntervalBase+6) return L"设置间隔";
    if (id>=DelayBase) return L"美股非实时 · 成交额为美元";
    if (id>=StockBase || (id>=CardBase && id<TopicBase)) return L"查看行情";
    if (id>=TopicBase && id<StoryBase) return L"查看热搜";
    if (id>=StoryBase && id<StoryBase+news::Limit) return L"阅读快讯";
    return NULL;
}
void paintHint() {
    if (!tracking || hover<0 || hintTarget!=hover || pressed!=None || movingPanel || scrollBar::dragView) return;
    PCWSTR text=buttonHint(hover);
    if (!text) return;
    float w=20+12.0f*float(wcslen(text));
    float x=std::max(8.0f,std::min(hintX+12,width-w-8));
    float y=hintY>52 ? hintY-39 : hintY+21;
    // Native child windows cover the Direct2D surface.
    if (hintY<49 && siteview::active()) {
        x=width-123-w;
        y=11;
    } else if (siteview::active()) {
        if (hintY>=dockY()) {
            x=hintX>width/2 ? hintX-w-30 : hintX+30;
            y=dockY()+14;
        } else y=std::min(y,webTop()-28);
    }
    if (editing && y<editorTop()+117 && y+26>editorTop()+79) y=editorTop()+48;
    box(x,y,w,26,7,ui.panel);
    box(x,y,w,26,7,ui.border,true);
    label(text,Small,x,y+13,w,ui.ink,center);
}
