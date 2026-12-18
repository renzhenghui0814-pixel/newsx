// A small visible-page cache. Direct2D bitmaps belong to the current target.
namespace badges {
struct Entry {
    ID2D1Bitmap* image;
    unsigned revision;
    bool seen,checked,bundled;
    UINT backing;
    D2D1_RECT_F source;
    void inspect(const DWORD* pixels) {
        // The cache is premultiplied BGRA. Ignore empty pixels when choosing
        // contrast, and trim external padding without stretching the mark.
        int x0=64,y0=64,x1=0,y1=0,white=0,clear=0,solid=0,matching=0;
        DWORD corner=pixels[0];
        for (int y=0;y<64;++y) for (int x=0;x<64;++x) {
            DWORD p=pixels[y*64+x];
            if (p==corner && (!x || !y || x==63 || y==63)) ++matching;
            if ((p>>24)<24) { ++clear; continue; }
            x0=std::min(x0,x); y0=std::min(y0,y);
            x1=std::max(x1,x+1); y1=std::max(y1,y+1);
            if ((p>>24)<160) continue;
            ++solid;
            unsigned cutoff=(p>>24)*86/100;
            if ((p&255)>cutoff && ((p>>8)&255)>cutoff && ((p>>16)&255)>cutoff) ++white;
        }
        backing=clear>512 && white*2>solid ? 0x202C3B : 0xFFFFFF;
        if ((corner>>24)==255 && matching>230) backing=corner&0xFFFFFF;
        source=x0<x1 && y0<y1 ? D2D1::RectF(float(x0),float(y0),float(x1),float(y1))
                               : D2D1::RectF(0,0,64,64);
    }
};
std::map<std::wstring,Entry> entries;
market::LogoList visible;
void clear() {
    for (auto i=entries.begin();i!=entries.end();++i) release(i->second.image);
    entries.clear();
}
void begin() {
    ZeroMemory(&visible,sizeof(visible));
    for (auto i=entries.begin();i!=entries.end();++i) i->second.seen=false;
}
void finish() {
    client.requestLogos(visible);
    for (auto i=entries.begin();i!=entries.end();) {
        if (i->second.seen) ++i;
        else {
            release(i->second.image);
            i=entries.erase(i);
        }
    }
}
Entry& bitmap(PCWSTR code) {
    Entry& item=entries[code];
    item.seen=true;
    if (!item.checked || (!item.image && item.revision!=client.logoRevision())) {
        item.checked=true;
        item.revision=client.logoRevision();
        stocklogo::Tile tile;
        const void* pixels=NULL;
        HRSRC resource=FindResourceW(NULL,code,RT_RCDATA);
        if (resource && SizeofResource(NULL,resource)==sizeof(tile))
            pixels=LockResource(LoadResource(NULL,resource));
        item.bundled=pixels!=NULL;
        if (!pixels && !client.directory().empty() && news::read(stocklogo::path(client.directory(),code),tile))
            pixels=tile.pixels;
        if (pixels) {
            item.inspect(static_cast<const DWORD*>(pixels));
            const UINT side=stocklogo::Edge;
            D2D1_BITMAP_PROPERTIES props=D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED));
            release(item.image);
            canvas->CreateBitmap(D2D1::SizeU(side,side),pixels,side*4,props,&item.image);
        }
    }
    if (!item.bundled && visible.count<int(_countof(visible.codes)))
        wcscpy_s(visible.codes[visible.count++],code);
    return item;
}
struct Mark {
    PCWSTR title;
    UINT ink,accent;
};
Mark indexMark(PCWSTR code) {
    if (!wcscmp(code,L"BJ899050")) return Mark{L"京指",0xA72036,0xF5A325};
    if (!wcscmp(code,L"SZ399006")) return Mark{L"创业",0x0867A6,0x16BDA2};
    if (!wcscmp(code,L"SH000688")) return Mark{L"科创",0x4835AE,0x508BFF};
    if (!wcscmp(code,L"SH000300") || !wcscmp(code,L"SZ399300")) return Mark{L"300",0x163C89,0xF65943};
    if (!wcscmp(code,L"SH000016")) return Mark{L"50",0x173983,0xD19832};
    if (!wcscmp(code,L"USDJI")) return Mark{L"道指",0x18326B,0xCC3842};
    if (!wcscmp(code,L"USIXIC")) return Mark{L"纳指",0x006788,0x00BAD5};
    if (code[0]==L'B') return Mark{L"京指",0xA72036,0xF5A325};
    if (code[1]==L'Z') return Mark{L"深指",0x006F76,0x00B790};
    return Mark{L"沪指",0x143D98,0x329CFF};
}
void plate(float x,float y,float size,UINT fill) {
    const float radius=size*0.265f;
    box(x,y,size,size,radius,fill);
    if (lightMode || fill!=0xFFFFFF)
        canvas->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x,y,x+size,y+size),radius,radius),
            color(ui.border,lightMode ? 0.52f : 0.35f),0.8f);
}
void wordmark(const Mark& mark,float x,float y,float size,bool index) {
    plate(x,y,size,0xFFFFFF);
    // Draw in a 32-unit grid. Shear around the optical centre so the
    // baseline and the two cuts below it share the same inclination.
    const bool latin=mark.title[0]<128;
    const size_t n=wcslen(mark.title);
    const float k=size/32.0f;
    float sx=n==1 ? 1.36f : latin ? (n>2 ? 0.82f : 1.04f) : 0.88f;
    float sy=n==1 ? 1.36f : 1.05f;
    float cy=index ? 14.0f : 16.0f;
    D2D1_MATRIX_3X2_F old;
    canvas->GetTransform(&old);
    const auto grid=D2D1::Matrix3x2F::Scale(k,k)*D2D1::Matrix3x2F::Translation(x,y)*old;
    const float lean=index ? -0.15f : -0.07f;
    canvas->SetTransform(D2D1::Matrix3x2F(sx,0,lean,sy,16,cy)*grid);
    label(mark.title,latin ? MarkLatin : MarkCN,-24,0,48,mark.ink,center);
    if (index) {
        canvas->SetTransform(D2D1::Matrix3x2F(1,-0.05f,-0.48f,1,5.5f,24.6f)*grid);
        canvas->FillRectangle(D2D1::RectF(0,0,14,2.2f),color(mark.ink));
        canvas->FillRectangle(D2D1::RectF(15.4f,0,22,2.2f),color(mark.accent));
    }
    canvas->SetTransform(old);
}
void draw(const market::Quote& q,float x,float y,float size) {
    PCWSTR code=q.symbol;
    if (market::isIndex(code) || market::usIndex(code)) {
        wordmark(indexMark(code),x,y,size,true);
        return;
    }
    if (stocklogo::company(code)) {
        Entry& logo=bitmap(code);
        if (logo.image) {
            plate(x,y,size,logo.backing);
            float w=logo.source.right-logo.source.left,h=logo.source.bottom-logo.source.top;
            float ratio=size*(w>2*h ? 0.88f : 0.76f)/std::max(w,h);
            float dx=(size-w*ratio)/2,dy=(size-h*ratio)/2;
            canvas->DrawBitmap(logo.image,D2D1::RectF(x+dx,y+dy,x+size-dx,y+size-dy),
                1.0f,D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,logo.source);
            return;
        }
    }
    std::wstring title;
    if (market::gold(code)) title=L"金";
    else if (market::usStock(code)) title=std::wstring(code+2).substr(0,3);
    else if (wcsstr(q.name,L"ETF")) title=L"ETF";
    else if (wcsstr(q.name,L"LOF")) title=L"LOF";
    else if (*q.name) title=std::wstring(q.name).substr(0,2);
    else title=wcslen(code)==8 ? code+6 : L"N";
    wordmark(Mark{title.c_str(),market::gold(code) ? 0xA16B0Du : 0x23466Au,0},x,y,size,false);
}
}
