// UI-only preferences are independent of the watch list and worker settings.
namespace panelState {
const DWORD Magic=0x4E585001;
struct Saved {
    DWORD magic;
    POINT origin;
    int lightTheme,minimalMode,tab,venue;
};
POINT anchor={};
std::wstring file() { return client.directory()+L"\\panel-v1.bin"; }

POINT fit(POINT p,const RECT& work,int w,int h) {
    p.x=std::max(work.left,std::min(p.x,work.right-w));
    p.y=std::max(work.top,std::min(p.y,work.bottom-h));
    return p;
}
bool restore(RECT& work) {
    Saved s={};
    if (client.directory().empty() || !news::read(file(),s) || s.magic!=Magic ||
        unsigned(s.minimalMode)>1 || unsigned(s.lightTheme)>1 ||
        s.tab<0 || s.tab>=PageCount || s.venue<0 || s.venue>=VenueCount) return false;
    lightMode=s.lightTheme!=0;
    ui=lightMode ? light : dark;
    minimal=compact=s.minimalMode!=0;
    page=Page(s.tab);
    watchVenue=s.venue;
    anchor=s.origin;
    MONITORINFO info={};
    info.cbSize=sizeof(info);
    if (GetMonitorInfo(MonitorFromPoint(anchor,MONITOR_DEFAULTTONEAREST),&info))
        work=info.rcWork;
    return true;
}
void rememberPosition(HWND hwnd) {
    RECT bounds;
    if (!IsIconic(hwnd) && GetWindowRect(hwnd,&bounds)) {
        frame::visibleRect(bounds);
        anchor.x=bounds.left;
        anchor.y=bounds.top;
    }
}
void save(HWND hwnd) {
    if (client.directory().empty()) return;
    // A hovering capsule can temporarily expand upwards to fit the screen.
    if (!minimal || compact || movingPanel) rememberPosition(hwnd);
    Saved s={Magic,anchor,lightMode,minimal,page,watchVenue};
    market::writeAtomic(file(),&s,sizeof(s));
}
}
