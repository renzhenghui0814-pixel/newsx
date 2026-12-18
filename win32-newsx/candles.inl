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
    box(18,200,174,28,9,ui.background);
    for (int i=0;i<4;++i) {
        Bounds b=bounds(PeriodBase+i);
        bool over=hover==PeriodBase+i;
        if (i==period || over) box(b.x+1,b.y+1,b.w-2,24,7,i==period ? ui.accent : ui.active);
        label(names[i],Label,b.x,214,b.w,i==period ? ui.logo : over ? ui.accent : ui.controlInk,center);
    }
}
bool hasBars() {
    return !compact && detail>=0 && period!=market::Minute && client.history().id==detail &&
        client.barCount(period)>0;
}
bool inPlot(float x,float y) {
    return hasBars() && x>=plotLeft && x<=plotRight && y>=246 &&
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
void tooltip(const market::Bar& b,double previous,float x,int digits) {
    float left=x>216 ? 69.0f : 252.0f;
    box(left,248,116,151,10,ui.background);
    box(left,248,116,151,10,ui.border,true);
    stroke(left+9,274.5f,left+107,274.5f,ui.line,1);
    wchar_t date[24];
    swprintf_s(date,L"%04d-%02d-%02d",b.day/10000,b.day/100%100,b.day%100);
    label(date,Label,left+10,261,98,ui.accent);
    const LPCWSTR titles[]={L"开",L"高",L"低",L"收",L"量",L"额"};
    const double values[]={b.open,b.high,b.low,b.close,b.volume,b.amount};
    for (int i=0;i<6;++i) {
        wchar_t value[48];
        if (i>=4) quantity(value,values[i]);
        else swprintf_s(value,L"%.*f",digits,values[i]);
        float y=285+(i>=4 ? i+1 : i)*16.8f;
        label(titles[i],Small,left+10,y,20,ui.muted);
        label(value,Small,left+23,y,83,ui.ink,right);
    }
    wchar_t change[48]=L"—";
    if (market::valid(previous))
        swprintf_s(change,L"%+.2f%%",100*(b.close-previous)/previous);
    label(L"涨跌幅",Small,left+10,352.2f,40,ui.muted);
    label(change,Small,left+50,352.2f,56,tone(b.close,previous),right);
}
void candles(const market::Quote& q) {
    const market::HistoryInfo& h=client.history();
    float top=255,bottom=plotBottom(),end=chartEnd();
    bool stopped=client.state()==market::Stopped;
    if (!hasBars()) {
        bool empty=h.id==detail && h.state==market::Unavailable;
        label(stopped ? L"行情服务已退出" : empty ? L"暂无 K 线数据" : L"正在加载 K 线…",
              Label,15,(top+end)/2,362,ui.muted,center);
        return;
    }
    if (stopped || h.state==market::Cached || h.saveFailed)
        label(h.saveFailed ? L"保存失败" : L"缓存",Tiny,185,213,186,ui.muted,right);
    market::BarWindow bars;
    Window& w=windows[period];
    pan(w.offset);
    int last=count()-1-w.offset,first=std::max(0,last-w.span+1);
    if (!client.readBars(period,first,last,bars)) {
        label(L"读取 K 线缓存失败",Label,15,(top+end)/2,362,ui.muted,center);
        return;
    }
    int digits=market::precision(q.symbol);
    float step=plotWidth/w.span,start=plotLeft+step*0.5f;
    float widthBody=std::max(1.0f,step*0.72f);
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
    for (int i=first;i<=last;++i) {
        const market::Bar& b=bars[i];
        UINT c=b.close>=b.open ? ui.up : ui.down;
        float x=start+(i-first)*step;
        stroke(x,yOf(b.high),x,yOf(b.low),c,1);
        box(x-widthBody/2,yOf(std::max(b.open,b.close)),widthBody,
            std::max(1.0f,fabsf(yOf(b.open)-yOf(b.close))),0,c);
        if (b.volume>0) stroke(x,base,x,base-float(b.volume/vol)*(base-bottom-9),c,widthBody);
    }
    for (int i=1;i<=last-first;++i)
        for (int j=0;j<3;++j)
            if (ma[i-1][j] && ma[i][j])
                stroke(start+(i-1)*step,yOf(ma[i-1][j]),start+i*step,yOf(ma[i][j]),colors[j],1.15f);
    for (int i=0;i<=4;++i) {
        double value=high-(high-low)*i/4;
        wchar_t text[48];
        swprintf_s(text,L"%.*f",digits,value);
        axisLabel(text,yOf(value),ui.muted);
    }
    axisLabel(L"成交量",bottom+15,ui.muted);
    for (int i=0;i<3;++i) {
        if (i==1 && last-first<3) continue;
        if (i==2 && first==last) continue;
        int day=bars[first+(last-first)*i/2].day;
        wchar_t date[24];
        swprintf_s(date,L"%04d-%02d-%02d",day/10000,day/100%100,day%100);
        timeLabel(date,i,end-12);
    }
    int selected=focusBar;
    if (selected<0 && !dragging && tracking && inPlot(pointerX,pointerY))
        selected=first+std::min(w.span-1,int((pointerX-plotLeft)/step));
    bool inspect=selected>=first && selected<=last;
    if (!inspect) selected=last;
    for (int j=0;j<3;++j) {
        wchar_t value[48];
        double m=ma[selected-first][j];
        if (m) swprintf_s(value,L"MA%d %.*f",lengths[j],digits+1,m);
        else swprintf_s(value,L"MA%d —",lengths[j]);
        label(value,Tiny,18+j*120.0f,237,118,colors[j]);
    }
    if (inspect) {
        float x=start+step*(selected-first),y=yOf(bars[selected].close);
        stroke(x,top,x,base,ui.muted,0.8f);
        stroke(plotLeft,y,plotRight,y,ui.muted,0.8f);
        tooltip(bars[selected],selected>bars.start ? bars[selected-1].close : 0,x,digits);
    }
}
