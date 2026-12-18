// The panel's X hides the window. The shell's Close command and the tray
// menu both take the normal shutdown path, including the worker job.
namespace tray {
const UINT callback=WM_APP+10;
const UINT showCommand=0x1010,exitCommand=0x1020;
UINT taskbarCreated=0;
NOTIFYICONDATAW icon={};
bool registered=false,version4=false;

bool install() {
    if (closing || !icon.hWnd || !icon.hIcon) return false;
    if (registered && Shell_NotifyIconW(NIM_MODIFY,&icon)) return true;
    registered=Shell_NotifyIconW(NIM_ADD,&icon)!=FALSE;
    if (registered) {
        icon.uVersion=NOTIFYICON_VERSION_4;
        version4=Shell_NotifyIconW(NIM_SETVERSION,&icon)!=FALSE;
    }
    return registered;
}
void init(HWND hwnd,HICON smallIcon) {
    taskbarCreated=RegisterWindowMessageW(L"TaskbarCreated");
    icon.cbSize=sizeof(icon);
    icon.hWnd=hwnd;
    icon.uID=1;
    icon.uFlags=NIF_MESSAGE|NIF_ICON|NIF_TIP|NIF_SHOWTIP;
    icon.uCallbackMessage=callback;
    icon.hIcon=smallIcon;
    wcscpy_s(icon.szTip,L"NewsX");
    install();
    HMENU systemMenu=GetSystemMenu(hwnd,FALSE);
    if (systemMenu) {
        AppendMenuW(systemMenu,MF_SEPARATOR,0,NULL);
        AppendMenuW(systemMenu,MF_STRING,exitCommand,L"退出 NewsX");
    }
}
void removeIcon() {
    if (registered) Shell_NotifyIconW(NIM_DELETE,&icon);
    registered=false;
    icon.hWnd=NULL;
}
void hide(HWND hwnd) {
    if (closing || inTray) return;
    // Keep the panel accessible if the notification area is unavailable.
    if (!install()) {
        MessageBoxW(hwnd,L"系统托盘暂时不可用，已保留面板。按 Alt+F4 可退出。",app,MB_ICONWARNING);
        return;
    }
    panelState::save(hwnd);
    inTray=true;
    if (siteview::active()) siteview::suspend();
    if (removal::active()) removal::close(hwnd);
    if (GetCapture()==hwnd) ReleaseCapture();
    ShowWindow(hwnd,SW_HIDE);
    KillTimer(hwnd,WebHover);
    KillTimer(hwnd,Slide);
    KillTimer(hwnd,DockSlide);
    indicator::position=float(page);
    KillTimer(hwnd,Fold);
    KillTimer(hwnd,Unfold);
    tracking=draggedPanel=false;
    hover=pressed=None;
    pointerX=pointerY=-1;
    progress=0;
    headlines::choosing=false;
    client.requestNews(-1);
    discard();
}
void show(HWND hwnd) {
    if (closing) return;
    bool restoring=inTray;
    inTray=false;
    if (restoring && !compact && siteview::active()) {
        siteview::resume();
        SetTimer(hwnd,WebHover,100,NULL);
    }
    ShowWindow(hwnd,IsIconic(hwnd) ? SW_RESTORE : SW_SHOW);
    SetWindowPos(hwnd,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
    SetForegroundWindow(hwnd);
    SetFocus(editing ? editing->input : hwnd);
    client.requestNews(headlines::first());
    InvalidateRect(hwnd,NULL,FALSE);
    if (minimal && !tracking && !editing && !compact) SetTimer(hwnd,Fold,230,NULL);
}
void menu(HWND hwnd,POINT pt) {
    HMENU popup=CreatePopupMenu();
    if (!popup) return;
    AppendMenuW(popup,MF_STRING,showCommand,L"显示 NewsX");
    AppendMenuW(popup,MF_SEPARATOR,0,NULL);
    AppendMenuW(popup,MF_STRING,exitCommand,L"退出");
    SetMenuDefaultItem(popup,showCommand,FALSE);
    SetForegroundWindow(hwnd);
    UINT command=TrackPopupMenuEx(popup,TPM_RETURNCMD|TPM_NONOTIFY|TPM_RIGHTBUTTON|TPM_BOTTOMALIGN,
                                  pt.x,pt.y,hwnd,NULL);
    DestroyMenu(popup);
    PostMessageW(hwnd,WM_NULL,0,0);
    if (command==showCommand) show(hwnd);
    else if (command==exitCommand) PostMessageW(hwnd,WM_CLOSE,0,0);
    else Shell_NotifyIconW(NIM_SETFOCUS,&icon);
}
void notify(HWND hwnd,WPARAM wp,LPARAM lp) {
    UINT action=LOWORD(lp);
    if (action==NIN_SELECT || action==NIN_KEYSELECT || (!version4 && action==WM_LBUTTONUP)) {
        show(hwnd);
    } else if (action==WM_CONTEXTMENU || (!version4 && action==WM_RBUTTONUP)) {
        POINT pt={GET_X_LPARAM(wp),GET_Y_LPARAM(wp)};
        if (!version4 || (pt.x==-1 && pt.y==-1)) GetCursorPos(&pt);
        menu(hwnd,pt);
    }
}
}
