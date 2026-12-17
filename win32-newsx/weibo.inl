// Included with the news worker's JSON and HTML text helpers.
std::wstring hotValue(const Object& row,PCWSTR key) {
    std::wstring raw=clean(text(row,key));
    if (!raw.empty()) return raw;
    LONGLONG n=integer(row,key,-1);
    return n<0 ? L"" : std::to_wstring(n);
}
void addTopic(HotBoard& board,LONGLONG rank,std::wstring title,std::wstring query,
              std::wstring heat,std::wstring tag) {
    if (rank<1 || rank>99 || board.count>=HotLimit) return;
    title=clean(title);
    title.erase(0,title.find_first_not_of(L'#'));
    title.erase(title.find_last_not_of(L'#')+1);
    title=clean(title);
    if (title.empty() || title.size()>=_countof(board.items[0].title)) return;
    for (int i=0;i<board.count;++i)
        if (board.items[i].rank==rank || title==board.items[i].title) return;
    Topic& t=board.items[board.count++];
    t.rank=int(rank);
    wcscpy_s(t.title,title.c_str());
    wcscpy_s(t.query,query.empty() || query.size()>=_countof(t.query) ? title.c_str() : query.c_str());
    size_t start=heat.find_first_of(L"0123456789");
    if (start!=std::wstring::npos) heat.erase(0,start);
    if (!heat.empty() && heat.find_first_not_of(L"0123456789")==std::wstring::npos && heat.size()<16 && _wtoi64(heat.c_str())>=10000)
        swprintf_s(t.heat,L"%.1f万",_wtof(heat.c_str())/10000);
    else wcsncpy_s(t.heat,heat.c_str(),_TRUNCATE);
    if (tag.size()==1) wcscpy_s(t.tag,tag.c_str());
}
void parseHotList(const Array& list,HotBoard& board,bool snapshot) {
    for (unsigned i=0;list && i<256 && board.count<(snapshot ? 30 : HotLimit);++i) {
        Object row;
        if (FAILED(list->GetObjectAt(i,&row))) break;
        if (snapshot) {
            addTopic(board,integer(row,L"rank",i+1),text(row,L"title"),L"",hotValue(row,L"hot"),text(row,L"tag"));
        } else {
            std::wstring heat=hotValue(row,L"raw_hot"),tag=text(row,L"label_name");
            std::wstring word=clean(text(row,L"word")),query=text(row,L"word_scheme");
            addTopic(board,integer(row,L"realpos"),word,query.empty() ? word : query,
                     heat.empty() ? hotValue(row,L"num") : heat,tag.empty() ? text(row,L"icon_desc") : tag);
        }
    }
}
// Read only the ranked table. Never execute markup or follow links supplied by the page.
std::wstring cellText(const std::wstring& row,PCWSTR marker,size_t start=0) {
    size_t p=row.find(marker,start);
    if (p==std::wstring::npos || (p=row.find(L'>',p))==std::wstring::npos) return L"";
    ++p;
    return clean(decodeEntities(row.substr(p,row.find(L'<',p)-p)));
}
void parseHotPage(const std::string& raw,HotBoard& board) {
    std::wstring html(raw.size(),0);
    int n=MultiByteToWideChar(CP_UTF8,0,raw.data(),int(raw.size()),&html[0],int(html.size()));
    html.resize(n);
    size_t p=html.find(L"pl_top_realtimehot");
    if (p==std::wstring::npos) return;
    size_t end=html.find(L"</table>",p);
    while (board.count<HotLimit && (p=html.find(L"<tr",p))<end) {
        size_t close=html.find(L"</tr>",p);
        if (close>=end) break;
        std::wstring row=html.substr(p,close-p);
        p=close+5;
        size_t col=row.find(L"td-02");
        if (col==std::wstring::npos) continue;
        std::wstring rank=cellText(row,L"td-01");
        if (rank.empty() || rank.find_first_not_of(L"0123456789")!=std::wstring::npos) continue;
        addTopic(board,_wtoi(rank.c_str()),cellText(row,L"<a ",col),L"",cellText(row,L"<span",col),cellText(row,L"<i ",col));
    }
}
bool fetchHot(HANDLE stop,HotBoard& board) {
    Object official;
    if (download(L"weibo.com",L"/ajax/statuses/hot_band",L"https://weibo.com/",stop,official))
        parseHotList(rows(child(official,L"data"),L"band_list"),board,false);
    if (!board.count && WaitForSingleObject(stop,0)==WAIT_TIMEOUT) {
        std::string raw;
        Object unused;
        if (download(L"s.weibo.com",L"/top/summary?cate=realtimehot",L"https://s.weibo.com/",stop,unused,NULL,&raw))
            parseHotPage(raw,board);
    }
    if (!board.count && WaitForSingleObject(stop,0)==WAIT_TIMEOUT) {
        Object snapshot;
        if (!download(L"solarhell.github.io",L"/hot-search-crawler/latest.json",NULL,stop,snapshot)) return false;
        Array boards=rows(snapshot,L"boards");
        for (unsigned i=0;boards && i<128;++i) {
            Object item;
            if (FAILED(boards->GetObjectAt(i,&item))) break;
            if (text(item,L"platform")!=L"weibo") continue;
            board.snapshot=true;
            parseHotList(rows(item,L"items"),board,true);
            break;
        }
    }
    board.fetched=_time64(NULL);
    return board.count>0;
}
