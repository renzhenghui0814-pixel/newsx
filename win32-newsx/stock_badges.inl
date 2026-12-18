// A small visible-page cache. Direct2D bitmaps belong to the current target.
namespace badges {
// Use the less contrasting of the normal and highlighted row backgrounds
// so hovering never changes the identity of the mark.
float luminance(UINT rgb) {
    static float linear[256]={};
    if (!linear[255]) for (int i=0;i<256;++i) {
        float c=i/255.f;
        linear[i]=c<=0.04045f ? c/12.92f : std::pow((c+0.055f)/1.055f,2.4f);
    }
    return 0.2126f*linear[(rgb>>16)&255]+0.7152f*linear[(rgb>>8)&255]+0.0722f*linear[rgb&255];
}
float contrast(float l,float bg) {
    return (std::max(l,bg)+0.05f)/(std::min(l,bg)+0.05f);
}
int channel(UINT rgb,int shift) { return (rgb>>shift)&255; }
int spread(UINT rgb) {
    int r=channel(rgb,16),g=channel(rgb,8),b=channel(rgb,0);
    return std::max(r,std::max(g,b))-std::min(r,std::min(g,b));
}
UINT readable(UINT rgb,float bg) {
    if (contrast(luminance(rgb),bg)>=3.f) return rgb;
    if (spread(rgb)<32) return ui.ink;
    // Tint or shade the original hue instead of using its complementary colour.
    for (int step=1;step<=8;++step) {
        UINT tint=0;
        for (int shift=0;shift<24;shift+=8)
            tint|=((channel(rgb,shift)*(8-step)+(lightMode ? 0 : 255)*step)/8)<<shift;
        if (contrast(luminance(tint),bg)>=3.f) return tint;
    }
    return ui.ink;
}
const int edge=stocklogo::Edge, area=edge*edge;
int distanceRGB(DWORD a,DWORD b) {
    int d=0;
    for (int shift=0;shift<24;shift+=8)
        d=std::max(d,std::abs(channel(a,shift)-channel(b,shift)));
    return d;
}
DWORD premultiply(UINT rgb,int a) {
    DWORD out=DWORD(a)<<24;
    for (int shift=0;shift<24;shift+=8)
        out|=((channel(rgb,shift)*a+127)/255)<<shift;
    return out;
}
// Recover fractional coverage from the original matte, including counters
// inside letters. Native transparent artwork already has its own coverage.
void trimMatte(stocklogo::Tile& tile) {
    DWORD* p=tile.pixels;
    DWORD matte=p[0];
    int matching=0,peak=0;
    for (int i=0;i<area;++i) {
        if ((p[i]>>24)!=255) return;
        int d=distanceRGB(p[i],matte);
        if (d<=10 && (i%edge==0 || i%edge==edge-1 || i<edge || i>=area-edge)) ++matching;
        peak=std::max(peak,d);
    }
    if (matching<230 || peak<48) return;
    bool colored=spread(matte)>48;
    if (colored) {
        // Check that the foreground really follows a matte-to-white ramp.
        int samples=0,offRamp=0;
        int range=distanceRGB(matte,0xFFFFFF);
        for (int i=0;i<area;++i) {
            int d=distanceRGB(p[i],matte);
            if (d<=20) continue;
            ++samples;
            if (d+distanceRGB(p[i],0xFFFFFF)>range+20) ++offRamp;
        }
        if (offRamp*10>samples) colored=false;
    }
    for (int i=0;i<area;++i) {
        int d=distanceRGB(p[i],matte);
        if (d<=10) { p[i]=0; continue; }
        int a=(d-10)*255/(peak-10);
        if (colored) {
            // White lettering on a solid brand tile becomes a brand-coloured glyph.
            p[i]=premultiply(matte,a);
            continue;
        }
        // Remove the background contribution in premultiplied space.
        DWORD out=DWORD(a)<<24;
        for (int shift=0;shift<24;shift+=8) {
            int v=channel(p[i],shift)-(channel(matte,shift)*(255-a)+127)/255;
            out|=std::min(a,std::max(0,v))<<shift;
        }
        p[i]=out;
    }
}
// Decide once from the solid ink. Edge pixels must never flip independently.
void adaptInk(stocklogo::Tile& tile) {
    int weight=0,neutral=0,bright=0;
    double sum=0;
    for (int i=0;i<area;++i) {
        DWORD p=tile.pixels[i];
        int a=p>>24;
        if (a<128) continue;
        weight+=a;
        if (channel(p,8)*255>220*a && spread(p)*255<32*a) bright+=a;
        if (spread(p)*255>32*a) continue;
        neutral+=a;
        sum+=channel(p,8)*255;
    }
    if (!weight) return;
    if (neutral*3<weight*2) {
        // Some transparent PNGs carry a pale fringe from an earlier white
        // composite. Reduce only translucent neutral fringe, never opaque ink.
        if (bright*10<weight) for (int i=0;i<area;++i) {
            DWORD& p=tile.pixels[i];
            int a=p>>24;
            if (a==255 || !a || spread(p)*255>32*a) continue;
            int whiteness=channel(p,8)*255/a;
            if (whiteness<=210) continue;
            int fade=(whiteness-210)*(255-a)/45;
            DWORD out=0;
            for (int shift=0;shift<=24;shift+=8)
                out|=DWORD(channel(p,shift)*(255-fade)/255)<<shift;
            p=out;
        }
        return;
    }
    UINT gray=UINT(sum/neutral)*0x010101;
    if (contrast(luminance(gray),luminance(ui.highlight))>=3.f) return;
    for (int i=0;i<area;++i) {
        DWORD& p=tile.pixels[i];
        int a=p>>24;
        if (spread(p)*255<=32*a) p=premultiply(ui.ink,a);
    }
}
// Only trusted build-time resources use this decoder. Network images are
// decoded and bounded by the quote worker, never by the panel.
bool bundledTile(PCWSTR code,stocklogo::Tile& tile) {
    if (!wcscmp(code,L"USGOOGL")) code=L"USGOOG";
    HRSRC resource=FindResourceW(NULL,code,RT_RCDATA);
    if (!resource) return false;
    DWORD size=SizeofResource(NULL,resource);
    BYTE* data=static_cast<BYTE*>(LockResource(LoadResource(NULL,resource)));
    if (!data || !size) return false;
    if (size==sizeof(tile)) {
        memcpy(tile.pixels,data,size);
        return true;
    }
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICBitmapSource> source;
    UINT w=0,h=0;
    return SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory,NULL,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory))) &&
        SUCCEEDED(factory->CreateStream(&stream)) &&
        SUCCEEDED(stream->InitializeFromMemory(data,size)) &&
        SUCCEEDED(factory->CreateDecoderFromStream(stream.Get(),NULL,WICDecodeMetadataCacheOnDemand,&decoder)) &&
        SUCCEEDED(decoder->GetFrame(0,&frame)) &&
        SUCCEEDED(frame->GetSize(&w,&h)) && w==stocklogo::Edge && h==stocklogo::Edge &&
        SUCCEEDED(WICConvertBitmapSource(GUID_WICPixelFormat32bppPBGRA,frame.Get(),&source)) &&
        SUCCEEDED(source->CopyPixels(NULL,w*4,sizeof(tile),reinterpret_cast<BYTE*>(tile.pixels)));
}
struct Entry {
    ID2D1Bitmap* image;
    unsigned revision;
    bool seen,checked,bundled,light,legacyUS;
    D2D1_RECT_F source;
    void prepare(stocklogo::Tile& tile) {
        trimMatte(tile);
        const int n=stocklogo::Edge;
        adaptInk(tile);
        int x0=n,y0=n,x1=0,y1=0;
        for (int y=0;y<n;++y) for (int x=0;x<n;++x) {
            if ((tile.pixels[y*n+x]>>24)<24) continue;
            x0=std::min(x0,x); y0=std::min(y0,y);
            x1=std::max(x1,x+1); y1=std::max(y1,y+1);
        }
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
    const bool reload=!item.checked || (item.image && item.light!=lightMode);
    if (reload || ((!item.image || item.legacyUS) && item.revision!=client.logoRevision())) {
        item.checked=true;
        item.revision=client.logoRevision();
        stocklogo::Tile tile;
        if (reload || item.bundled) item.bundled=bundledTile(code,tile);
        const std::wstring& dir=client.directory();
        bool loaded=item.bundled;
        if (!loaded && !dir.empty()) {
            // On an unrelated download, leave an existing fallback bitmap alone.
            loaded=market::usStock(code) && news::read(stocklogo::apiPath(dir,code),tile);
            if (loaded) item.legacyUS=false;
            else if (reload || !item.image) {
                loaded=news::read(stocklogo::path(dir,code),tile);
                item.legacyUS=loaded && market::usStock(code);
            }
        }
        if (loaded) {
            item.light=lightMode;
            if (wcscmp(code,L"REDNOTE")) item.prepare(tile);
            const UINT side=stocklogo::Edge;
            D2D1_BITMAP_PROPERTIES props=D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED));
            release(item.image);
            canvas->CreateBitmap(D2D1::SizeU(side,side),tile.pixels,side*4,props,&item.image);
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
void wordmark(Mark mark,float x,float y,float size,bool index) {
    const float bg=luminance(ui.highlight);
    mark.ink=readable(mark.ink,bg);
    mark.accent=readable(mark.accent,bg);
    // Draw in a 32-unit grid. Shear around the optical centre so the
    // baseline and the two cuts below it share the same inclination.
    const bool latin=mark.title[0]<128;
    const size_t n=wcslen(mark.title);
    const float k=size/28.0f;
    float sx=n==1 ? 1.36f : latin ? (n>2 ? 0.82f : 1.04f) : 0.88f;
    float sy=n==1 ? 1.36f : 1.05f;
    float cy=index ? 14.0f : 16.0f;
    D2D1_MATRIX_3X2_F old;
    canvas->GetTransform(&old);
    const auto grid=D2D1::Matrix3x2F::Scale(k,k)*D2D1::Matrix3x2F::Translation(x-2*k,y-2*k)*old;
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
            float w=logo.source.right-logo.source.left,h=logo.source.bottom-logo.source.top;
            float ratio=size/std::max(w,h);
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
