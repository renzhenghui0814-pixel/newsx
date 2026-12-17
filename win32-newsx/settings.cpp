#define UNICODE
#define _UNICODE
#define NOMINMAX
#include "settings.h"
#include <algorithm>
#include <ctime>

namespace market {
Editor::Editor() : adding(false),revision(0),choice(-1),offset(0),input(NULL),font(NULL),background(NULL) {
    initialize(data);
}
Editor::~Editor() {
    if (input) DestroyWindow(input);
    if (font) DeleteObject(font);
    if (background) DeleteObject(background);
}
bool Editor::open(HWND owner,bool addMode,float scale,float top,UINT fill,Client& client) {
    adding=addMode;
    if (!load(config,data)) return false;
    background=CreateSolidBrush(RGB(fill>>16,(fill>>8)&255,fill&255));
    font=CreateFontW(-int(14*scale+0.5f),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Microsoft YaHei UI");
    input=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL,
        int(55*scale),int((top+89)*scale),int(282*scale),int(23*scale),owner,NULL,GetModuleHandle(NULL),NULL);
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
    SetFocus(input);
    return true;
}
void Editor::sync(Client& client) {
    const CatalogStatus& status=client.catalog();
    if (!adding || revision==status.revision) return;
    revision=status.revision;
    if (status.state==CatalogDone || (!catalog.count() && status.state!=CatalogIdle)) {
        if (catalog.open(config.directory)) search();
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
    for (unsigned i=0;i<catalog.count();++i) {
        const Security& row=catalog[i];
        if (query.empty() || wcsstr(row.symbol,query.c_str()) || wcsstr(row.name,query.c_str()))
            matches.push_back(i);
    }
    if (matches.size()==1 && !query.empty()) choice=0;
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
        if (choice>=0 && choice<int(matches.size())) s=catalog[matches[choice]].symbol;
        int count=data.watchCount;
        if (count>=MaxWatch) { error=L"自选数量已达到上限"; return false; }
        if (!add(data,s,false)) { error=L"请选择证券或输入 SH、SZ、BJ 开头的完整代码"; return false; }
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
            if (*name) config.names[code]=name;
        }
    }
    if (saveSettings(config,data)) return true;
    if (adding) --data.watchCount;
    error=L"配置保存失败，请检查写入权限";
    return false;
}
}
