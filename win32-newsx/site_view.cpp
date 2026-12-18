#define NOMINMAX
#include "site_view.h"
#include <wrl.h>
#include <cwchar>
#include <WebView2.h>
#include <deque>
#include <imm.h>
#pragma comment(lib,"imm32.lib")

namespace siteview {
// Panel commands are asynchronous and carry a page ticket. COM interfaces
// stay in the browser STA.
namespace bridge {
struct State {
    unsigned ticket;
    PCWSTR message;
    bool back;
};
SRWLOCK guard=SRWLOCK_INIT;
State state={};
bool current(unsigned ticket) {
    AcquireSRWLockShared(&guard);
    bool same=state.ticket==ticket;
    ReleaseSRWLockShared(&guard);
    return same;
}
}
namespace browser {
void theme(bool light);
void resume();
bool mount();
void sleepBrowser();
void park();
HWND host=NULL;
unsigned ticket=0;
const UINT_PTR IdleTimer=0x5742;
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Callback;
HWND panel=NULL;
// The timer outlives the detail page, including when the panel is in the tray.
const UINT IdleDelay=3*60*1000;
HWND idleOwner=NULL;
ULONGLONG idleDeadline=0;
bool idleRequested=false;
RECT area={};
std::wstring folder,keyword,url,desktopAgent;
Site site=Weibo;
PCWSTR loadingText() { return site==Xiaohongshu ? L"正在加载小红书…" : L"正在加载微博详情…"; }
PCWSTR failureText() { return site==Xiaohongshu ? L"小红书加载失败，请按 F5 重试" : L"微博页面加载失败，请点击刷新重试"; }
bool lightMode=false;
// Creation and navigation have different lifetimes. Only one controller is ever
// being created, even when the user goes back and opens another site or topic.
unsigned generation=0,request=0;
bool creating=false,visible=false,loading=false,exiting=false;
UINT64 navigation=0;
bool backEnabled=false,resetHistory=false,historyReady=false;
DWORD loadStarted=0;
std::wstring expected,popup,appearance,historyRoot;
PCWSTR status=NULL;
ComPtr<ICoreWebView2Controller> controller;
ComPtr<ICoreWebView2> web;

void cancelIdle() {
    if (idleOwner) KillTimer(idleOwner,IdleTimer);
    idleOwner=NULL;
    idleDeadline=0;
}
void releaseBrowser() {
    idleRequested=false;
    ++generation;
    creating=false;
    ComPtr<ICoreWebView2Controller> old;
    old.Swap(controller);
    web.Reset();
    std::wstring().swap(appearance);
    desktopAgent.clear();
    if (old) old->Close();
}
std::wstring topicUrl(PCWSTR topic) {
    char utf8[640];
    int n=WideCharToMultiByte(CP_UTF8,0,topic,-1,utf8,sizeof(utf8),NULL,NULL);
    if (n<=1) return L"";
    std::wstring result=L"https://m.weibo.cn/p/index?containerid=100103type%3D1%26q%3D%23";
    const wchar_t hex[]=L"0123456789ABCDEF";
    for (int i=0;i<n-1;++i) {
        unsigned char c=utf8[i];
        if ((c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') ||
            c=='-' || c=='_' || c=='.' || c=='~') { result+=c; continue; }
        result+=L'%';
        result+=hex[c>>4];
        result+=hex[c&15];
    }
    return result+L"%23&page_type=searchall";
}
void publish() {
    AcquireSRWLockExclusive(&bridge::guard);
    bool same=bridge::state.ticket==ticket;
    if (same) {
        bridge::state.message=status;
        bridge::state.back=visible && backEnabled;
    }
    ReleaseSRWLockExclusive(&bridge::guard);
    if (same && panel) InvalidateRect(panel,NULL,FALSE);
}
void notify(PCWSTR text) {
    status=text;
    publish();
}
bool http(PCWSTR uri) {
    return uri && (!_wcsnicmp(uri,L"https://",8) || !_wcsnicmp(uri,L"http://",7));
}
void updateBack() {
    BOOL available=FALSE;
    if (visible && web && historyReady) {
        web->get_CanGoBack(&available);
        if (available && !historyRoot.empty()) {
            LPWSTR source=NULL;
            if (FAILED(web->get_Source(&source)) || !http(source) || historyRoot==source || url==source)
                available=FALSE;
            CoTaskMemFree(source);
        }
    }
    if (backEnabled!=(available!=FALSE)) {
        backEnabled=available!=FALSE;
        publish();
    }
}
void startHistory() {
    if (!resetHistory || !visible || !web) return;
    resetHistory=false;
    unsigned ticket=request;
    LPWSTR source=NULL;
    historyRoot=SUCCEEDED(web->get_Source(&source)) && http(source) ? source : url;
    CoTaskMemFree(source);
    // The same controller previously displayed other sites or topics and about:blank.
    // Discard only its session history after the new topic has committed.
    HRESULT result=web->CallDevToolsProtocolMethod(L"Page.resetNavigationHistory",L"{}",
        Callback<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>(
            [ticket](HRESULT hr,PCWSTR)->HRESULT {
                if (ticket==request && visible) {
                    if (SUCCEEDED(hr)) historyRoot.clear();
                    historyReady=true;
                    updateBack();
                }
                return S_OK;
            }).Get());
    if (FAILED(result)) {
        historyReady=true;
        updateBack();
    }
}
std::wstring readScript(WORD id) {
    HRSRC resource=FindResourceW(NULL,MAKEINTRESOURCEW(id),MAKEINTRESOURCEW(10));
    if (!resource) return L"";
    HGLOBAL data=LoadResource(NULL,resource);
    const char* raw=data ? static_cast<const char*>(LockResource(data)) : NULL;
    int bytes=int(SizeofResource(NULL,resource));
    if (!raw || !bytes) return L"";
    std::wstring js(bytes,0);
    js.resize(MultiByteToWideChar(CP_UTF8,0,raw,bytes,&js[0],bytes));
    return js;
}
void applyTheme() {
    if (!web || !visible || appearance.empty()) return;
    std::wstring script=site==Xiaohongshu ?
        L"(()=>{if(!/(^|\\.)xiaohongshu\\.com$/.test(location.hostname))return;window.__newsxLoadingCss='';" :
        L"(()=>{if(!/(^|\\.)weibo\\.(cn|com)$|(^|\\.)sina\\.com\\.cn$/.test(location.hostname))return;";
    script+=L"window.__newsxTheme={hideBack:true,loginOnly:true,";
    script+=lightMode ?
        L"dark:false,bg:'#EFF3F6',surface:'#FFFFFF',raised:'#E1EAF5',fg:'#213340',secondary:'#536672',link:'#216DA6',border:'#D8E2E8'};" :
        L"dark:true,bg:'#000000',surface:'#171717',raised:'#232323',fg:'#F2F2F2',secondary:'#BDBDBD',link:'#8CC8EF',border:'#373737'};";
    script+=appearance;
    script+=L"\n;(()=>{const id='newsx-native-scroll';const s=document.getElementById(id)||document.createElement('style');"
            L"s.id=id;const c=window.__newsxTheme;"
            L"s.textContent='::-webkit-scrollbar:vertical{width:7px!important}'"
            L"+'::-webkit-scrollbar-thumb:vertical{background:'+c.secondary+'99!important;border-radius:5px}'"
            L"+'::-webkit-scrollbar-thumb:vertical:hover{background:'+c.secondary+'!important}';"
            L"if(!s.isConnected)document.documentElement.appendChild(s);})();";
    script+=L"\n})();";
    web->ExecuteScript(script.c_str(),NULL);
}
void navigateEntry() {
    if (!visible || !web) return;
    // Restore the runtime's original desktop UA when leaving mobile Weibo.
    ComPtr<ICoreWebView2Settings> settings;
    ComPtr<ICoreWebView2Settings2> agent;
    PCWSTR mobile=L"Mozilla/5.0 (Linux; Android 13) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Mobile Safari/537.36";
    if (FAILED(web->get_Settings(&settings)) || FAILED(settings.As(&agent)) ||
        FAILED(agent->put_UserAgent(site==Xiaohongshu ? desktopAgent.c_str() : mobile))) {
        notify(failureText());
        return;
    }
    appearance=site==Xiaohongshu ? readScript(103)+L"\n"+readScript(104) : readScript(101)+L"\n"+readScript(102);
    loading=true;
    loadStarted=GetTickCount();
    navigation=0;
    expected=url;
    resetHistory=true;
    historyReady=false;
    updateBack();
    notify(loadingText());
    if (FAILED(web->Navigate(url.c_str()))) {
        loading=false;
        expected.clear();
        notify(failureText());
    }
}
bool configure(unsigned serial) {
    ComPtr<ICoreWebView2Settings> settings;
    ComPtr<ICoreWebView2Settings2> mobile;
    if (FAILED(web->get_Settings(&settings)) || FAILED(settings.As(&mobile))) return false;
    ComPtr<ICoreWebView2Settings3> shortcuts;
    if (SUCCEEDED(settings.As(&shortcuts))) shortcuts->put_AreBrowserAcceleratorKeysEnabled(FALSE);
    settings->put_AreDefaultContextMenusEnabled(FALSE);
    settings->put_AreDevToolsEnabled(FALSE);
    settings->put_IsWebMessageEnabled(FALSE);
    settings->put_IsStatusBarEnabled(FALSE);
    LPWSTR agent=NULL;
    if (FAILED(mobile->get_UserAgent(&agent)) || !agent) return false;
    desktopAgent=agent;
    CoTaskMemFree(agent);
    EventRegistrationToken token={};
    if (FAILED(web->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(
        [serial](ICoreWebView2*,ICoreWebView2NewWindowRequestedEventArgs* args)->HRESULT {
            args->put_Handled(TRUE);
            LPWSTR uri=NULL;
            if (serial==generation && visible && expected.empty() && !status && SUCCEEDED(args->get_Uri(&uri)) && http(uri)) {
                popup=uri;
                PostMessageW(panel,LinkMessage,0,ticket);
            }
            CoTaskMemFree(uri);
            return S_OK;
        }).Get(),&token))) return false;
    ComPtr<ICoreWebView2_18> modern;
    if (SUCCEEDED(web.As(&modern))) {
        modern->add_LaunchingExternalUriScheme(Callback<ICoreWebView2LaunchingExternalUriSchemeEventHandler>(
            [](ICoreWebView2*,ICoreWebView2LaunchingExternalUriSchemeEventArgs* args)->HRESULT {
                return args->put_Cancel(TRUE);
            }).Get(),&token);
    }
    if (FAILED(web->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
        [serial](ICoreWebView2*,ICoreWebView2NavigationStartingEventArgs* args)->HRESULT {
            LPWSTR uri=NULL;
            args->get_Uri(&uri);
            bool blank=uri && !wcscmp(uri,L"about:blank");
            if (serial!=generation || (!visible && !blank) ||
                (visible && (!http(uri) || (!expected.empty() && expected!=uri)))) {
                args->put_Cancel(TRUE);
            } else if (visible) {
                expected.clear();
                args->get_NavigationId(&navigation);
                loadStarted=GetTickCount();
                loading=true;
            }
            CoTaskMemFree(uri);
            return S_OK;
        }).Get(),&token))) return false;
    web->add_HistoryChanged(Callback<ICoreWebView2HistoryChangedEventHandler>(
        [serial](ICoreWebView2*,IUnknown*)->HRESULT {
            if (generation==serial) updateBack();
            return S_OK;
        }).Get(),&token);
    // Apply the palette before slow media finishes. NavigationCompleted also
    // covers pages which replace their initial DOM during startup.
    web->add_ContentLoading(Callback<ICoreWebView2ContentLoadingEventHandler>(
        [serial](ICoreWebView2*,ICoreWebView2ContentLoadingEventArgs* args)->HRESULT {
            UINT64 id=0;
            args->get_NavigationId(&id);
            if (serial==generation && visible && navigation && navigation==id) {
                startHistory();
                applyTheme();
            }
            return S_OK;
        }).Get(),&token);
    if (FAILED(web->add_NavigationCompleted(Callback<ICoreWebView2NavigationCompletedEventHandler>(
        [serial](ICoreWebView2*,ICoreWebView2NavigationCompletedEventArgs* args)->HRESULT {
            UINT64 id=0;
            args->get_NavigationId(&id);
            if (generation!=serial || !controller || !visible || !navigation || id!=navigation) return S_OK;
            loading=false;
            BOOL ok=FALSE;
            COREWEBVIEW2_WEB_ERROR_STATUS error=COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN;
            args->get_IsSuccess(&ok);
            args->get_WebErrorStatus(&error);
            if (!ok && error==COREWEBVIEW2_WEB_ERROR_STATUS_OPERATION_CANCELED && !status) return S_OK;
            if (ok) { startHistory(); applyTheme(); }
            updateBack();
            if (!bridge::current(ticket)) return S_OK;
            if (ok && !mount()) ok=FALSE;
            if (FAILED(controller->put_IsVisible(ok))) ok=FALSE;
            if (ok && bridge::current(ticket)) ShowWindow(host,SW_SHOWNOACTIVATE);
            else park();
            notify(ok ? NULL : failureText());
            return S_OK;
        }).Get(),&token))) return false;
    controller->add_AcceleratorKeyPressed(Callback<ICoreWebView2AcceleratorKeyPressedEventHandler>(
        [serial](ICoreWebView2Controller*,ICoreWebView2AcceleratorKeyPressedEventArgs* args)->HRESULT {
            COREWEBVIEW2_KEY_EVENT_KIND kind;
            UINT key=0;
            if (visible && generation==serial && SUCCEEDED(args->get_KeyEventKind(&kind)) &&
                kind==COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN && SUCCEEDED(args->get_VirtualKey(&key)) &&
                (key==VK_ESCAPE || key==VK_F5)) {
                args->put_Handled(TRUE);
                PostMessageW(panel,KeyMessage,key,ticket);
            }
            return S_OK;
        }).Get(),&token);
    return true;
}
HRESULT attach(unsigned serial,HRESULT hr,ICoreWebView2Controller* created) {
    if (serial!=generation) {
        if (created) created->Close();
        return S_OK;
    }
    creating=false;
    controller=created;
    if (FAILED(hr) || !controller || FAILED(controller->put_IsVisible(FALSE)) ||
        FAILED(controller->put_Bounds(area)) || FAILED(controller->get_CoreWebView2(&web)) || !configure(serial)) {
        releaseBrowser();
        if (visible) notify(L"网页初始化失败，请更新 WebView2 后重试");
        return S_OK;
    }
    if (!visible && idleRequested) sleepBrowser();
    if (visible && bridge::current(ticket)) {
        theme(lightMode);
        navigateEntry();
    }
    return S_OK;
}
// The web window is a child only while displaying a page. Detach it
// before closing the controller so input queues separate before teardown.
void park() {
    if (!host || !IsWindow(host)) return;
    ShowWindow(host,SW_HIDE);
    if (GetParent(host)) SetParent(host,NULL);
    if (!GetParent(host)) SetWindowLongPtrW(host,GWL_STYLE,WS_POPUP|WS_CLIPCHILDREN);
}
RECT placement={};
bool mount() {
    if (!host || !IsWindow(panel)) return false;
    if (GetParent(host)!=panel) {
        SetWindowLongPtrW(host,GWL_STYLE,WS_CHILD|WS_CLIPCHILDREN|WS_CLIPSIBLINGS);
        SetParent(host,panel);
        if (GetParent(host)!=panel || !bridge::current(ticket)) return false;
    }
    return SetWindowPos(host,HWND_TOP,placement.left,placement.top,area.right,area.bottom,
                        SWP_NOACTIVATE|SWP_FRAMECHANGED)!=FALSE;
}
void theme(bool light) {
    lightMode=light;
    ComPtr<ICoreWebView2_13> newer;
    ComPtr<ICoreWebView2Profile> profile;
    ComPtr<ICoreWebView2Controller2> background;
    if (controller && SUCCEEDED(controller.As(&background))) {
        COREWEBVIEW2_COLOR color={255,255,255,255};
        if (!light) { color.R=0; color.G=0; color.B=0; }
        background->put_DefaultBackgroundColor(color);
    }
    if (web && SUCCEEDED(web.As(&newer)) && SUCCEEDED(newer->get_Profile(&profile)))
        profile->put_PreferredColorScheme(light ? COREWEBVIEW2_PREFERRED_COLOR_SCHEME_LIGHT : COREWEBVIEW2_PREFERRED_COLOR_SCHEME_DARK);
    if (visible && !status) applyTheme();
}
void moved() {
    if (visible && controller) controller->NotifyParentWindowPositionChanged();
}
void follow() {
    std::wstring link;
    link.swap(popup);
    if (visible && web && http(link.c_str())) web->Navigate(link.c_str());
}
// Closing the last controller starts process teardown. On affected systems
// the IME blocks inside DLL detach and Windows waits synchronously for the
// browser thread even after its child window has been detached from NewsX.
void sleepBrowser() {
    cancelIdle();
    if (visible || exiting) return;
    idleRequested=true;
    std::wstring().swap(appearance);
    if (!web) return; // A pending controller will sleep when it attaches.
    ComPtr<ICoreWebView2_3> power;
    if (FAILED(web.As(&power))) return; // Leave the hidden blank page alive.
    const unsigned serial=generation;
    power->TrySuspend(Callback<ICoreWebView2TrySuspendCompletedHandler>(
        [serial](HRESULT hr,BOOL suspended)->HRESULT {
            // A quick reopen may have raced the asynchronous suspend request.
            if (serial==generation && !exiting && !idleRequested && web && SUCCEEDED(hr) && suspended) {
                ComPtr<ICoreWebView2_3> current;
                if (SUCCEEDED(web.As(&current))) current->Resume();
            }
            return S_OK;
        }).Get());
}
void sleepIfIdle(HWND hwnd) {
    // KillTimer does not remove a WM_TIMER already queued before a reopen.
    if (idleOwner!=hwnd || visible || exiting) return;
    ULONGLONG now=GetTickCount64();
    if (now<idleDeadline) {
        if (!SetTimer(hwnd,IdleTimer,UINT(idleDeadline-now),NULL)) sleepBrowser();
        return;
    }
    sleepBrowser();
}
void suspend() {
    if (!visible) return;
    visible=false;
    ++request;
    loading=false;
    navigation=0;
    expected.clear();
    resetHistory=historyReady=backEnabled=false;
    historyRoot.clear();
    popup.clear();
    park();
    if (controller) controller->put_IsVisible(FALSE);
    // Release page content without repeatedly tearing down the browser process.
    if (web) web->Navigate(L"about:blank");
    if (panel && !visible && (controller || creating)) {
        idleOwner=host;
        idleDeadline=GetTickCount64()+IdleDelay;
        if (!SetTimer(idleOwner,IdleTimer,IdleDelay,NULL)) sleepBrowser();
    }
}
void close() {
    suspend();
    panel=NULL;
    keyword.clear();
    url.clear();
    status=NULL;
}
void shutdown() {
    if (exiting) return;
    exiting=true;
    park();
    cancelIdle();
    visible=false;
    panel=NULL;
    releaseBrowser();
}
void resume() {
    if (!panel || exiting) return;
    cancelIdle();
    if (idleRequested) {
        idleRequested=false;
        ComPtr<ICoreWebView2_3> power;
        if (web && SUCCEEDED(web.As(&power))) power->Resume();
    }
    visible=true;
    ++request;
    if (!host || folder.empty() || url.empty()) { notify(L"无法打开网页"); return; }
    notify(loadingText());
    if (controller) {
        controller->put_Bounds(area);
        theme(lightMode);
        navigateEntry();
        return;
    }
    if (creating) return;
    creating=true;
    unsigned serial=++generation;
    HRESULT result=CreateCoreWebView2EnvironmentWithOptions(NULL,folder.c_str(),NULL,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
        [serial](HRESULT hr,ICoreWebView2Environment* env)->HRESULT {
            if (serial!=generation) return S_OK;
            // Finish an in-flight creation even when the user has left. The
            // controller stays hidden and attach() checks the current ticket.
            if (exiting) { creating=false; return S_OK; }
            if (FAILED(hr) || !env || FAILED(env->CreateCoreWebView2Controller(host,
                Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                    [serial](HRESULT code,ICoreWebView2Controller* created)->HRESULT {
                        return attach(serial,code,created);
                    }).Get()))) {
                creating=false;
                if (visible) notify(L"无法创建网页，请检查 WebView2 运行时");
            }
            return S_OK;
        }).Get());
    if (FAILED(result)) {
        creating=false;
        notify(L"请安装 Microsoft Edge WebView2 运行时");
    }
}
bool canBack() { return visible && backEnabled; }
void back() {
    if (!browser::canBack() || !web) return;
    backEnabled=false;
    publish();
    if (FAILED(web->GoBack())) updateBack();
}
void refresh() {
    if (!visible || creating || (loading && GetTickCount()-loadStarted<5000)) return;
    if (!web) { resume(); return; }
    if (status || FAILED(web->Reload())) navigateEntry();
    else {
        loadStarted=GetTickCount();
        loading=true;
    }
}
void open(HWND parent,const std::wstring& dir,RECT bounds,Site target,PCWSTR topic,bool light) {
    close();
    panel=parent;
    placement=bounds;
    area=RECT{0,0,bounds.right-bounds.left,bounds.bottom-bounds.top};
    folder=dir.empty() ? L"" : dir+L"\\WeiboWebView2";
    site=target;
    keyword=site==Xiaohongshu ? L"小红书" : topic;
    url=site==Xiaohongshu ? L"https://www.xiaohongshu.com/explore" : topicUrl(topic);
    lightMode=light;
    resume();
}
}
#include "site_thread.inl"
}
