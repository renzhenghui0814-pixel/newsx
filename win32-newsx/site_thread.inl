// Included in namespace siteview. Only the browser thread touches browser::*.
namespace bridge {
enum Action { Open, Hide, Leave, Move, Theme, Back, Refresh, Follow, Stop };
struct Command {
    Action action;
    unsigned ticket;
    HWND parent;
    RECT bounds;
    Site site;
    bool light;
    std::wstring directory,topic;
};
std::deque<Command> queue;
HANDLE wake=NULL,thread=NULL;
bool stopping=false;
bool take(Command& command) {
    AcquireSRWLockExclusive(&guard);
    bool ready=!queue.empty();
    if (ready) {
        command=std::move(queue.front());
        queue.pop_front();
    }
    ReleaseSRWLockExclusive(&guard);
    return ready;
}
void dispatch(const Command& c) {
    switch (c.action) {
    case Open:
        browser::ticket=c.ticket;
        browser::open(c.parent,c.directory,c.bounds,c.site,c.topic.c_str(),c.light);
        break;
    case Hide: browser::suspend(); break;
    case Leave:
        browser::close();
        PostMessageW(c.parent,DetachedMessage,0,c.ticket);
        break;
    case Move: browser::moved(); break;
    case Theme: browser::theme(c.light); break;
    case Back: browser::back(); break;
    case Refresh: browser::refresh(); break;
    case Follow: browser::follow(); break;
    default: break;
    }
}
DWORD WINAPI run(void*) {
    HRESULT hr=CoInitializeEx(NULL,COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(hr)) {
        browser::host=CreateWindowExW(WS_EX_TOOLWINDOW,L"STATIC",L"",WS_POPUP|WS_CLIPCHILDREN,
            0,0,1,1,NULL,NULL,GetModuleHandleW(NULL),NULL);
        if (browser::host) ImmAssociateContext(browser::host,NULL);
    }
    bool done=false;
    while (!done) {
        DWORD result=MsgWaitForMultipleObjectsEx(1,&wake,INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        if (result==WAIT_FAILED) break;
        Command c;
        while (take(c)) {
            if (c.action==Stop) { done=true; break; }
            // Always execute detach operations, even if a later page superseded them.
            if (c.action==Hide || c.action==Leave || current(c.ticket)) dispatch(c);
        }
        MSG msg;
        while (!done && PeekMessageW(&msg,NULL,0,0,PM_REMOVE)) {
            if (msg.message==WM_QUIT) { done=true; break; }
            if (msg.hwnd==browser::host && msg.message==WM_TIMER && msg.wParam==browser::IdleTimer) {
                browser::releaseIfIdle(msg.hwnd);
                continue;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    browser::shutdown();
    if (browser::host && IsWindow(browser::host)) DestroyWindow(browser::host);
    browser::host=NULL;
    if (SUCCEEDED(hr)) CoUninitialize();
    return 0;
}
// The following fields and command submission are panel-thread only.
HWND owner=NULL;
bool showing=false;
std::wstring title,directory;
RECT placement={};
bool lightMode=false;
Site site=Weibo;
unsigned serial=0;
void reset(PCWSTR text) {
    AcquireSRWLockExclusive(&guard);
    state.ticket=++serial;
    state.message=text;
    state.back=false;
    ReleaseSRWLockExclusive(&guard);
}
void send(Action action) {
    if (stopping) return;
    if (!thread && action==Open) {
        wake=CreateEventW(NULL,FALSE,FALSE,NULL);
        if (wake) thread=CreateThread(NULL,0,run,NULL,0,NULL);
        if (!thread) {
            if (wake) CloseHandle(wake);
            wake=NULL;
            reset(L"无法启动网页线程，请重新打开");
        }
    }
    if (!thread) return;
    Command c={};
    c.action=action;
    c.ticket=serial;
    c.light=lightMode;
    c.parent=owner;
    if (action==Open) {
        c.site=site;
        c.topic=title;
        c.directory=directory;
        c.bounds=placement;
    }
    AcquireSRWLockExclusive(&guard);
    if (action==Stop) queue.clear();
    if (action==Move && !queue.empty() && queue.back().action==Move) queue.pop_back();
    queue.push_back(std::move(c));
    ReleaseSRWLockExclusive(&guard);
    SetEvent(wake);
}
PCWSTR loading() { return site==Xiaohongshu ? L"正在加载小红书…" : L"正在加载微博详情…"; }
}
bool active() { return bridge::owner!=NULL; }
bool detached(LPARAM ticket) { return !active() && unsigned(ticket)==bridge::serial; }
bool current(LPARAM ticket) { return bridge::showing && unsigned(ticket)==bridge::serial; }
PCWSTR title() { return bridge::title.c_str(); }
PCWSTR message() {
    AcquireSRWLockShared(&bridge::guard);
    PCWSTR text=bridge::state.message;
    ReleaseSRWLockShared(&bridge::guard);
    return text;
}
bool canBack() {
    AcquireSRWLockShared(&bridge::guard);
    bool back=bridge::state.back;
    ReleaseSRWLockShared(&bridge::guard);
    return back;
}
void open(HWND parent,const std::wstring& dir,RECT bounds,Site target,PCWSTR topic,bool light) {
    bridge::owner=parent;
    bridge::showing=true;
    bridge::site=target;
    bridge::title=target==Xiaohongshu ? L"小红书" : topic;
    bridge::reset(bridge::loading());
    bridge::directory=dir;
    bridge::placement=bounds;
    bridge::lightMode=light;
    bridge::send(bridge::Open);
    InvalidateRect(parent,NULL,FALSE);
}
void close() {
    if (!active()) return;
    bridge::showing=false;
    bridge::reset(NULL);
    bridge::send(bridge::Leave);
    bridge::owner=NULL;
}
void suspend() {
    if (!bridge::showing) return;
    bridge::showing=false;
    bridge::reset(NULL);
    bridge::send(bridge::Hide);
}
void resume() {
    if (!active() || bridge::showing) return;
    bridge::showing=true;
    bridge::reset(bridge::loading());
    // The initial Open may have been superseded before STA initialization.
    bridge::send(bridge::Open);
}
void moved() { if (bridge::showing) bridge::send(bridge::Move); }
void theme(bool light) {
    bridge::lightMode=light;
    if (active()) bridge::send(bridge::Theme);
}
void follow() { if (bridge::showing) bridge::send(bridge::Follow); }
void refresh() { if (bridge::showing) bridge::send(bridge::Refresh); }
void back() { if (canBack()) bridge::send(bridge::Back); }
void shutdown() {
    if (bridge::stopping) return;
    bridge::showing=false;
    bridge::owner=NULL;
    bridge::reset(NULL);
    bridge::send(bridge::Stop);
    bridge::stopping=true;
}
