// Both entry points share the same modal and commit by symbol, never by row position.
namespace removal {
enum Stage { Hidden, Menu, Confirm };
enum Action { MenuDelete=160, Cancel, Accept, Dismiss };
Stage stage=Hidden;
Bounds menu={};
wchar_t symbol[9]={},name[81]={};
bool saveFailed=false;

bool active() { return stage!=Hidden; }
float top() { return (height-190)*0.5f; }
Bounds area(int id) {
    if (id==MenuDelete) return Bounds{menu.x+4,menu.y+4,menu.w-8,menu.h-8};
    if (id==Dismiss) return Bounds{317,top()+12,30,30};
    return Bounds{id==Cancel ? 44.0f : 200.0f,top()+137,148,35};
}
int hit(float x,float y) {
    if (stage==Menu) return area(MenuDelete).contains(x,y) ? MenuDelete : None;
    for (int id=Cancel;id<=Dismiss;++id)
        if (area(id).contains(x,y)) return id;
    return None;
}
void close(HWND hwnd) {
    stage=Hidden;
    hover=None;
    if (minimal && !tracking && !inTray) SetTimer(hwnd,Fold,230,NULL);
    InvalidateRect(hwnd,NULL,FALSE);
}
void show(HWND hwnd,int slot,Stage next,float x=0,float y=0) {
    if (!client.data().watched(slot)) return;
    market::Quote q=client.quote(slot);
    wcscpy_s(symbol,q.symbol);
    wcscpy_s(name,q.name);
    stage=next;
    saveFailed=false;
    hover=None;
    pointerX=pointerY=-1;
    KillTimer(hwnd,Fold);
    if (stage==Menu) {
        menu=Bounds{std::max(10.0f,std::min(x,width-148.0f)),y+3,138,44};
        if (menu.y+menu.h>footerY()) menu.y=y-menu.h-3;
    }
    InvalidateRect(hwnd,NULL,FALSE);
}
void draw() {
    if (stage==Menu) {
        box(menu.x,menu.y+2,menu.w,menu.h,10,ui.line);
        box(menu.x,menu.y,menu.w,menu.h,10,ui.panel);
        box(menu.x,menu.y,menu.w,menu.h,10,ui.border,true);
        Bounds b=area(MenuDelete);
        if (hover==MenuDelete) box(b.x,b.y,b.w,b.h,7,ui.redTag);
        icons::draw(icons::Trash,b.x+20,b.y+18,ui.red,18);
        label(L"删除自选",Body,b.x+40,b.y+18,84,ui.red);
        return;
    }
    float y=top();
    canvas->FillRectangle(D2D1::RectF(1,1,width-1,float(height-1)),color(0x020812,lightMode ? 0.25f : 0.56f));
    box(25,y,342,190,16,ui.panel);
    box(25,y,342,190,16,ui.border,true);
    label(L"删除自选",Heading,44,y+27,210,ui.ink);
    icons::button(icons::Close,Dismiss,area(Dismiss));
    stroke(44,y+49,348,y+49,ui.line,1);
    label(saveFailed ? L"保存失败，未删除。请重试。" : L"确定从自选列表中删除以下证券吗？",
          Body,44,y+73,304,saveFailed ? ui.red : ui.ink);
    box(44,y+91,304,32,7,ui.highlight);
    headlines::textBlock(name[0] ? name : L"证券代码",Heading,55,y+97,180,21,ui.ink);
    label(symbol,Label,237,y+107,100,ui.muted,right);
    Bounds cancel=area(Cancel),accept=area(Accept);
    box(cancel.x,cancel.y,cancel.w,cancel.h,8,hover==Cancel ? ui.highlight : ui.background);
    box(cancel.x,cancel.y,cancel.w,cancel.h,8,ui.line,true);
    label(L"取消",Body,cancel.x,cancel.y+17,cancel.w,hover==Cancel ? ui.accent : ui.ink,center);
    box(accept.x,accept.y,accept.w,accept.h,8,hover==Accept ? 0xAD2439 : 0xC33446);
    label(L"确认删除",Body,accept.x,accept.y+17,accept.w,0xFFFFFF,center);
}
void action(HWND hwnd,int id) {
    if (stage==Menu && id==MenuDelete) {
        stage=Confirm;
        hover=None;
        InvalidateRect(hwnd,NULL,FALSE);
        return;
    }
    if (stage==Confirm && id==Accept) {
        market::Settings config;
        market::Symbols list;
        market::initialize(list);
        bool ok=market::load(config,list);
        if (ok) {
            int slot=list.find(symbol);
            if (list.watched(slot)) {
                int row=0;
                while (row<list.watchCount && list.watch[row]!=slot) ++row;
                for (int i=row+1;i<list.watchCount;++i) {
                    list.watch[i-1]=list.watch[i];
                    list.favorite[i-1]=list.favorite[i];
                }
                --list.watchCount;
                ok=market::saveSettings(config,list);
            }
        }
        if (!ok) {
            saveFailed=true;
            InvalidateRect(hwnd,NULL,FALSE);
            return;
        }
        if (detail>=0) selectDetail(-1);
        client.watchList(list);
        watchOffset=std::min(watchOffset,std::max(0,filteredWatch()-MaxRows));
    }
    close(hwnd);
}
}
