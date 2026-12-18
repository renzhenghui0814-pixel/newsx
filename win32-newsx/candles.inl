// Included in detailView. Keep a separate window for each period of this symbol.
struct Window {
    int span,offset;
    Window() : span(65),offset(0) {}
};
Window windows[4];
market::Period period=market::Minute;
int focusBar=-1,dragOffset=0;
float dragX=0;
bool dragging=false;
void resetChart() {
    for (int i=0;i<4;++i) windows[i]=Window();
    period=market::Minute;
    focusBar=-1;
    dragging=false;
}
void changePeriod(market::Period next) {
    if (period==next) return;
    period=next;
    focusBar=-1;
    client.select(detail,period);
}
void tabs() {
    const wchar_t* names[]={L"分时",L"日K",L"周K",L"月K"};
    for (int i=0;i<4;++i) {
        Bounds b=bounds(PeriodBase+i);
        bool over=hover==PeriodBase+i;
        if (over) box(b.x,b.y,b.w,b.h,7,ui.highlight);
        if (i==period) box(b.x+9,b.y+b.h, b.w-18,2,1,ui.accent);
        label(names[i],Label,b.x,b.y+13,b.w,i==period || over ? ui.accent : ui.controlInk,center);
    }
}
bool hasBars() {
    return !compact && detail>=0 && period!=market::Minute && client.history().id==detail &&
        client.barCount(period)>0;
}
bool inPlot(float x,float y) {
    return hasBars() && x>=plotLeft && x<=plotRight && y>=chartTop()+60 &&
        y<=chartEnd()-20;
}
int clampInt(int v,int lo,int hi) { return std::max(lo,std::min(v,hi)); }
int count() { return client.barCount(period); }
void pan(int offset) {
    Window& w=windows[period];
    w.offset=clampInt(offset,0,count()-w.span);
}
void zoom(bool closer,float x) {
    Window& w=windows[period];
    int old=w.span;
    int anchor=clampInt(int((plotRight-x)*old/plotWidth),0,old);
    w.span=clampInt(int(old*(closer ? 0.8 : 1.25)+0.5),10,std::min(240,std::max(65,count())));
    pan(w.offset+anchor-anchor*w.span/old);
    focusBar=-1;
}
void drag(float x) {
    if (!dragging || !hasBars()) return;
    pan(dragOffset+int((x-dragX)*windows[period].span/plotWidth));
}
bool key(WPARAM k) {
    if (!hasBars()) return false;
    Window& w=windows[period];
    if (k==VK_ADD || k==VK_OEM_PLUS || k==VK_SUBTRACT || k==VK_OEM_MINUS) {
        zoom(k==VK_ADD || k==VK_OEM_PLUS,plotRight);
        return true;
    }
    int i=focusBar<0 ? count()-1-w.offset : focusBar;
    if (k==VK_HOME) i=0;
    else if (k==VK_END) i=count()-1;
    else if (k==VK_LEFT) --i;
    else if (k==VK_RIGHT) ++i;
    else return false;
    focusBar=clampInt(i,0,count()-1);
    if (focusBar<count()-w.offset-w.span) pan(count()-w.span-focusBar);
    if (focusBar>=count()-w.offset) pan(count()-1-focusBar);
    return true;
}
double average(const market::BarWindow& bars,int end,int n) {
    if (end+1<n) return 0;
    double sum=0;
    for (int i=end-n+1;i<=end;++i) sum+=bars[i].close;
    return sum/n;
}
void tooltip(const market::Bar& b,double previous,float x,float y,int digits,const double* ma,const UINT* colors) {
    const float w=192,h=210;
    float left=x+14+w<=plotRight ? x+14 : x-14-w;
    left=std::max(plotLeft+2,std::min(left,plotRight-w-2));
    float top=y+14+h<=chartEnd() ? y+14 : y-14-h;
    top=std::max(chartTop()+42,std::min(top,chartEnd()-h-3));
    // Outline the glyphs only, leaving the plot visible through the tooltip.
    const auto caption=[&](PCWSTR text,Font font,float tx,float ty,float span,UINT ink,DWRITE_TEXT_ALIGNMENT align) {
        float p=1/scale;
        label(text,font,tx-p,ty,span,ui.background,align);
        label(text,font,tx+p,ty,span,ui.background,align);
        label(text,font,tx,ty-p,span,ui.background,align);
        label(text,font,tx,ty+p,span,ui.background,align);
        label(text,font,tx,ty,span,ink,align);
    };
    box(left,top,w,h,10,ui.border,true);
    stroke(left+12,top+29,left+w-12,top+29,ui.line,1);
    wchar_t date[24];
    swprintf_s(date,L"%04d-%02d-%02d",b.day/10000,b.day/100%100,b.day%100);
    caption(date,Heading,left+12,top+15,w-24,ui.ink,DWRITE_TEXT_ALIGNMENT_LEADING);
    const LPCWSTR keys[]={L"开盘",L"最高",L"最低",L"收盘",L"涨跌幅",L"成交量",L"成交额",L"MA5",L"MA10",L"MA30"};
    const double values[]={b.open,b.high,b.low,b.close};
    for (int i=0;i<10;++i) {
        wchar_t value[48]=L"—";
        UINT ink=ui.ink;
        if (i<4) {
            swprintf_s(value,L"%.*f",digits,values[i]);
            ink=tone(values[i],previous);
        } else if (i==4) {
            if (market::valid(previous)) swprintf_s(value,L"%+.2f%%",100*(b.close-previous)/previous);
            ink=tone(b.close,previous);
        } else if (i<7) quantity(value,i==5 ? b.volume : b.amount);
        else {
            if (ma[i-7]) swprintf_s(value,L"%.*f",digits+1,ma[i-7]);
            ink=colors[i-7];
        }
        float row=top+41+17.3f*i;
        caption(keys[i],Small,left+12,row,52,ui.muted,DWRITE_TEXT_ALIGNMENT_LEADING);
        caption(value,Label,left+64,row,w-76,ink,right);
    }
}
void candles(const market::Quote& q) {
    const market::HistoryInfo& h=client.history();
    float top=chartTop()+67,bottom=plotBottom(),end=chartEnd();
    bool stopped=client.state()==market::Stopped;
    if (!hasBars()) {
        bool empty=h.id==detail && h.state==market::Unavailable;
        label(stopped ? L"行情服务已退出" : empty ? L"暂无 K 线数据" : L"正在加载 K 线…",
              Label,15,(top+end)/2,424,ui.muted,center);
        return;
    }
    if (stopped || h.state==market::Cached || h.saveFailed)
        label(h.saveFailed ? L"保存失败" : L"缓存",Tiny,245,chartTop()+20,184,ui.muted,right);
    market::BarWindow bars;
    Window& w=windows[period];
    pan(w.offset);
    int last=count()-1-w.offset,first=std::max(0,last-w.span+1);
    if (!client.readBars(period,first,last,bars)) {
        label(L"读取 K 线缓存失败",Label,15,(top+end)/2,424,ui.muted,center);
        return;
    }
    int digits=market::precision(q.symbol);
    float step=plotWidth/w.span,start=plotLeft+step*0.5f;
    float widthBody=std::max(1.0f/scale,step-1.0f/scale);
    const int lengths[]={5,10,30};
    const UINT colors[]={lightMode ? 0x995A00u : 0xF6C36Au,ui.accent,lightMode ? 0x8140AEu : 0xCB97FFu};
    double low=bars[first].low,high=bars[first].high,vol=1;
    double ma[240][3];
    for (int i=first;i<=last;++i) {
        low=std::min(low,bars[i].low);
        high=std::max(high,bars[i].high);
        vol=std::max(vol,bars[i].volume);
        for (int j=0;j<3;++j) {
            double value=ma[i-first][j]=average(bars,i,lengths[j]);
            if (value) { low=std::min(low,value); high=std::max(high,value); }
        }
    }
    double pad=std::max((high-low)*0.08,high*0.0005);
    high+=pad; low-=pad;
    const auto yOf=[=](double value)->float { return bottom-float((value-low)/(high-low))*(bottom-top); };
    for (int i=0;i<=4;++i) {
        double value=high-(high-low)*i/4;
        stroke(plotLeft,yOf(value),plotRight,yOf(value),ui.line,0.8f);
    }
    float base=end-23;
    stroke(plotLeft,bottom+4,plotRight,bottom+4,ui.line,1);
    int selected=focusBar;
    if (selected<0 && !dragging && tracking && inPlot(pointerX,pointerY))
        selected=first+std::min(w.span-1,int((pointerX-plotLeft)/step));
    bool inspect=selected>=first && selected<=last;
    if (!inspect) selected=last;
    if (inspect) {
        float x=start+step*(selected-first),y=yOf(bars[selected].close);
        if (focusBar<0) y=pointerY;
        for (float v=top;v<base;v+=6) stroke(x,v,x,v+3,ui.muted,0.9f);
        for (float u=plotLeft;u<plotRight;u+=6) stroke(u,y,u+3,y,ui.muted,0.9f);
    }
    const float px=1/scale;
    // Candle bodies and volume bars share the same highlighted interior.
    const auto drawBar=[&](float x,float y,float h,UINT tint,bool hollow,bool active) {
        float left=x-widthBody/2;
        if (active) {
            const float opacity[]={0.32f,0.17f,0.08f,0.03f};
            for (int k=0;k<4;++k) {
                float pad=(k+0.5f)*px;
                canvas->DrawRectangle(D2D1::RectF(left-pad,y-pad,left+widthBody+pad,y+h+pad),
                                      color(tint,opacity[k]),px);
            }
        }
        box(left,y,widthBody,h,0,tint);
        if ((!active && !hollow) || widthBody<3*px || h<3*px) return;
        D2D1_RECT_F inner=D2D1::RectF(left+px,y+px,left+widthBody-px,y+h-px);
        canvas->FillRectangle(inner,color(ui.background));
        if (active) canvas->FillRectangle(inner,color(tint,tint==ui.up ? 0.62f : 0.38f));
    };
    D2D1_ANTIALIAS_MODE aa=canvas->GetAntialiasMode();
    canvas->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    for (int i=first;i<=last;++i) {
        const market::Bar& b=bars[i];
        UINT c=b.close>=b.open ? ui.up : ui.down;
        float x=start+(i-first)*step;
        bool active=inspect && i==selected;
        float y=yOf(std::max(b.open,b.close)),hgt=std::max(px,fabsf(yOf(b.open)-yOf(b.close)));
        if (active)
            canvas->DrawLine(D2D1::Point2F(x,yOf(b.high)),D2D1::Point2F(x,yOf(b.low)),color(c,0.18f),3*px);
        stroke(x,yOf(b.high),x,yOf(b.low),c,px);
        drawBar(x,y,hgt,c,b.close>b.open,active);
        if (b.volume>0) {
            float vh=std::max(px,float(b.volume/vol)*(base-bottom-9));
            drawBar(x,base-vh,vh,c,false,active);
        }
    }
    canvas->SetAntialiasMode(aa);
    for (int i=1;i<=last-first;++i)
        for (int j=0;j<3;++j)
            if (ma[i-1][j] && ma[i][j])
                stroke(start+(i-1)*step,yOf(ma[i-1][j]),start+i*step,yOf(ma[i][j]),colors[j],1.0f);
    for (int i=0;i<=4;++i) {
        double value=high-(high-low)*i/4;
        wchar_t text[48];
        swprintf_s(text,L"%.*f",digits,value);
        axisLabel(text,yOf(value),ui.muted,true);
    }
    for (int i=0;i<3;++i) {
        if (i==1 && last-first<3) continue;
        if (i==2 && first==last) continue;
        int day=bars[first+(last-first)*i/2].day;
        wchar_t date[24];
        swprintf_s(date,L"%04d-%02d-%02d",day/10000,day/100%100,day%100);
        timeLabel(date,i,end-12);
    }
    for (int j=0;j<3;++j) {
        wchar_t value[48];
        double m=ma[selected-first][j];
        if (m) swprintf_s(value,L"MA%d %.*f",lengths[j],digits+1,m);
        else swprintf_s(value,L"MA%d —",lengths[j]);
        label(value,Tiny,22+j*139.0f,chartTop()+51,136,colors[j]);
    }
    if (inspect) {
        const market::Bar& b=bars[selected];
        float x=start+step*(selected-first),y=focusBar<0 ? pointerY : yOf(b.close);
        tooltip(b,selected>bars.start ? bars[selected-1].close : 0,x,y,digits,ma[selected-first],colors);
    }
}
