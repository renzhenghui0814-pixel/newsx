#define UNICODE
#define _UNICODE
#define NOMINMAX
#include "settings.h"
#include <algorithm>
#include <ctime>

namespace market {
// Direct2D presents the panel with UpdateLayeredWindow. Keep the native EDIT
// in a small owned popup so opening it never replaces the panel render target.
static LRESULT CALLBACK inputProc(HWND wnd,UINT msg,WPARAM wp,LPARAM lp) {
    HWND owner=GetWindow(wnd,GW_OWNER);
    if (msg==WM_CTLCOLOREDIT || msg==WM_COMMAND || msg==WM_MOUSEWHEEL)
        return SendMessageW(owner,msg,wp,lp);
    if (msg==WM_CLOSE) { PostMessageW(owner,WM_KEYDOWN,VK_ESCAPE,0); return 0; }
    return DefWindowProcW(wnd,msg,wp,lp);
}
void Editor::position(HWND owner) {
    POINT pt=origin;
    if (host && ClientToScreen(owner,&pt))
        SetWindowPos(host,NULL,pt.x,pt.y,0,0,SWP_NOZORDER|SWP_NOSIZE|SWP_NOACTIVATE);
}
Editor::Editor() : adding(false),revision(0),choice(-1),offset(0),filter(0),host(NULL),input(NULL),font(NULL),background(NULL) {
    initialize(data);
}
Editor::~Editor() {
    if (host) DestroyWindow(host);
    if (font) DeleteObject(font);
    if (background) DeleteObject(background);
}
bool Editor::open(HWND owner,bool addMode,float scale,float left,float top,UINT fill,Client& client) {
    adding=addMode;
    if (!load(config,data)) return false;
    background=CreateSolidBrush(RGB(fill>>16,(fill>>8)&255,fill&255));
    font=CreateFontW(-int(14*scale+0.5f),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Microsoft YaHei UI");
    WNDCLASSW wc={};
    wc.lpfnWndProc=inputProc;
    wc.hInstance=GetModuleHandleW(NULL);
    wc.lpszClassName=L"NewsX.EditorInput";
    if (!RegisterClassW(&wc) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return false;
    origin.x=int(left*scale+0.5f);
    origin.y=int((top+89)*scale+0.5f);
    int w=int(282*scale),h=int(23*scale);
    host=CreateWindowExW(WS_EX_TOOLWINDOW,wc.lpszClassName,L"",WS_POPUP|WS_CLIPCHILDREN,
        0,0,w,h,owner,NULL,wc.hInstance,NULL);
    if (!host) return false;
    position(owner);
    input=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL,
        0,0,w,h,host,NULL,wc.hInstance,NULL);
    if (!input) return false;
    SendMessage(input,WM_SETFONT,WPARAM(font),TRUE);
    SendMessage(input,EM_SETLIMITTEXT,adding ? 40 : 4096,0);
    if (adding) {
        revision=client.catalog().revision;
        catalog.open(config.directory);
        search();
    } else {
        std::wstring addresses;
        for (size_t i=0;i<config.fronts.size();++i) {
            if (i) addresses+=L",";
            addresses.append(config.fronts[i].begin(),config.fronts[i].end());
        }
        SetWindowTextW(input,addresses.c_str());
        SendMessage(input,EM_SETSEL,0,-1);
    }
    InvalidateRect(owner,NULL,FALSE);
    UpdateWindow(owner);
    ShowWindow(host,SW_SHOWNOACTIVATE);
    SetFocus(input);
    InvalidateRect(owner,NULL,FALSE);
    return true;
}
void Editor::sync(Client& client) {
    const CatalogStatus& status=client.catalog();
    if (!adding || revision==status.revision) return;
    revision=status.revision;
    if (status.state!=CatalogIdle) {
        std::wstring selected;
        if (choice>=0 && choice<int(matches.size())) selected=matches[choice]->symbol;
        int prior=offset;
        bool loaded=catalog.open(config.directory);
        search();
        if (loaded) {
            offset=std::min(prior,std::max(0,int(matches.size())-7));
            if (!selected.empty()) {
                choice=-1;
                for (int i=0;i<int(matches.size());++i)
                    if (selected==matches[i]->symbol) { choice=i; break; }
                if (choice>=0) offset=std::max(choice-6,std::min(offset,choice));
            }
        }
        else if (status.state==CatalogDone) error=L"读取证券缓存失败，请重试";
    }
}
std::wstring Editor::value() const {
    wchar_t buf[4097]={};
    GetWindowTextW(input,buf,_countof(buf));
    std::wstring s=buf;
    s.erase(0,s.find_first_not_of(L" \t"));
    s.erase(s.find_last_not_of(L" \t")+1);
    if (adding && !s.empty()) CharUpperBuffW(&s[0],DWORD(s.size()));
    return s;
}
void Editor::search() {
    error.clear();
    if (!adding) return;
    matches.clear();
    choice=-1;
    offset=0;
    std::wstring query=value();
    std::replace(query.begin(),query.end(),L'.',L'-');
    int exact=-1;
    const auto consider=[&](const Security& row) {
        if (filter && venue(row.symbol)!=filter) return;
        bool us=usStock(row.symbol);
        if (query.empty()) { matches.push_back(&row); return; }
        PCWSTR display=us ? catalog.nameOf(row.symbol) : row.name;
        if (wcsstr(row.symbol,query.c_str()) || wcsstr(display,query.c_str()) ||
            FindStringOrdinal(FIND_FROMSTART,row.name,-1,query.c_str(),-1,TRUE)>=0) {
            if ((us && query==row.symbol+2) || (exact<0 && (query==row.symbol || query==display)))
                exact=int(matches.size());
            matches.push_back(&row);
        }
    };
    for (unsigned i=0;i<catalog.count();++i) consider(catalog[i]);
    if ((!filter || filter==4) && !query.empty())
        for (UsNames::const_iterator it=catalog.translations.begin();it!=catalog.translations.end();++it)
            if (!*catalog.originalName(it->first.c_str())) consider(it->second);
    if (exact>0) std::rotate(matches.begin(),matches.begin()+exact,matches.begin()+exact+1);
    if (exact>=0 || (matches.size()==1 && !query.empty())) choice=0;
}
void Editor::move(int delta) {
    if (matches.empty()) return;
    choice=std::max(0,std::min(int(matches.size())-1,choice+delta));
    offset=std::max(choice-6,std::min(offset,choice));
    error.clear();
}
bool Editor::save() {
    std::wstring s=value();
    if (adding) {
        if (choice>=0 && choice<int(matches.size())) s=matches[choice]->symbol;
        else {
            std::replace(s.begin(),s.end(),L'.',L'-');
            if (filter>=1 && filter<=3 && s.size()==6 && s.find_first_not_of(L"0123456789")==std::wstring::npos)
                s=(filter==1 ? L"SH" : filter==2 ? L"SZ" : L"BJ")+s;
            if ((!filter || filter==4) && !validSymbol(s.c_str()) && validTicker(s.c_str())) s=L"US"+s;
            if (filter && validSymbol(s.c_str()) && venue(s.c_str())!=filter) {
                error=L"代码与所选市场不符";
                return false;
            }
        }
        int count=data.watchCount;
        if (count>=MaxWatch) { error=L"自选数量已达到上限"; return false; }
        if (!add(data,s,false)) { error=L"请选择证券或输入完整代码，如 SH600519、AAPL"; return false; }
        if (data.watchCount==count) { error=L"该证券已在自选列表中"; return false; }
    } else {
        config.fronts.clear();
        if (!s.empty() && (s.back()==L',' || !parseFronts(s,config))) {
            error=L"请检查地址格式和端口（1 到 65535）";
            return false;
        }
    }
    if (adding) {
        for (int i=0;i<data.watchCount;++i) {
            PCWSTR code=data.codes[data.watch[i]];
            PCWSTR name=catalog.nameOf(code);
            if (*name && (!usStock(code) || chinese(name) || !chinese(config.names[code].c_str()))) config.names[code]=name;
        }
    }
    if (saveSettings(config,data)) return true;
    if (adding) { --data.watchCount; if (data.watch[data.watchCount]>=Fixed) --data.count; }
    error=L"配置保存失败，请检查写入权限";
    return false;
}
}
