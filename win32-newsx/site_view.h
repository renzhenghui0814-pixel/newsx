#pragma once
#include <windows.h>
#include <string>

namespace siteview {
enum Site { Weibo, Xiaohongshu };
const UINT KeyMessage=WM_APP+31,LinkMessage=WM_APP+32,DetachedMessage=WM_APP+33;
bool detached(LPARAM ticket);
bool active();
bool current(LPARAM serial);
PCWSTR title();
PCWSTR message();
void open(HWND parent,const std::wstring& dir,RECT bounds,Site target,PCWSTR topic,bool light);
void theme(bool light);
void moved();
void suspend();
void resume();
bool canBack();
void back();
void refresh();
void close();
void shutdown();
void follow();
}
