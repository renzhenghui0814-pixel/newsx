// WebView2 and EDIT need an opaque host. Only those views use the separate rim.
namespace frame {
HWND rim=NULL;
int pad=0;
float radius() { return compact ? compactHeight*0.5f : 19.0f; }
void move(HWND owner) {
    RECT r;
    if (rim && GetWindowRect(owner,&r))
        SetWindowPos(rim,NULL,r.left-pad,r.top-pad,0,0,SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOZORDER);
}
void show(bool visible) {
    if (rim) ShowWindow(rim,visible ? SW_SHOWNOACTIVATE : SW_HIDE);
}
void destroy() {
    if (rim) DestroyWindow(rim);
    rim=NULL;
}
DWORD pixel(UINT rgb,float opacity) {
    DWORD a=DWORD(255*std::min(1.0f,std::max(0.0f,opacity))+0.5f);
    return (a<<24) | (((((rgb>>16)&255)*a+127)/255)<<16) |
           (((((rgb>>8)&255)*a+127)/255)<<8) | (((rgb&255)*a+127)/255);
}
bool compose(HWND owner,int w,int h) {
    if (!rim) rim=CreateWindowExW(WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,
        L"STATIC",L"",WS_POPUP,0,0,0,0,owner,NULL,GetModuleHandleW(NULL),NULL);
    if (!rim) return false;
    pad=std::max(1,int(9*scale+0.5f));
    const int W=w+2*pad,H=h+2*pad;
    const float r=std::min(radius()*scale,h*0.5f);
    const float edge=std::max(1.0f,scale);
    BITMAPINFO info={};
    info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth=W;
    info.bmiHeader.biHeight=-H;
    info.bmiHeader.biPlanes=1;
    info.bmiHeader.biBitCount=32;
    HDC dc=CreateCompatibleDC(NULL);
    if (!dc) return false;
    void* bits=NULL;
    HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,NULL,0);
    if (!bitmap) { DeleteDC(dc); return false; }
    HGDIOBJ old=SelectObject(dc,bitmap);
    DWORD* pixels=static_cast<DWORD*>(bits);
    ZeroMemory(pixels,size_t(W)*H*sizeof(DWORD));
    HRGN body=CreateRectRgn(0,0,0,0),row=CreateRectRgn(0,0,0,0);
    bool ok=body && row;
    // Use the same signed distance for the hard interior and fractional rim.
    // Fully covered pixels belong to the owner. Partial ones belong to the rim.
    const int corner=int(ceilf(r+edge+1));
    for (int y=0;ok && y<H;++y) {
        float dy=std::min(y,H-1-y)+0.5f-pad;
        int inset=0;
        int limit=dy>r+edge+1 ? pad+corner : (W+1)/2;
        for (int x=0;x<limit;++x) {
            float dx=x+0.5f-pad;
            float a=std::max(0.0f,r-dx),b=std::max(0.0f,r-dy);
            float d=r-sqrtf(a*a+b*b);
            if (d<0.5f && x>=pad) ++inset;
            float coverage=std::min(1.0f,std::max(0.0f,d+0.5f));
            DWORD value=pixel(ui.border,std::min(coverage,edge+0.5f-d));
            if (coverage<1.0f) {
                float shadow=std::max(0.0f,1+d/pad);
                float alpha=(lightMode ? 0.13f : 0.23f)*shadow*shadow*(1-coverage);
                value+=pixel(0x050B17,alpha);
            }
            pixels[y*W+x]=pixels[y*W+W-1-x]=value;
        }
        int line=y-pad;
        if (line<0 || line>=h) continue;
        if (line>=corner && line<h-corner && line!=corner) continue;
        int bottom=line==corner && h>2*corner ? h-corner : line+1;
        ok=SetRectRgn(row,inset,line,w-inset,bottom) && CombineRgn(body,body,row,RGN_OR)!=ERROR;
    }
    RECT bounds;
    if (ok && GetWindowRect(owner,&bounds)) {
        POINT pos={bounds.left-pad,bounds.top-pad},origin={};
        SIZE size={W,H};
        BLENDFUNCTION blend={AC_SRC_OVER,0,255,AC_SRC_ALPHA};
        ok=UpdateLayeredWindow(rim,NULL,&pos,&size,dc,&origin,0,&blend,ULW_ALPHA)!=FALSE;
    } else ok=false;
    SelectObject(dc,old);
    DeleteObject(bitmap);
    DeleteDC(dc);
    if (row) DeleteObject(row);
    if (ok && SetWindowRgn(owner,body,TRUE)) {
        show(IsWindowVisible(owner)!=FALSE && !inTray);
        return true;
    }
    if (body) DeleteObject(body);
    return false;
}
void update(HWND hwnd,int w,int h) {
    if (compose(hwnd,w,h)) return;
    destroy();
    const int diameter=int(2*radius()*scale+0.5f);
    HRGN region=CreateRoundRectRgn(0,0,w+1,h+1,diameter,diameter);
    if (region && !SetWindowRgn(hwnd,region,TRUE)) DeleteObject(region);
}

// On native pages the content and the outline are a single layered bitmap.
// Only pixels intersecting the corner curves need fractional coverage.
bool layered=false;
HDC surface=NULL;
HBITMAP dib=NULL;
HGDIOBJ original=NULL;
DWORD* pixels=NULL;
SIZE extent={};
// The HWND keeps its expanded bounds. Transparent pixels outside this strip
// pass mouse input through to the desktop, even when the capsule is low.
int stripTop=0,paintHeight=0;
int capsulePixels() { return int(compactHeight*scale+0.5f); }
void visibleRect(RECT& rect) {
    if (!compact || !layered) return;
    rect.top+=stripTop;
    rect.bottom=rect.top+capsulePixels();
}
POINT destination={};
bool reposition=false;
struct Sample { int offset; unsigned outer,inner; };
std::vector<Sample> corners;
void clearSurface() {
    if (surface && original) SelectObject(surface,original);
    if (dib) DeleteObject(dib);
    if (surface) DeleteDC(surface);
    original=NULL;
    surface=NULL;
    dib=NULL;
    pixels=NULL;
    corners.clear();
}
void setLayered(HWND hwnd,bool enable) {
    destroy();
    LONG_PTR style=GetWindowLongPtrW(hwnd,GWL_EXSTYLE);
    if (enable) {
        SetWindowRgn(hwnd,NULL,FALSE);
        SetWindowLongPtrW(hwnd,GWL_EXSTYLE,style|WS_EX_LAYERED);
    } else SetWindowLongPtrW(hwnd,GWL_EXSTYLE,style & ~LONG_PTR(WS_EX_LAYERED));
    layered=(GetWindowLongPtrW(hwnd,GWL_EXSTYLE)&WS_EX_LAYERED)!=0;
    if (!layered) {
        reposition=false;
        // Only the opaque fallback needs a physical capsule-sized window.
        if (compact) {
            RECT bounds;
            if (GetWindowRect(hwnd,&bounds))
                SetWindowPos(hwnd,NULL,bounds.left,bounds.top+stripTop,bounds.right-bounds.left,
                    capsulePixels(),SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOOWNERZORDER|SWP_NOSENDCHANGING);
            stripTop=0;
        }
        RECT rect;
        if (GetClientRect(hwnd,&rect)) update(hwnd,rect.right,rect.bottom);
    }
    InvalidateRect(hwnd,NULL,FALSE);
}
void buildMask(int w,int h) {
    const float r=std::min(radius()*scale,h*0.5f);
    const int side=std::min(int(ceilf(r)),h/2);
    const float inner=r-1;
    for (int y=0;y<side;++y) for (int x=0;x<side;++x) {
        unsigned inside=0,fill=0;
        for (int sy=0;sy<8;++sy) for (int sx=0;sx<8;++sx) {
            float dx=std::max(0.0f,r-x-(sx+0.5f)/8);
            float dy=std::max(0.0f,r-y-(sy+0.5f)/8);
            float d=dx*dx+dy*dy;
            if (d<=r*r) ++inside;
            if (d<=inner*inner) ++fill;
        }
        if (fill==64) continue;
        const int offsets[]={y*w+x,y*w+w-1-x,(h-y-1)*w+x,(h-y)*w-1-x};
        for (int k=0;k<4;++k) {
            Sample s={offsets[k],inside,fill};
            corners.push_back(s);
        }
    }
}
bool createSurface(const RECT& rect) {
    int w=rect.right,h=rect.bottom;
    if (w<=0 || h<=0) return false;
    extent.cx=w; extent.cy=h;
    BITMAPINFO info={};
    info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth=w;
    info.bmiHeader.biHeight=-h;
    info.bmiHeader.biPlanes=1;
    info.bmiHeader.biBitCount=32;
    surface=CreateCompatibleDC(NULL);
    if (!surface) return false;
    void* bits=NULL;
    dib=CreateDIBSection(surface,&info,DIB_RGB_COLORS,&bits,NULL,0);
    if (!dib || !bits) { clearSurface(); return false; }
    RECT paint=rect;
    visibleRect(paint);
    if (paint.top<0 || paint.bottom>h) { clearSurface(); return false; }
    paintHeight=paint.bottom-paint.top;
    if (compact) ZeroMemory(bits,size_t(w)*h*sizeof(DWORD));
    pixels=static_cast<DWORD*>(bits)+paint.top*w;
    original=SelectObject(surface,dib);
    ID2D1DCRenderTarget* target=NULL;
    D2D1_RENDER_TARGET_PROPERTIES props=D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (FAILED(factory->CreateDCRenderTarget(&props,&target)) || FAILED(target->BindDC(surface,&paint))) {
        release(target);
        clearSurface();
        return false;
    }
    canvas=target;
    buildMask(w,paintHeight);
    return true;
}
bool present(HWND hwnd) {
    GdiFlush();
    const int w=extent.cx,h=paintHeight;
    const DWORD border=0xFF000000u|ui.border;
    for (int x=0;x<w;++x) pixels[x]=pixels[(h-1)*w+x]=border;
    for (int y=0;y<h;++y) pixels[y*w]=pixels[(y+1)*w-1]=border;
    for (size_t i=0;i<corners.size();++i) {
        const Sample& s=corners[i];
        DWORD bg=pixels[s.offset],result=((255*s.outer+32)/64)<<24;
        for (int shift=0;shift<24;shift+=8) {
            unsigned channel=((bg>>shift)&255)*s.inner+((border>>shift)&255)*(s.outer-s.inner);
            result|=((channel+32)/64)<<shift;
        }
        pixels[s.offset]=result;
    }
    POINT origin={};
    BLENDFUNCTION blend={AC_SRC_OVER,0,255,AC_SRC_ALPHA};
    POINT* move=reposition ? &destination : NULL;
    reposition=false;
    return UpdateLayeredWindow(hwnd,NULL,move,&extent,surface,&origin,0,&blend,ULW_ALPHA)!=FALSE;
}
}
