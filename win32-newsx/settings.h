#pragma once
#include "market_client.h"
#include "market_store.h"
#include "catalog.h"

namespace market {
struct Editor {
    Settings config;
    Symbols data;
    bool adding;
    CatalogView catalog;
    unsigned revision;
    std::vector<const Security*> matches;
    std::wstring error;
    int choice,offset,filter;
    HWND host,input;
    POINT origin;
    void position(HWND owner);
    HFONT font;
    HBRUSH background;

    Editor();
    ~Editor();
    bool open(HWND owner,bool addMode,float scale,float left,float top,UINT fill,Client& client);
    void sync(Client& client);
    std::wstring value() const;
    void search();
    void move(int delta);
    bool save();
};
}

