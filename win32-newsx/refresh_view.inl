// The worker shares a single notification event across all data sources.
// Compare only what the current view displays, after syncing the data models.
bool visibleDataChanged() {
    if (!compact && (siteview::active() || page==Discover)) return false;
    struct Visible {
        market::State state;
        market::Quote rows[18]; // at most 13 visible watch rows at 936 DIPs
        market::Depth depth;
        market::Breadth breadth;
        market::NewsStatus news;
        market::HotStatus hot;
        market::CatalogStatus catalog;
        unsigned logos,minutes[CardCount],history,headlines,topics;
        int day,watchCount,latestDay;
        wchar_t latestTime[9];
        bool nightValid;
    };
    static Visible previous={};
    Visible next;
    ZeroMemory(&next,sizeof(next));
    next.state=client.state();
    next.day=market::beijingDay();
    if (compact) {
        for (int i=0;i<market::Indices;++i) {
            market::Quote q=client.quote(i);
            next.rows[i].price=q.price;
            next.rows[i].previous=q.previous;
            next.rows[i].fresh=q.fresh;
        }
    } else if (reading) {
        const market::NewsStatus& s=client.newsStatus();
        next.news.articleRequest=s.articleRequest;
        next.news.articleImages=s.articleImages;
        next.news.articleFailed=s.articleFailed;
        next.news.articleComplete=s.articleComplete;
    } else if (detail>=0) {
        market::Quote& q=next.rows[0];
        q=client.quote(detail,&next.depth);
        next.nightValid=next.depth.overnightTime>_time64(NULL)-3600;
        next.logos=client.logoRevision();
        if (market::isIndex(q.symbol)) next.breadth=client.breadth(detail);
        if (detailView::period!=market::Minute) next.history=client.history().revision;
        if (detailView::period==market::Minute || (market::usStock(q.symbol) && !market::valid(q.price)))
            next.minutes[0]=client.minuteRevision(detail);
    } else if (page==Home) {
        for (int i=0;i<CardCount;++i) {
            next.rows[i]=client.quote(i);
            next.minutes[i]=client.minuteRevision(i);
        }
        next.headlines=headlines::revision;
        next.topics=hotRevision;
        next.hot.failed=client.hotStatus().failed;
        next.news.failed=client.newsStatus().failed;
    } else if (page==Watch) {
        next.logos=client.logoRevision();
        next.watchCount=filteredWatch();
        const int count=visibleRows();
        if (count>int(_countof(next.rows))) return true;
        for (int i=0;i<count;++i) {
            market::Quote q=client.quote(filteredWatch(watchOffset+i));
            // Per-row timestamps and subscription freshness are not rendered.
            ZeroMemory(q.time,sizeof(q.time));
            q.fresh=false;
            next.rows[i]=q;
        }
        if (watchVenue!=4) {
            market::Quote q=client.latest();
            next.latestDay=q.day;
            wcscpy_s(next.latestTime,q.time);
        }
        if (editing) next.catalog=client.catalog();
    } else if (page==Hot) {
        next.hot=client.hotStatus();
        next.topics=hotRevision;
    } else if (page==Flash) {
        next.news=client.newsStatus();
        next.headlines=headlines::revision;
    }
    if (!memcmp(&previous,&next,sizeof(next))) return false;
    memcpy(&previous,&next,sizeof(next));
    return true;
}

// A one-shot trailing frame keeps the last pointer position even when the
// stream of mouse moves ends before the next 30 Hz frame.
namespace chartHover {
DWORD painted=0;
bool waiting=false;
void cancel(HWND hwnd) {
    if (waiting) KillTimer(hwnd,HoverFrame);
    waiting=false;
}
void request(HWND hwnd) {
    if (waiting) return;
    DWORD elapsed=GetTickCount()-painted;
    if (elapsed<33) waiting=SetTimer(hwnd,HoverFrame,33-elapsed,NULL)!=0;
    if (!waiting) InvalidateRect(hwnd,NULL,FALSE);
}
int bookRow(float x,float y) {
    if (x<12 || x>=442 || market::cross(detail)) return -1;
    PCWSTR code=client.data().codes[detail];
    if (market::isIndex(code) || market::usStock(code)) return -1;
    for (int i=0;i<10;++i)
        if (fabsf(y-(chartEnd()+36+19.5f*i+(i<5 ? 0 : 3)))<10) return i;
    return -1;
}
bool inMinutes(float x,float y) {
    return y>=chartTop()+57 && y<=chartEnd()-23 &&
        x>=detailView::plotLeft-6 && x<=detailView::plotRight+6;
}
void move(HWND hwnd,float x,float y) {
    using namespace detailView;
    float oldX=pointerX,oldY=pointerY;
    pointerX=x;
    pointerY=y;
    bool changed=focusBar>=0;
    focusBar=-1;
    if (dragging) {
        int previous=windows[period].offset;
        drag(x);
        changed=changed || windows[period].offset!=previous;
    } else if (period==market::Minute) {
        bool before=inMinutes(oldX,oldY),after=inMinutes(x,y);
        changed=changed || before!=after || (after && oldX!=x);
    } else if ((oldX!=x || oldY!=y) && (inPlot(x,y) || inPlot(oldX,oldY))) {
        changed=true;
    }
    if (changed || bookRow(oldX,oldY)!=bookRow(x,y) ||
        (!dragging && breadthLayout.hit(oldX,oldY)!=breadthLayout.hit(x,y))) request(hwnd);
}
}
