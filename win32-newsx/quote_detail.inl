// Included in main.cpp inside the renderer namespace. All data is a local snapshot.
namespace detailView {
UINT tone(double value,double previous) {
    if (!market::valid(value) || !market::valid(previous) || value==previous) return ui.ink;
    return value>previous ? ui.up : ui.down;
}
void quantity(wchar_t (&out)[48],double value) {
    if (!market::valid(value)) wcscpy_s(out,L"-");
    else if (value>=1e8) swprintf_s(out,L"%.2f亿",value/1e8);
    else if (value>=1e4) swprintf_s(out,L"%.2f万",value/1e4);
    else swprintf_s(out,L"%.0f",value);
}
void summary(const market::Quote& q,const market::Depth& d,bool index) {
    icons::button(icons::Back,BackButton,bounds(BackButton),false,ui.ink);
    badges::draw(q,46,54,26);
    PCWSTR title=q.name[0] ? q.name : market::usStock(q.symbol) ? q.symbol+2 : q.symbol;
    headlines::textBlock(title,Heading,80,57,320,21,ui.ink);
    if (showDeleteWatch()) icons::button(icons::Trash,DeleteWatch,bounds(DeleteWatch));
    market::Formatted f(q);
    UINT c=quoteColor(f);
    label(f.price,Hero,14,100,142,c);
    canvas->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(153,89,232,113),7,7),color(c,lightMode ? 0.09f : 0.14f));
    label(f.percent,Body,153,101,79,c,center);
    if (market::usStock(q.symbol)) {
        wchar_t stamp[64]=L"美元 · 非实时";
        if (q.day) swprintf_s(stamp,L"%02d/%02d · 美元 · 非实时",q.day/100%100,q.day%100);
        label(stamp,Small,246,101,192,ui.muted,right);
        stroke(312,122,312,185,ui.line,1);
        label(L"夜盘",Tiny,326,128,108,ui.muted);
        wchar_t last[48]=L"—",delta[64]=L"—";
        UINT night=ui.muted;
        if (market::valid(d.overnight) && market::valid(q.price) && d.overnightTime>_time64(NULL)-3600) {
            double change=d.overnight-q.price;
            swprintf_s(last,L"%.2f",d.overnight);
            swprintf_s(delta,L"%+.2f  %+.2f%%",change,100*change/q.price);
            night=tone(d.overnight,q.price);
        }
        label(last,Number,326,149,114,night);
        label(delta,Small,326,173,116,night);
    } else label(q.time[0] ? q.time : L"-",Small,331,101,107,ui.muted,right);
    LPCWSTR keys[]={L"今开",L"昨收",L"最高",L"最低",index ? L"振幅" : L"涨停",
                          index ? L"涨跌额" : L"跌停",L"成交额",L"成交量"};
    bool stock=market::usStock(q.symbol);
    double values[]={d.open,q.previous,d.high,d.low,d.upper,d.lower,q.turnover,d.volume};
    for (int i=0;i<8;++i) {
        if (stock && (i==4 || i==5)) continue;
        float x=15+(stock ? 98.0f*std::min(i/2,2) : 106.5f*(i/2)), y=128+35.0f*(i%2);
        wchar_t value[48]=L"-";
        UINT colorValue=tone(values[i],q.previous);
        if (i>=6) {
            quantity(value,values[i]);
            colorValue=ui.ink;
        } else if (index && i==4) {
            if (market::valid(d.high) && market::valid(d.low) && q.previous>=0.000001)
                swprintf_s(value,L"%.2f%%",100*(d.high-d.low)/q.previous);
            colorValue=ui.ink;
        } else if (index && i==5) {
            if (q.price && q.previous) swprintf_s(value,L"%+.2f",q.price-q.previous);
            colorValue=c;
        } else if (market::valid(values[i])) swprintf_s(value,L"%.*f",market::precision(q.symbol),values[i]);
        label(keys[i],Tiny,x,y,91,ui.muted);
        label(value,Label,x,y+15,91,colorValue);
    }
}
void book(const market::Depth& d,int digits) {
    label(L"五档量价",Label,15,chartEnd()+18,92,ui.ink);
    label(L"价格",Tiny,162,chartEnd()+18,90,ui.muted,right);
    label(L"委托量",Tiny,335,chartEnd()+18,100,ui.muted,right);
    double maxSize=1;
    for (int i=0;i<5;++i) {
        if (market::valid(d.asks[i].size)) maxSize=std::max(maxSize,d.asks[i].size);
        if (market::valid(d.bids[i].size)) maxSize=std::max(maxSize,d.bids[i].size);
    }
    for (int i=0;i<10;++i) {
        bool sell=i<5;
        int level=sell ? 4-i : i-5;
        const market::Level& row=sell ? d.asks[level] : d.bids[level];
        float y=chartEnd()+36+19.5f*i+(sell ? 0 : 3);
        UINT c=sell ? ui.down : ui.up;
        bool over=tracking && pointerX>=12 && pointerX<442 && fabs(pointerY-y)<10;
        box(12,y-9.5f,430,19,4,over ? ui.highlight : ui.panel);
        if (market::valid(row.size) && market::valid(row.price)) {
            float w=float(430*row.size/maxSize);
            canvas->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(12,y-9.5f,12+w,y+9.5f),4,4),
                                         color(c,over ? 0.32f : 0.18f));
        }
        wchar_t name[8],price[48]=L"-",size[48]=L"-";
        swprintf_s(name,L"%s%d",sell ? L"卖" : L"买",level+1);
        if (market::valid(row.price)) {
            swprintf_s(price,L"%.*f",digits,row.price);
            quantity(size,row.size);
        }
        label(name,Small,19,y,45,ui.muted);
        label(price,Small,131,y,121,c,right);
        label(size,Small,321,y,114,ui.ink,right);
    }
}

// Hit-test the last painted proportions without taking the market mutex on mouse moves.
struct BreadthLayout {
    int owner;
    float edges[4];
    int target;
    float start[3],weight[3];
    DWORD since;
    void reset() {
        owner=target=-1;
        since=0;
        for (int i=0;i<3;++i) start[i]=weight[i]=0;
    }
    void animate(HWND hwnd,int next) {
        DWORD now=GetTickCount();
        if (target!=next) {
            // Start from the displayed weights, even when crossing several
            // segments before the previous transition has finished.
            for (int i=0;i<3;++i) start[i]=weight[i];
            target=next;
            since=now;
        }
        float t=std::min(1.f,(now-since)/160.f);
        if (t<1.f && !SetTimer(hwnd,BreadthFrame,16,NULL)) t=1.f;
        float ease=t*t*(3.f-2.f*t);
        for (int i=0;i<3;++i)
            weight[i]=start[i]*(1.f-ease)+(i==target ? ease : 0.f);
    }
    int hit(float x,float y) const {
        if (detail!=owner || x<23 || x>=431) return -1;
        float local=y-(chartEnd()+18);
        // Equal-width legend targets keep even a very small flat segment accessible.
        if (local>=53 && local<79) return int((x-23)/136);
        if (local>=29 && local<50)
            for (int i=0;i<3;++i) if (x<edges[i+1]) return i;
        return -1;
    }
};
BreadthLayout breadthLayout={-1,{},-1,{},{},0};
void breadthBar(HWND hwnd,const market::Breadth& b,bool draggingChart) {
    const float y=chartEnd()+18;
    int total=b.up+b.flat+b.down;
    bool available=(b.state==market::Ready || b.state==market::Cached) && total>0;
    box(14,y-6,426,96,12,ui.panel);
    box(14,y-6,426,96,12,ui.line,true);
    label(L"涨跌分布",Heading,23,y+14,130,ui.ink);
    wchar_t status[64];
    if (available)
        swprintf_s(status,L"%02d/%02d  ·  共 %d 家%s",b.day/100%100,b.day%100,total,
            b.state==market::Cached || client.state()==market::Stopped ? L"  缓存" : L"");
    else wcscpy_s(status,b.state==market::Loading && client.state()!=market::Stopped ?
                  L"正在获取家数…" : L"暂无当日家数");
    label(status,Small,201,y+14,230,ui.muted,right);
    const int counts[]={b.up,b.flat,b.down};
    const UINT colors[]={ui.up,ui.muted,ui.down};
    const LPCWSTR titles[]={L"上涨",L"平盘",L"下跌"};
    if (!available) breadthLayout.reset();
    else breadthLayout.owner=detail;
    float* edges=breadthLayout.edges;
    if (available) {
        edges[0]=23;
        edges[1]=23+408.f*b.up/total;
        edges[2]=23+408.f*(b.up+b.flat)/total;
        edges[3]=431;
    } else box(23,y+35,408,9,4.5f,ui.line);
    int active=tracking && !draggingChart && !removal::active()
        ? breadthLayout.hit(pointerX,pointerY) : -1;
    if (available) breadthLayout.animate(hwnd,active);
    const float* weight=breadthLayout.weight;
    float emphasis=weight[0]+weight[1]+weight[2];
    // Show only the dominant caption so the numbers never overlap.
    int caption=int(std::max_element(weight,weight+3)-weight);
    float opacity=2.f*weight[caption]-emphasis;
    if (opacity>0.f) {
        wchar_t pct[40];
        swprintf_s(pct,L"%s %.2f%%",titles[caption],100.0*counts[caption]/total);
        label(pct,Label,95,y+14,106,colors[caption],DWRITE_TEXT_ALIGNMENT_LEADING,opacity);
    }
    for (int i=0;i<3;++i) {
        if (available && counts[i]) {
            float w=edges[i+1]-edges[i];
            float gap=std::min(1.5f,w*0.15f);
            float lift=2.5f*weight[i];
            float radius=std::min(3.0f,(w-gap)/2);
            D2D1_RECT_F rect=D2D1::RectF(edges[i]+gap/2,y+35-lift,edges[i+1]-gap/2,y+44+lift);
            canvas->FillRoundedRectangle(D2D1::RoundedRect(rect,radius,radius),
                color(colors[i],1.f-0.62f*(emphasis-weight[i])));
        }
        wchar_t text[40];
        if (available) swprintf_s(text,L"%s %d 家",titles[i],counts[i]);
        else swprintf_s(text,L"%s —",titles[i]);
        DWRITE_TEXT_ALIGNMENT align=i==0 ? DWRITE_TEXT_ALIGNMENT_LEADING : i==1 ? center : right;
        float x=23+136.f*i;
        if (weight[i]<1.f) label(text,Body,x,y+65,136,colors[i],align,1.f-weight[i]);
        if (weight[i]>0.f) label(text,Heading,x,y+65,136,colors[i],align,weight[i]);
    }
}
void fillSeries(const D2D1_POINT_2F* points,int count,float top,float bottom,UINT tint) {
    if (count<2) return;
    ID2D1PathGeometry* area=NULL;
    ID2D1GeometrySink* sink=NULL;
    ID2D1GradientStopCollection* stops=NULL;
    ID2D1LinearGradientBrush* gradient=NULL;
    const D2D1_GRADIENT_STOP colors[]={
        {0,D2D1::ColorF(tint,0.40f)},{1,D2D1::ColorF(tint,0.08f)}
    };
    if (SUCCEEDED(factory->CreatePathGeometry(&area)) && SUCCEEDED(area->Open(&sink))) {
        sink->BeginFigure(D2D1::Point2F(points[0].x,bottom),D2D1_FIGURE_BEGIN_FILLED);
        sink->AddLines(points,count);
        sink->AddLine(D2D1::Point2F(points[count-1].x,bottom));
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        if (SUCCEEDED(sink->Close()) && SUCCEEDED(canvas->CreateGradientStopCollection(colors,2,&stops)) &&
            SUCCEEDED(canvas->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(
                D2D1::Point2F(0,top),D2D1::Point2F(0,bottom)),stops,&gradient)))
            canvas->FillGeometry(area,gradient);
    }
    release(gradient);
    release(stops);
    release(sink);
    release(area);
}
const float plotLeft=16,plotRight=438,plotWidth=plotRight-plotLeft;
void axisLabel(LPCWSTR text,float y,UINT ink,bool trailing=false) {
    IDWriteTextLayout* layout=NULL;
    fonts[Tiny]->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    if (FAILED(writeFactory->CreateTextLayout(text,UINT32(wcslen(text)),fonts[Tiny],120,24,&layout))) return;
    DWRITE_TEXT_METRICS metrics={};
    if (SUCCEEDED(layout->GetMetrics(&metrics))) {
        float x=trailing ? plotRight-4-metrics.width : plotLeft+4;
        canvas->FillRoundedRectangle(D2D1::RoundedRect(
            D2D1::RectF(x-3,y-7,x+metrics.width+3,y+7),3,3),color(ui.background,0.82f));
        canvas->DrawTextLayout(D2D1::Point2F(x,y-12),layout,color(ink));
    }
    release(layout);
}
void timeLabel(LPCWSTR text,int position,float y) {
    label(text,Tiny,plotLeft+4,y,plotWidth-8,ui.muted,
          position==0 ? DWRITE_TEXT_ALIGNMENT_LEADING : position==1 ? center : right);
}
#include "candles.inl"
void chart(const market::Quote& q,const market::Intraday& data) {
    const float top=chartTop()+61, bottom=plotBottom();
    const float end=chartEnd();
    const float left=plotLeft,rightEdge=plotRight,step=plotWidth/(market::slots(q.symbol)-1);
    box(14,chartTop(),426,end-chartTop(),12,ui.panel);
    box(14,chartTop()+40,426,end-chartTop()-40,12,ui.background);
    box(14,chartTop()+40,426,12,0,ui.background);
    box(14,chartTop(),426,end-chartTop(),12,ui.line,true);
    tabs();
    if (period!=market::Minute) { candles(q); return; }
    bool matches=!wcscmp(data.symbol,q.symbol);
    bool stopped=client.state()==market::Stopped || (!matches && client.state()==market::StartError);
    if (!matches || data.state==market::Loading || data.state==market::Unavailable) {
        label(stopped ? L"行情服务已退出" : matches && data.state==market::Unavailable ?
            L"暂无当日分时" : L"正在加载分时…",Label,15,(top+end)/2,424,ui.muted,center);
        return;
    }
    int last=-1;
    double base=market::usStock(q.symbol) && market::valid(data.previous) ? data.previous : intradayClose(q,data);
    bool us=market::american(q.symbol);
    bool intervals=market::usIndex(q.symbol);
    double maxVolume=1;
    for (int i=0;i<market::Minutes;++i) {
        if (!market::valid(data.prices[i])) continue;
        if (!market::valid(base)) base=data.prices[i];
        last=i;
        if (!intervals || i<market::UsIntervals) maxVolume=std::max(maxVolume,data.volumes[i]);
    }
    if (last<0 || base<0.000001) return;
    int digits=market::precision(q.symbol);
    double range=std::max(base*0.002,digits==3 ? 0.002 : 0.02);
    for (int i=0;i<=last;++i)
        if (data.prices[i]) range=std::max(range,1.06*fabs(data.prices[i]-base));
    const float middle=(top+bottom)/2,half=(bottom-top)/2;
    for (int j=-2;j<=2;++j) {
        float y=middle-half*j/2;
        for (float x=left;x<rightEdge;x+=5)
            stroke(x,y,std::min(x+3,rightEdge),y,j ? ui.line : ui.muted,0.9f);
    }
    float volBase=end-23,volHeight=volBase-bottom-9;
    stroke(left,bottom+5,rightEdge,bottom+5,ui.line,1);
    if (!us && !market::cross(detail)) stroke(left+step*120.5f,top,left+step*120.5f,volBase,ui.line,0.8f);
    int start=market::clockMinute(q.symbol,0,data.day);
    int finish=market::clockMinute(q.symbol,market::slots(q.symbol)-1,data.day);
    wchar_t openLabel[16],closeLabel[16];
    swprintf_s(openLabel,L"%02d:%02d",start/60,start%60);
    swprintf_s(closeLabel,L"%s%02d:%02d",us ? L"次日 " : L"",finish/60,finish%60);
    UINT c=tone(market::valid(q.price) ? q.price : data.prices[last],base);
    if (c==ui.ink) c=ui.accent;
    D2D1_POINT_2F points[market::Minutes];
    int count=0;
    int prior=-1,nearest=-1;
    float distance=1000;
    for (int i=0;i<=last;++i) {
        double price=data.prices[i];
        if (!price) continue;
        float x=left+step*i,y=middle-float((price-base)/range)*half;
        points[count++]=D2D1::Point2F(x,y);
        if (data.volumes[i]>0 && (!intervals || i<market::UsIntervals)) {
            float vx=intervals ? x+step*0.5f : x;
            float ratio=float(data.volumes[i]/maxVolume);
            float h=std::max(1.0f,volHeight*ratio);
            float a=roundf((vx-step/2)*scale),z=roundf((vx+step/2)*scale);
            if (z-a>=3) --z;
            float l=std::max(left-1,a/scale),r=std::min(rightEdge+1,std::max(a+1,z)/scale);
            if (r>l) canvas->FillRectangle(D2D1::RectF(l,volBase-h,r,volBase),
                color(tone(price,prior<0 ? base : data.prices[prior])));
        }
        if (fabsf(x-pointerX)<distance) { nearest=i; distance=fabsf(x-pointerX); }
        prior=i;
    }
    fillSeries(points,count,top,bottom,c);
    for (int i=1;i<count;++i) canvas->DrawLine(points[i-1],points[i],color(c),1.3f);
    canvas->FillEllipse(D2D1::Ellipse(points[count-1],2,2),color(c));
    for (int j=-2;j<=2;++j) {
        float y=middle-half*j/2;
        double offset=range*j/2;
        wchar_t price[48],pct[64];
        swprintf_s(price,L"%.*f",digits,base+offset);
        swprintf_s(pct,L"%+.2f%%",100*offset/base);
        UINT ink=j>0 ? ui.up : j<0 ? ui.down : ui.muted;
        axisLabel(price,y,ui.muted,true);
        axisLabel(pct,y,ink);
    }
    wchar_t caption[128];
    if (tracking && pointerY>=top-4 && pointerY<=volBase && distance<=6 && nearest>=0) {
        float x=left+step*nearest,y=middle-float((data.prices[nearest]-base)/range)*half;
        stroke(x,top,x,volBase,ui.muted,0.8f);
        stroke(left,y,rightEdge,y,ui.muted,0.8f);
        canvas->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x,y),3,3),color(c));
        int mins=market::clockMinute(q.symbol,nearest,data.day);
        wchar_t volume[48];
        // Only indices use the closing price as a boundary without a separate bar.
        int bar=intervals ? std::min(nearest,market::UsIntervals-1) : nearest;
        quantity(volume,data.volumes[bar]);
        const double delta=data.prices[nearest]-base;
        swprintf_s(caption,L"%s%02d:%02d  %.*f  %+.*f  %+.2f%%  量 %s",
            us && mins<start ? L"次日 " : L"",mins/60,mins%60,digits,
            data.prices[nearest],digits,delta,100*delta/base,volume);
        box(18,end-22,418,20,4,ui.active);
        label(caption,Small,18,end-12,418,ui.ink,center);
    } else {
        timeLabel(openLabel,0,end-12);
        timeLabel(detail==market::Gold ? L"夜盘 / 日盘" : us ? L"北京时间" : L"11:30 / 13:00",1,end-12);
        timeLabel(closeLabel,2,end-12);
        if (stopped || data.state==market::Cached || data.saveFailed)
            label(data.saveFailed ? L"保存失败" : L"缓存",Tiny,348,chartTop()+20,81,ui.muted,right);
    }
}
}
void drawDetail(HWND hwnd) {
    market::Depth depth={};
    market::Quote q=client.quote(detail,&depth);
    bool stock=market::usStock(q.symbol);
    bool index=market::isIndex(q.symbol) || market::cross(detail) || stock;
    static const market::Intraday empty={};
    const market::Intraday& data=detailView::period==market::Minute || (stock && !market::valid(q.price))
        ? client.minute(detail) : empty;
    if (stock && !market::valid(q.price) && (data.state==market::Ready || data.state==market::Cached)) {
        q.previous=data.previous;
        q.day=data.day;
        for (int i=market::UsIntervals;i>=0;--i) {
            if (!market::valid(data.prices[i])) continue;
            q.price=data.prices[i];
            break;
        }
    }
    detailView::summary(q,depth,index);
    detailView::chart(q,data);
    if (market::cross(detail) || stock) return;
    if (index) detailView::breadthBar(hwnd,client.breadth(detail),detailView::dragging);
    if (!index) detailView::book(depth,market::precision(q.symbol));
}
