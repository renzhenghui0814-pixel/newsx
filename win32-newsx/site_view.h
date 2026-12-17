#pragma once
#include <windows.h>
#include <string>

namespace siteview {
enum Site { Weibo, Xiaohongshu };
const UINT KeyMessage=WM_APP+31,LinkMessage=WM_APP+32;
bool active();
bool current(LPARAM serial);
PCWSTR title();
PCWSTR message();
void open(HWND parent,const std::wstring& dir,RECT bounds,Site target,PCWSTR topic,bool light);
void theme(bool light);
void moved();
const UINT_PTR IdleTimer=0x5742;
void releaseIfIdle(HWND hwnd);
void suspend();
void resume();
bool canBack();
void back();
void refresh();
void close();
void shutdown();
void follow();
}
