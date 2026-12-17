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
    if (q.name[0]) {
        IDWriteTextLayout* layout=NULL;
        DWRITE_TEXT_METRICS metrics={};
        float widthName=178;
        if (SUCCEEDED(writeFactory->CreateTextLayout(q.name,UINT32(wcslen(q.name)),fonts[Heading],512,24,&layout))) {
            if (SUCCEEDED(layout->GetMetrics(&metrics))) widthName=std::min(widthName,metrics.width+2);
            layout->Release();
        }
        label(q.name,Heading,46,67,widthName,ui.ink);
        label(detail==market::Gold ? L"Au99.99 元/克" : q.symbol,Label,54+widthName,67,112,ui.muted);
    } else label(q.symbol,Heading,46,67,180,ui.ink);
    if (showDeleteWatch()) icons::button(icons::Trash,DeleteWatch,bounds(DeleteWatch));
    market::Formatted f(q);
    UINT c=quoteColor(f);
    label(f.price,Hero,14,100,142,c);
    canvas->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(153,89,232,113),7,7),color(c,lightMode ? 0.09f : 0.14f));
    label(f.percent,Body,153,101,79,c,center);
    label(q.time[0] ? q.time : L"-",Small,270,101,107,ui.muted,right);
    const LPCWSTR keys[]={L"今开",L"昨收",L"最高",L"最低",index ? L"振幅" : L"涨停",
                          index ? L"涨跌额" : L"跌停",L"成交额",L"成交量"};
    double values[]={d.open,q.previous,d.high,d.low,d.upper,d.lower,q.turnover,d.volume};
    for (int i=0;i<8;++i) {
        float x=15+92.0f*(i/2), y=128+35.0f*(i%2);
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
        label(keys[i],Tiny,x,y,74,ui.muted);
        label(value,Label,x,y+15,75,colorValue);
    }
}
void book(const market::Depth& d,int digits) {
    label(L"五档量价",Label,15,chartEnd()+18,92,ui.ink);
    label(L"价格",Tiny,131,chartEnd()+18,90,ui.muted,right);
    label(L"委托量",Tiny,273,chartEnd()+18,100,ui.muted,right);
    double maxSize=1;
    for (int i=0;i<5;++i) {
        if (market::valid(d.asks[i].size)) maxSize=std::max(maxSize,d.asks[i].size);
        if (market::valid(d.bids[i].size)) maxSize=std::max(maxSize,d.bids[i].size);
    }
    for (int i=0;i<10;++i) {
        bool sell=i<5;
        int level=sell ? 4-i : i-5;
        const market::Level& row=sell ? d.asks[level] : d.bids[level];
        float y=chartEnd()+38+21.0f*i+(sell ? 0 : 3);
        UINT c=sell ? ui.down : ui.up;
        bool over=tracking && pointerX>=12 && pointerX<380 && fabs(pointerY-y)<10;
        box(12,y-9.5f,368,19,4,over ? ui.highlight : ui.panel);
        if (market::valid(row.size) && market::valid(row.price)) {
            float w=float(368*row.size/maxSize);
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
        label(price,Small,100,y,121,c,right);
        label(size,Small,259,y,114,ui.ink,right);
    }
}

void breadthBar(const market::Breadth& b) {
    const float y=chartEnd()+18;
    int total=b.up+b.flat+b.down;
    bool available=(b.state==market::Ready || b.state==market::Cached) && total>0;
    box(10,y-6,372,96,12,ui.panel);
    box(10,y-6,372,96,12,ui.line,true);
    label(L"涨跌分布",Heading,23,y+14,130,ui.ink);
    wchar_t status[64];
    if (available)
        swprintf_s(status,L"%02d/%02d  ·  共 %d 家%s",b.day/100%100,b.day%100,total,
            b.state==market::Cached || client.state()==market::Stopped ? L"  缓存" : L"");
    else wcscpy_s(status,b.state==market::Loading && client.state()!=market::Stopped ?
                  L"正在获取家数…" : L"暂无当日家数");
    label(status,Small,139,y+14,230,ui.muted,right);
    const int counts[]={b.up,b.flat,b.down};
    const UINT colors[]={ui.up,ui.muted,ui.down};
    const LPCWSTR titles[]={L"上涨",L"平盘",L"下跌"};
    float x=23;
    if (!available) box(x,y+35,346,9,4.5f,ui.line);
    for (int i=0;i<3;++i) {
        if (available && counts[i]) {
            float w=346.0f*counts[i]/total;
            float gap=std::min(1.5f,w*0.15f);
            box(x+gap/2,y+35,w-gap,9,std::min(3.0f,(w-gap)/2),colors[i]);
            x+=w;
        }
        wchar_t text[40];
        if (available) swprintf_s(text,L"%s %d 家",titles[i],counts[i]);
        else swprintf_s(text,L"%s —",titles[i]);
        label(text,Body,23+115.33f*i,y+65,115.33f,colors[i],i==0 ? DWRITE_TEXT_ALIGNMENT_LEADING : i==1 ? center : right);
    }
}
void fillSeries(const D2D1_POINT_2F* points,int count,float top,float bottom,UINT tint) {
    if (count<2) return;
    ID2D1PathGeometry* area=NULL;
    ID2D1GeometrySink* sink=NULL;
    ID2D1GradientStopCollection* stops=NULL;
    ID2D1LinearGradientBrush* gradient=NULL;
    const D2D1_GRADIENT_STOP colors[]={
        {0,D2D1::ColorF(tint,0.22f)},{1,D2D1::ColorF(tint,0.01f)}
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
#include "candles.inl"
void chart(const market::Quote& q) {
    const float top=235, bottom=plotBottom();
    const float end=chartEnd();
    const float left=67,rightEdge=330,step=(rightEdge-left)/(market::slots(q.symbol)-1);
    box(10,194,372,end-194,12,ui.panel);
    box(10,194,372,end-194,12,ui.line,true);
    tabs();
    if (period!=market::Minute) { candles(q); return; }
    const market::Intraday& data=client.minute(detail);
    bool matches=!wcscmp(data.symbol,q.symbol);
    bool stopped=client.state()==market::Stopped || (!matches && client.state()==market::StartError);
    if (!matches || data.state==market::Loading || data.state==market::Unavailable) {
        label(stopped ? L"行情服务已退出" : matches && data.state==market::Unavailable ?
            L"暂无当日分时" : L"正在加载分时…",Label,15,(top+end)/2,362,ui.muted,center);
        return;
    }
    int last=-1;
    double base=intradayClose(q,data);
    bool us=market::american(q.symbol);
    double maxVolume=1;
    for (int i=0;i<market::Minutes;++i) {
        if (!market::valid(data.prices[i])) continue;
        if (!market::valid(base)) base=data.prices[i];
        last=i;
        if (!us || i<market::UsIntervals) maxVolume=std::max(maxVolume,data.volumes[i]);
    }
    if (last<0 || base<0.000001) return;
    int digits=market::precision(q.symbol);
    double range=std::max(base*0.002,digits==3 ? 0.002 : 0.02);
    for (int i=0;i<=last;++i)
        if (data.prices[i]) range=std::max(range,1.06*fabs(data.prices[i]-base));
    const float middle=(top+bottom)/2,half=(bottom-top)/2;
    for (int j=-2;j<=2;++j) {
        float y=middle-half*j/2;
        double offset=range*j/2;
        wchar_t price[48],pct[64];
        swprintf_s(price,L"%.*f",digits,base+offset);
        swprintf_s(pct,L"%+.2f%%",100*offset/base);
        UINT c=j>0 ? ui.up : j<0 ? ui.down : ui.muted;
        label(price,Tiny,12,y,51,c,right);
        label(pct,Tiny,334,y,46,c);
        if (j) stroke(left,y,rightEdge,y,ui.line,0.8f);
        else for (float x=left;x<rightEdge;x+=5) stroke(x,y,x+2,y,ui.muted,0.8f);
    }
    float volBase=end-23,volHeight=volBase-bottom-9;
    stroke(left,bottom+5,rightEdge,bottom+5,ui.line,1);
    if (!market::cross(detail)) stroke(left+step*120.5f,top,left+step*120.5f,volBase,ui.line,0.8f);
    label(L"成交量",Tiny,16,volBase-volHeight/2,46,ui.muted,right);
    int start=market::clockMinute(q.symbol,0,data.day);
    int finish=market::clockMinute(q.symbol,market::slots(q.symbol)-1,data.day);
    wchar_t openLabel[16],closeLabel[16];
    swprintf_s(openLabel,L"%02d:%02d",start/60,start%60);
    swprintf_s(closeLabel,L"%s%02d:%02d",us ? L"次日 " : L"",finish/60,finish%60);
    label(openLabel,Tiny,left-22,end-12,44,ui.muted,center);
    label(detail==market::Gold ? L"夜盘 / 日盘" : us ? L"北京时间" : L"11:30 / 13:00",Tiny,151,end-12,94,ui.muted,center);
    label(closeLabel,Tiny,rightEdge-36,end-12,72,ui.muted,center);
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
        if (data.volumes[i]>0 && (!us || i<market::UsIntervals)) {
            float vx=us ? x+step*0.5f : x;
            stroke(vx,volBase,vx,volBase-std::max(1.0f,volHeight*float(data.volumes[i]/maxVolume)),
                   tone(price,prior<0 ? base : data.prices[prior]),0.8f);
        }
        if (fabsf(x-pointerX)<distance) { nearest=i; distance=fabsf(x-pointerX); }
        prior=i;
    }
    fillSeries(points,count,top,bottom,c);
    for (int i=1;i<count;++i) canvas->DrawLine(points[i-1],points[i],color(c),1.3f);
    canvas->FillEllipse(D2D1::Ellipse(points[count-1],2,2),color(c));
    wchar_t caption[128];
    if (tracking && pointerY>=top-4 && pointerY<=volBase && distance<=6 && nearest>=0) {
        float x=left+step*nearest,y=middle-float((data.prices[nearest]-base)/range)*half;
        stroke(x,top,x,volBase,ui.muted,0.8f);
        stroke(left,y,rightEdge,y,ui.muted,0.8f);
        canvas->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x,y),3,3),color(c));
        int mins=market::clockMinute(q.symbol,nearest,data.day);
        wchar_t volume[48];
        // The closing price is the right boundary of the final interval.
        int bar=us ? std::min(nearest,market::UsIntervals-1) : nearest;
        quantity(volume,data.volumes[bar]);
        const double delta=data.prices[nearest]-base;
        swprintf_s(caption,L"%s%02d:%02d  %.*f  %+.*f  %+.2f%%  量 %s",
            us && mins<start ? L"次日 " : L"",mins/60,mins%60,digits,
            data.prices[nearest],digits,delta,100*delta/base,volume);
        box(18,end-22,356,20,4,ui.active);
        label(caption,Small,18,end-12,356,ui.ink,center);
    } else if (stopped || data.state==market::Cached || data.saveFailed)
        label(data.saveFailed ? L"保存失败" : L"缓存",Tiny,185,213,189,ui.muted,right);
}
}
void drawDetail() {
    market::Depth depth={};
    market::Quote q=client.quote(detail,&depth);
    bool index=market::isIndex(q.symbol) || market::cross(detail);
    detailView::summary(q,depth,index);
    detailView::chart(q);
    if (market::cross(detail)) return;
    if (index) detailView::breadthBar(client.breadth(detail));
    if (!index) detailView::book(depth,market::precision(q.symbol));
}
