// Footer popover drawn in the same Direct2D target as the watch list.
// The single child edit control provides native selection, paste and IME.
enum EditorTarget { CancelEdit=100, SaveEdit, DismissEdit, RefreshList, EditVenue=104, SourceBase=110, MatchBase=120 };
float editorHeight() { return editing->adding ? 510.0f : 314.0f; }
float editorTop() { return footerY()-3-editorHeight(); }
float editorShift() {
    float anchor=bounds(editing->adding ? AddWatch : Fronts).x;
    return std::min(anchor,width-342.f-12.f)-25;
}
bool insideEditor(float x,float y) {
    Bounds rect={25+editorShift(),editorTop(),342,editorHeight()};
    return rect.contains(x,y);
}
Bounds editBounds(int id) {
    float top=editorTop(),bottom=top+editorHeight();
    if (id==DismissEdit) return Bounds{317,12+top,30,30};
    if (id==SaveEdit) return Bounds{200,bottom-52,148,35};
    if (id==CancelEdit) return Bounds{44,bottom-52,148,35};
    if (id==RefreshList) return Bounds{242,120+top,106,28};
    if (id>=MatchBase) return Bounds{44,182+top+(id-MatchBase)*34,304,33};
    if (id>=EditVenue && id<EditVenue+VenueCount) return Bounds{44+61.0f*(id-EditVenue),top+151,59,26};
    return Bounds{44+103.0f*(id-SourceBase),top+188,98,33};
}
int editorHit(float x,float y) {
    if (bounds(AddWatch).contains(x,y)) return AddWatch;
    if (bounds(Fronts).contains(x,y)) return Fronts;
    x-=editorShift();
    for (int i=CancelEdit;i<=DismissEdit;++i) if (editBounds(i).contains(x,y)) return i;
    if (editing->adding) {
        for (int i=EditVenue;i<EditVenue+VenueCount;++i) if (editBounds(i).contains(x,y)) return i;
        if (client.state()!=market::Stopped && client.catalog().state!=market::CatalogBusy && editBounds(RefreshList).contains(x,y)) return RefreshList;
        for (int i=0;i<7 && i+editing->offset<int(editing->matches.size());++i)
            if (editBounds(MatchBase+i).contains(x,y)) return MatchBase+i;
    } else {
        for (int i=0;i<3;++i) if (editBounds(SourceBase+i).contains(x,y)) return SourceBase+i;
    }
    return None;
}
void editorButton(int id,LPCWSTR title,bool selected=false) {
    Bounds b=editBounds(id);
    if (hover==id) box(b.x,b.y,b.w,b.h,8,ui.highlight);
    if (selected && id!=SaveEdit) box(b.x+b.w/2-14,b.y+b.h-2,28,2,1,ui.accent);
    label(title,Label,b.x,b.y+b.h/2,b.w,
          selected || hover==id ? ui.accent : ui.ink,center);
}
void drawEditor() {
    market::Editor& e=*editing;
    float top=editorTop(),bottom=top+editorHeight();
    CenterDialog anchored(editorShift());
    box(25,top,342,editorHeight(),10,ui.panel);
    box(25,top,342,editorHeight(),10,ui.line,true);
    label(e.adding ? L"添加自选" : L"行情站点",Heading,44,top+27,215,ui.ink);
    icons::button(icons::Close,DismissEdit,editBounds(DismissEdit));
    stroke(44,top+49,348,top+49,ui.line,1);
    label(e.adding ? L"代码、中文名或英文名  ·  英伟达 / NVDA" : L"XMD 五档行情前置",Label,44,top+65,300,ui.muted);
    box(44,top+79,304,38,8,ui.background);
    box(44,top+79,304,38,8,GetFocus()==e.input ? ui.accent : ui.line,true);
    if (e.adding) {
        const market::CatalogStatus& state=client.catalog();
        wchar_t info[80];
        bool busy=state.state==market::CatalogBusy && client.state()!=market::Stopped;
        if (busy && state.pages) swprintf_s(info,L"%s目录  %d / %d 页",market::groupName(state.group),state.page,state.pages);
        else if (busy) swprintf_s(info,L"正在刷新%s目录…",market::groupName(state.group));
        else if (e.catalog.day()) swprintf_s(info,L"%02d/%02d 缓存  ·  %u 条匹配",
                        e.catalog.day()/100%100,e.catalog.day()%100,unsigned(e.matches.size()));
        else if (e.catalog.count()) swprintf_s(info,L"本地缓存  ·  %u 条匹配",unsigned(e.matches.size()));
        else wcscpy_s(info,L"暂无证券缓存");
        label(info,Small,45,top+134,195,ui.muted);
        if (hover==RefreshList) box(242,top+120,106,28,7,ui.highlight);
        icons::draw(icons::Refresh,261,top+134,busy ? ui.muted : ui.accent,16);
        label(busy ? L"刷新中…" : L"刷新数据源",Small,275,top+134,70,busy ? ui.muted : ui.accent);
        for (int i=0;i<VenueCount;++i)
            venueTab(editBounds(EditVenue+i),i,i==e.filter,hover==EditVenue+i);
        for (int i=0;i<7 && i+e.offset<int(e.matches.size());++i) {
            int row=i+e.offset;
            Bounds b=editBounds(MatchBase+i);
            const market::Security& item=*e.matches[row];
            bool active=e.choice==row;
            if (hover==MatchBase+i) box(b.x,b.y,b.w,b.h,6,ui.highlight);
            if (active) box(b.x,b.y+8,2,17,1,ui.accent);
            headlines::textBlock(e.catalog.nameOf(item.symbol),Body,53,b.y+8,194,21,active ? ui.accent : ui.ink);
            label(item.symbol,Label,249,b.y+18,84,active ? ui.accent : ui.muted,right);
        }
        if (e.matches.empty()) label(L"可直接输入代码，如 SH600519 或 AAPL",Label,44,top+279,304,ui.muted,center);
        if (e.error.empty()) {
            bool failed=state.state==market::CatalogFailed || client.state()==market::Stopped;
            LPCWSTR cause=state.error[0] ? state.error : L"刷新失败，仍可使用缓存或完整代码";
            label(failed ? cause : L"选择证券后点击添加，或按回车确认",Small,44,bottom-73,304,failed ? ui.orange : ui.muted);
        }
    } else {
        label(L"tcp://主机:端口，多个地址用英文逗号分隔，留空停用",Small,44,top+134,305,ui.muted);
        label(L"分时与 K 线数据源",Label,44,top+170,304,ui.muted);
        const wchar_t* titles[]={L"自动切换",L"腾讯财经",L"东方财富"};
        for (int i=0;i<3;++i) editorButton(SourceBase+i,titles[i],i==e.config.provider);
    }
    if (!e.error.empty()) label(e.error.c_str(),Small,44,bottom-73,304,ui.red);
    editorButton(CancelEdit,L"取消");
    editorButton(SaveEdit,e.adding ? L"添加" : L"保存",true);
}
void editorAction(HWND hwnd,int id) {
    market::Editor& e=*editing;
    bool save=id==SaveEdit;
    if (id==RefreshList) {
        e.error.clear();
        if (!client.requestCatalog(true)) e.error=L"暂时无法刷新证券目录";
    } else if (id>=EditVenue && id<EditVenue+VenueCount) {
        e.filter=id-EditVenue;
        e.search();
    } else if (id>=MatchBase) {
        int row=e.offset+id-MatchBase;
        if (row<int(e.matches.size())) e.choice=row;
        e.error.clear();
    } else if (id>=SourceBase) {
        e.config.provider=market::Provider(id-SourceBase);
        e.error.clear();
    } else if (!save || e.save()) {
        bool adding=e.adding;
        if (save && adding) {
            PCWSTR code=e.data.codes[e.data.watch[e.data.watchCount-1]];
            client.watchList(e.data,e.catalog.nameOf(code));
            watchVenue=e.filter;
            panelState::save(hwnd);
            watchOffset=std::max(0,filteredWatch()-MaxRows);
        }
        editing.reset();
        if (!tracking) {
            POINT pt;
            RECT clientRect;
            tracking=GetCursorPos(&pt) && ScreenToClient(hwnd,&pt) &&
                GetClientRect(hwnd,&clientRect) && PtInRect(&clientRect,pt);
            if (tracking) {
                TRACKMOUSEEVENT event={sizeof(event),TME_LEAVE,hwnd,0};
                TrackMouseEvent(&event);
            }
            frameTime=GetTickCount();
            SetTimer(hwnd,Slide,16,NULL);
        }
        SetFocus(hwnd);
        hover=None;
        if (save && !adding) {
            client.stop();
            watchOffset=0;
            headlines::revision=0;
            hotRevision=0;
            client.start();
        }
        if (minimal && !tracking) SetTimer(hwnd,Fold,230,NULL);
    }
    if (editing) SetFocus(editing->input);
    InvalidateRect(hwnd,NULL,FALSE);
}
