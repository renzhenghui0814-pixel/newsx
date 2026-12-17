// Shared Direct2D outlines in a 20 x 20 coordinate system centered on (0, 0).
// Geometries belong to the factory and survive render-target recreation.
namespace icons {
enum Kind {
    Collapse, Expand, Sun, Moon, Close, Grid, Trend, Flame, Bolt, Compass,
    Add, Globe, Sliders, Refresh, Back, WebBack, Trash, Check, Next, KindCount
};
ID2D1PathGeometry* cache[KindCount]={};

struct Outline {
    ID2D1GeometrySink* sink;
    void begin(float x,float y) {
        sink->BeginFigure(D2D1::Point2F(x,y),D2D1_FIGURE_BEGIN_HOLLOW);
    }
    void line(float x,float y) { sink->AddLine(D2D1::Point2F(x,y)); }
    void curve(float ax,float ay,float bx,float by,float x,float y) {
        sink->AddBezier(D2D1::BezierSegment(D2D1::Point2F(ax,ay),D2D1::Point2F(bx,by),D2D1::Point2F(x,y)));
    }
    void arc(float x,float y,float rx,float ry,bool large=false) {
        sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(x,y),D2D1::SizeF(rx,ry),0,
                     D2D1_SWEEP_DIRECTION_CLOCKWISE,large ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
    }
    void end(bool closed=false) {
        sink->EndFigure(closed ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
    }
    void segment(float x,float y,float u,float v) { begin(x,y); line(u,v); end(); }
    void ellipse(float x,float y,float rx,float ry) {
        begin(x-rx,y); arc(x+rx,y,rx,ry); arc(x-rx,y,rx,ry); end(true);
    }
    void rect(float x,float y,float w,float h,float r) {
        begin(x+r,y); line(x+w-r,y); arc(x+w,y+r,r,r);
        line(x+w,y+h-r); arc(x+w-r,y+h,r,r);
        line(x+r,y+h); arc(x,y+h-r,r,r);
        line(x,y+r); arc(x+r,y,r,r); end(true);
    }
    void build(Kind kind) {
        switch (kind) {
        case Collapse: case Expand:
            rect(-8,-6,16,12,2);
            if (kind==Expand) { segment(-3,0,3,0); segment(0,-3,0,3); }
            else segment(-4,2,4,2);
            break;
        case Sun:
            ellipse(0,0,4,4);
            for (int i=-1;i<=1;++i) for (int j=-1;j<=1;++j) {
                if (!i && !j) continue;
                float k=i && j ? 0.707107f : 1.0f;
                segment(7*k*i,7*k*j,9*k*i,9*k*j);
            }
            break;
        case Moon:
            begin(-2,-8);
            curve(-1,0,3,3,8,2);
            curve(7,6,3,9,-2,8);
            curve(-10,6,-10,-6,-2,-8);
            end(true);
            break;
        case Close:
            segment(-6,-6,6,6); segment(-6,6,6,-6);
            break;
        case Grid:
            for (int i=0;i<4;++i) rect(-8+10.0f*(i%2),-8+10.0f*(i/2),6,6,1.5f);
            break;
        case Trend:
            begin(-8,6); line(-2,0); line(2,3); line(8,-6); end();
            begin(2,-6); line(8,-6); line(8,0); end();
            break;
        case Flame:
            begin(0,-9);
            curve(0,-5,-1,-3,-4,0);
            curve(-5,-1,-5,-3,-5,-4);
            curve(-11,4,-5,9,0,9);
            curve(6,9,9,3,6,-2);
            curve(5,-4,3,-7,0,-9);
            end(true);
            begin(-2,8); curve(-4,5,-1,3,1,1); curve(3,4,4,6,2,8); end();
            break;
        case Bolt:
            begin(2,-9); line(-7,2); line(-1,2); line(-2,9); line(7,-2); line(1,-2); end(true);
            break;
        case Compass:
            ellipse(0,0,8.5f,8.5f);
            begin(4,-4); line(1.5f,1.5f); line(-4,4); line(-1.5f,-1.5f); end(true);
            break;
        case Add:
            segment(-7,0,7,0); segment(0,-7,0,7);
            break;
        case Globe:
            ellipse(0,0,8,8); ellipse(0,0,3.5f,8); segment(-8,0,8,0);
            break;
        case Sliders:
            for (int i=0;i<3;++i) {
                float y=6.0f*(i-1),x=i==1 ? 4.0f : -3.0f;
                segment(-8,y,x-2,y); ellipse(x,y,2,2); segment(x+2,y,8,y);
            }
            break;
        case Refresh:
            begin(7,2); arc(7,-3,7.5f,7.5f,true); end();
            begin(7,-8); line(7,-3); line(2,-3); end();
            break;
        case Back:
            begin(-1,-6); line(-7,0); line(-1,6); end(); segment(-7,0,7,0);
            break;
        case WebBack:
            begin(-2,-8); line(-8,-2); line(-2,4); end();
            begin(-8,-2); line(1,-2); curve(6,-2,8,1,8,7); end();
            break;
        case Trash:
            segment(-8,-5,8,-5);
            begin(-3,-5); line(-3,-8); line(3,-8); line(3,-5); end();
            begin(6,-5); line(5,6); arc(3,8,2,2); line(-3,8); arc(-5,6,2,2); line(-6,-5); end();
            segment(-2,-1,-2,4); segment(2,-1,2,4);
            break;
        case Check:
            begin(-7,0); line(-2,5); line(7,-5); end();
            break;
        case Next:
            begin(-3,-6); line(3,0); line(-3,6); end();
            break;
        default: break;
        }
    }
};

void draw(Kind kind,float x,float y,UINT ink,float size=20) {
    ID2D1PathGeometry*& path=cache[kind];
    if (!path) {
        if (FAILED(factory->CreatePathGeometry(&path))) return;
        Outline outline={};
        if (FAILED(path->Open(&outline.sink))) { release(path); return; }
        outline.build(kind);
        HRESULT hr=outline.sink->Close();
        release(outline.sink);
        if (FAILED(hr)) { release(path); return; }
    }
    D2D1_MATRIX_3X2_F base;
    canvas->GetTransform(&base);
    x=floorf(x*scale+0.5f)/scale;
    y=floorf(y*scale+0.5f)/scale;
    float k=size/20;
    canvas->SetTransform(D2D1::Matrix3x2F::Scale(k,k)*D2D1::Matrix3x2F::Translation(x,y)*base);
    canvas->DrawGeometry(path,color(ink),std::max(1.8f,1.4f/k),roundStroke);
    canvas->SetTransform(base);
}
void button(Kind kind,int id,const Bounds& b,bool selected=false,UINT normal=0) {
    bool over=hover==id;
    bool down=over && pressed==id;
    bool destructive=kind==Trash || kind==Close;
    bool primary=id==AddWatch;
    UINT fill=primary ? ui.accent : selected ? ui.active : ui.control;
    UINT ink=primary ? ui.logo : selected ? ui.accent : normal ? normal : ui.controlInk;
    if (over) {
        fill=destructive ? 0xC5364F : down || primary ? ui.accent : ui.active;
        ink=destructive ? 0xFFFFFF : down || primary ? ui.logo : ui.accent;
    }
    const float inset=down ? 1.0f : 0.0f;
    box(b.x+inset,b.y+inset,b.w-2*inset,b.h-2*inset,9,fill);
    if (over && !destructive && !down)
        box(b.x+0.5f,b.y+0.5f,b.w-1,b.h-1,8.5f,ui.accent,true);
    draw(kind,b.x+b.w/2,b.y+b.h/2,ink,down ? 16.0f : 18.0f);
}
void shutdown() {
    for (int i=0;i<KindCount;++i) release(cache[i]);
}
}