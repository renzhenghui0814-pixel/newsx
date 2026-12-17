namespace reader {
const float Left=19, TextWidth=354, Top=89;
news::Article article={};
unsigned request=0,seen=0;
bool pending=false,failed=false,hasText=false,finished=false;
float offset=0,total=0;
struct Block {
    IDWriteTextLayout* text;
    ID2D1Bitmap* bitmap;
    int picture;
    float height;
    bool muted;
};
std::vector<Block> blocks;

void discardImages() {
    for (size_t i=0;i<blocks.size();++i) release(blocks[i].bitmap);
}
void clear() {
    discardImages();
    for (size_t i=0;i<blocks.size();++i) release(blocks[i].text);
    blocks.clear();
    total=offset=0;
}
float extent() { return std::max(0.0f,total-(dockY()-Top)); }
void scroll(float value) { offset=std::max(0.0f,std::min(extent(),value)); }
void addText(const std::wstring& text,Font font,float size,float line,bool muted=false) {
    if (text.empty()) return;
    Block b={};
    b.picture=-1;
    b.muted=muted;
    fonts[font]->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    if (FAILED(writeFactory->CreateTextLayout(text.c_str(),UINT32(text.size()),fonts[font],
                                              TextWidth,2000000,&b.text))) return;
    DWRITE_TEXT_RANGE range={0,UINT32(text.size())};
    b.text->SetFontSize(size,range);
    b.text->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    b.text->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    b.text->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM,line,(size+line)*0.47f);
    DWRITE_TEXT_METRICS metrics={};
    if (SUCCEEDED(b.text->GetMetrics(&metrics))) {
        b.height=metrics.height;
        blocks.push_back(b);
    } else release(b.text);
}
void measure() {
    total=20;
    for (size_t i=0;i<blocks.size();++i) if (blocks[i].height>0) total+=blocks[i].height+12;
    scroll(offset);
}
void compose(const news::Body* body) {
    clear();
    addText(body && body->title[0] ? body->title : article.title,Heading,19,28);
    wchar_t date[40];
    headlines::stamp(date,body && body->published>0 && body->published<4102444800LL ?
                     body->published : article.published,true);
    std::wstring meta=body && body->source[0] ? body->source : L"财联社";
    if (*date) meta+=std::wstring(L"  ·  ")+date;
    addText(meta,Label,12,19,true);
    hasText=false;
    if (!body) {
        if (article.brief[0]) addText(article.brief,Body,15,26);
        addText(failed ? L"正文加载失败，点击右上角刷新重试。" : L"正在获取正文…",Label,13,22,true);
    } else {
        std::wstring content=body->content;
        size_t pos=0;
        int picture=0;
        for (;;) {
            size_t end=content.find(L'\f',pos);
            std::wstring part=content.substr(pos,end-pos);
            part.erase(0,part.find_first_not_of(L" \r\n"));
            part.erase(part.find_last_not_of(L" \r\n")+1);
            if (!part.empty()) hasText=true;
            addText(part,Body,15,26);
            if (end==std::wstring::npos || picture>=news::MaxPictures) break;
            Block b={};
            b.picture=picture++;
            blocks.push_back(b);
            pos=end+1;
        }
    }
    measure();
}
void start(int index) {
    if (index>=0) {
        article=flashBoard.items[index];
        reading=true;
        headlines::choosing=false;
        headlines::clearImages();
        client.requestNews(-1);
    }
    hover=None;
    request=client.requestArticle(article.id);
    pending=request!=0;
    failed=!pending;
    seen=0;
    finished=false;
    compose(NULL);
}
void leave() {
    reading=false;
    client.requestArticle(0);
    clear();
    hover=None;
    client.requestNews(headlines::first());
}
bool picture(Block& b,bool render) {
    std::wstring file=news::articlePath(client.directory(),b.picture);
    HANDLE h=CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,NULL,
                         OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    if (h==INVALID_HANDLE_VALUE) return false;
    news::Picture p={};
    DWORD got=0;
    bool ok=ReadFile(h,&p,sizeof(p),&got,NULL) && got==sizeof(p) && p.id==article.id &&
        p.width>0 && p.width<=news::PictureWidth && p.height>0 && p.height<=news::PictureHeight;
    if (ok && render) {
        std::vector<DWORD> pixels(p.width*p.height);
        DWORD bytes=DWORD(pixels.size()*4);
        ok=ReadFile(h,&pixels[0],bytes,&got,NULL) && got==bytes;
        if (ok) {
            D2D1_BITMAP_PROPERTIES props=D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED));
            ok=SUCCEEDED(canvas->CreateBitmap(D2D1::SizeU(p.width,p.height),&pixels[0],p.width*4,props,&b.bitmap));
        }
    }
    CloseHandle(h);
    if (ok) b.height=TextWidth*p.height/p.width;
    return ok;
}
void sync() {
    if (!reading) return;
    const market::NewsStatus& status=client.newsStatus();
    bool stopped=client.state()==market::Stopped;
    if (status.articleRequest!=request && !stopped) return;
    if (pending) {
        pending=false;
        std::unique_ptr<news::Body> body(new news::Body());
        failed=stopped || status.articleFailed || !news::read(news::articlePath(client.directory()),*body) ||
            body->id!=article.id || body->title[255] || body->source[95] || body->content[65535];
        compose(failed ? NULL : body.get());
    }
    finished=stopped || status.articleComplete;
    if (failed || seen==status.articleImages) return;
    float y=10;
    for (size_t i=0;i<blocks.size();++i) {
        Block& b=blocks[i];
        if (b.picture>=0 && !b.height && (status.articleImages&(1u<<b.picture)) && picture(b,false)) {
            if (y<offset) offset+=b.height+12;
        }
        if (b.height) y+=b.height+12;
    }
    seen=status.articleImages;
    measure();
}
void draw() {
    icons::button(icons::Back,BackButton,bounds(BackButton),false,ui.ink);
    label(L"财联社快讯",Heading,46,67,190,ui.ink);
    icons::button(icons::Refresh,ArticleRefresh,bounds(ArticleRefresh),pending);
    stroke(14,86,378,86,ui.line,1);
    float bottom=dockY()-2,y=Top+10-offset;
    canvas->PushAxisAlignedClip(D2D1::RectF(0,Top,392,bottom),D2D1_ANTIALIAS_MODE_ALIASED);
    for (size_t i=0;i<blocks.size();++i) {
        Block& b=blocks[i];
        if (!b.height) continue;
        if (y+b.height<Top || y>=bottom) release(b.bitmap);
        else if (b.text) canvas->DrawTextLayout(D2D1::Point2F(Left,y),b.text,color(b.muted ? ui.muted : ui.ink));
        else if (b.bitmap || picture(b,true))
            canvas->DrawBitmap(b.bitmap,D2D1::RectF(Left,y,Left+TextWidth,y+b.height));
        y+=b.height+12;
    }
    if (!failed && !pending && !hasText && !seen)
        label(finished ? L"配图加载失败，请刷新重试。" : L"正在加载配图…",Body,Left,y+12,TextWidth,ui.muted);
    canvas->PopAxisAlignedClip();
    if (extent()>0) {
        float track=bottom-Top-8,h=std::max(24.0f,track*track/total);
        box(385,Top+4+(track-h)*offset/extent(),3,h,1.5f,ui.muted);
    }
}
}