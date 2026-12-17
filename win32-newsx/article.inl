// Included in the news worker. Only plain text and numbered picture slots
// cross the cache boundary. HTML is never executed in the panel.
typedef std::vector<std::wstring> Pictures;
std::wstring decodeEntities(const std::wstring& raw) {
    std::wstring out;
    for (size_t i=0;i<raw.size();++i) {
        wchar_t ch=raw[i];
        if (ch==L'&') {
            size_t end=raw.find(L';',i+1);
            if (end!=std::wstring::npos && end-i<14) {
                std::wstring key=raw.substr(i+1,end-i-1);
                unsigned long n=0;
                if (key==L"amp") n=38;
                else if (key==L"nbsp") n=32;
                else if (key==L"lt") n=60;
                else if (key==L"gt") n=62;
                else if (key==L"quot") n=34;
                else if (key==L"apos") n=39;
                else if (key==L"ndash") n=0x2013;
                else if (key==L"mdash") n=0x2014;
                else if (key==L"hellip") n=0x2026;
                else if (key.size()>1 && key[0]==L'#') {
                    bool hex=key[1]==L'x' || key[1]==L'X';
                    n=wcstoul(key.c_str()+(hex ? 2 : 1),NULL,hex ? 16 : 10);
                }
                if (n>=32 && n<=0x10ffff && (n<0xd800 || n>0xdfff)) {
                    i=end;
                    if (n>=65536) {
                        n-=65536;
                        out+=wchar_t(0xd800+(n>>10));
                        n=0xdc00+(n&1023);
                    }
                    ch=wchar_t(n);
                }
            }
        }
        out+=ch<32 ? L' ' : ch;
    }
    return out;
}
void paragraph(std::wstring& body,std::wstring& line) {
    std::wstring p=clean(decodeEntities(line));
    line.clear();
    if (p.empty()) return;
    if (!body.empty()) body+=L"\n\n";
    body+=p;
}
void addPicture(Pictures& urls,std::wstring& body,const std::wstring& url) {
    if (urls.size()>=MaxPictures || url.empty() || url.size()>2048 ||
        std::find(urls.begin(),urls.end(),url)!=urls.end()) return;
    urls.push_back(url);
    body+=L'\f';
}
std::wstring imageSource(const std::wstring& tag) {
    size_t pos=tag.find(L"src=");
    if (pos==std::wstring::npos) return L"";
    pos+=4;
    if (pos>=tag.size()) return L"";
    wchar_t quote=tag[pos];
    if (quote==L'"' || quote==L'\'') ++pos;
    else quote=L' ';
    return decodeEntities(tag.substr(pos,tag.find(quote,pos)-pos));
}
std::wstring articleText(const std::wstring& html,Pictures& urls) {
    std::wstring body,line;
    for (size_t i=0;i<html.size() && body.size()<65535;) {
        if (html[i]==L'\n') { paragraph(body,line); ++i; continue; }
        if (html[i]!=L'<') { line+=html[i++]; continue; }
        size_t end=html.find(L'>',i+1);
        if (end==std::wstring::npos) { line+=html.substr(i); break; }
        std::wstring tag=html.substr(i+1,end-i-1);
        i=end+1;
        std::wstring name=tag.substr(0,tag.find_first_of(L" \t\r\n"));
        for (size_t j=0;j<name.size();++j)
            if (name[j]>=L'A' && name[j]<=L'Z') name[j]+=L'a'-L'A';
        if (name==L"script" || name==L"style") {
            size_t next=html.find(L"</"+name+L">",i);
            if (next!=std::wstring::npos) i=next+name.size()+3;
        } else if (name==L"img") {
            paragraph(body,line);
            addPicture(urls,body,imageSource(tag));
        } else if (name==L"p" || name==L"/p" || name==L"br" || name==L"br/" ||
                   name==L"/blockquote" || name==L"/div" || name==L"/h2" ||
                   name==L"/h3" || name==L"/li" || name==L"/tr") paragraph(body,line);
        else if (name==L"/td") line+=L' ';
    }
    paragraph(body,line);
    return body;
}
bool fetchArticle(LONGLONG id,HANDLE stop,const std::wstring& dir,Pictures& urls) {
    wchar_t pathName[64];
    swprintf_s(pathName,L"/detail/%I64d",id);
    std::string html;
    Object root;
    if (!download(L"www.cls.cn",pathName,L"https://www.cls.cn/",stop,root,NULL,&html)) return false;
    size_t start=html.find("id=\"__NEXT_DATA__\"");
    if (start==std::string::npos) start=html.find("id='__NEXT_DATA__'");
    if (start==std::string::npos || (start=html.find('>',start))==std::string::npos) return false;
    size_t end=html.find("</script>",++start);
    if (end==std::string::npos || !parseJson(html.substr(start,end-start),root)) return false;
    Object item=child(child(child(root,L"props"),L"pageProps"),L"articleDetail");
    if (!item || integer(item,L"id",id)!=id) return false;
    std::wstring body=articleText(text(item,L"content"),urls);
    Array extra=rows(item,L"images");
    for (unsigned i=0;extra && i<MaxPictures;++i) {
        HString src;
        if (FAILED(extra->GetStringAt(i,src.GetAddressOf()))) break;
        addPicture(urls,body,src.GetRawBuffer(NULL));
    }
    if (body.empty()) return false;
    std::unique_ptr<Body> data(new Body());
    data->id=id;
    data->published=integer(item,L"ctime");
    if (data->published>1000000000000LL) data->published/=1000;
    wcsncpy_s(data->title,clean(decodeEntities(text(item,L"title"))).c_str(),_TRUNCATE);
    wcsncpy_s(data->source,clean(decodeEntities(text(item,L"source"))).c_str(),_TRUNCATE);
    if (body.size()>=_countof(data->content)) {
        body.resize(_countof(data->content)-2);
        body+=L'…';
    }
    wcscpy_s(data->content,body.c_str());
    return market::writeAtomic(articlePath(dir),data.get(),sizeof(Body));
}