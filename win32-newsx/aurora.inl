// Keep the startup pixels across render-target changes (capsule and WebView).
namespace sky {
const int w=width/2,h=24;
DWORD pixels[2][w*h];
ID2D1Bitmap* image=NULL;
void clear() { release(image); }
float sample(DWORD& state) {
    state^=state<<13;
    state^=state>>17;
    state^=state<<5;
    return float(state>>8)/16777216.0f;
}
void initialize() {
    LARGE_INTEGER tick={};
    QueryPerformanceCounter(&tick);
    DWORD state=(tick.LowPart^GetCurrentProcessId())|1u;
    std::fill_n(pixels[0],w*h,0xff000000u|dark.background);
    std::fill_n(pixels[1],w*h,0xff000000u|light.background);
    for (int i=0;i<2;++i) {
        float cx=0.28f+i*0.39f+0.12f*sample(state);
        float cy=19+14*sample(state);
        const float span=0.85f;
        float depth=39+18*sample(state);
        float phase=6.283185f*sample(state);
        float frequency=4+5*sample(state);
        float slope=(sample(state)-0.5f)*30;
        const float strength=0.35f;
        for (int x=0;x<w;++x) {
            float u=(x+0.5f)/w;
            float offset=(u-cx)/span;
            if (fabsf(offset)>=1) continue;
            float fade=1-offset*offset;
            float wave=sinf(frequency*u+phase)+0.28f*sinf(16*u-phase);
            float ridge=cy+slope*(u-cx)+depth*0.30f*wave;
            float mix=0.5f+0.5f*sinf(5*u+phase);
            float r=34+mix*(i%2 ? 120 : 45);
            float g=215-101*mix;
            float b=213+41*mix;
            int start=std::max(0,int((ridge-depth)*0.5f));
            int end=std::min(h,int((ridge+depth)*0.5f)+1);
            for (int y=start;y<end;++y) {
                float d=(2*y+1-ridge)/depth;
                float a=strength*fade*fade*(0.72f*expf(-d*d*(d<0 ? 5 : 10))+0.28f*expf(-d*d*115));
                for (int theme=0;theme<2;++theme) {
                    DWORD& p=pixels[theme][y*w+x];
                    float opacity=theme ? a*0.70f : a;
                    float inv=1-opacity;
                    p=0xff000000u | (DWORD(inv*((p>>16)&255)+opacity*r+0.5f)<<16)
                        | (DWORD(inv*((p>>8)&255)+opacity*g+0.5f)<<8)
                        | DWORD(inv*(p&255)+opacity*b+0.5f);
                }
            }
        }
    }
}
// Both themes occupy a single small opaque bitmap. Switching themes selects
// the other source rectangle without regenerating the aurora.
void header() {
    if (!image) {
        D2D1_BITMAP_PROPERTIES props=D2D1::BitmapProperties(
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE));
        if (FAILED(canvas->CreateBitmap(D2D1::SizeU(w,2*h),pixels,w*4,props,&image))) return;
    }
    float top=lightMode ? float(h) : 0.0f;
    canvas->DrawBitmap(image,D2D1::RectF(0,0,float(width),48),1.0f,
        D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,D2D1::RectF(0,top,float(w),top+h));
}
}
