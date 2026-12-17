#pragma once
#include "market.h"
#include <string>
#include <ctime>

namespace market {
inline std::wstring chartPath(const std::wstring& dir,PCWSTR code,Period period) {
    const wchar_t* names[]={L"\\minute-v1-",L"\\daily-v1-",L"\\weekly-v1-",L"\\monthly-v1-"};
    return dir+names[period]+code+L".bin";
}
inline bool readMinute(const std::wstring& path,Intraday& chart) {
    HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,NULL,
                            OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    if (file==INVALID_HANDLE_VALUE) return false;
    Intraday disk={};
    DWORD size=0;
    bool ok=ReadFile(file,&disk,sizeof(disk),&size,NULL) && size==sizeof(disk);
    // Version 1 used two fixed 242-minute arrays for mainland securities.
    if (!ok && size==offsetof(Intraday,prices)+2*242*sizeof(double) && slots(chart.symbol)==242) {
        memcpy(disk.volumes,disk.prices+242,242*sizeof(double));
        ZeroMemory(disk.prices+242,(Minutes-242)*sizeof(double));
        ok=true;
    }
    CloseHandle(file);
    if (!ok || (chart.day && disk.day!=chart.day) || wcsncmp(disk.symbol,chart.symbol,9) ||
        !valid(disk.previous)) return false;
    bool any=false;
    for (int i=0;i<slots(chart.symbol);++i) {
        if (disk.prices[i] && !valid(disk.prices[i])) return false;
        if (disk.volumes[i] && !valid(disk.volumes[i])) return false;
        any=any || disk.prices[i]>0;
    }
    if (!any) return false;
    chart=disk;
    chart.state=Cached;
    return true;
}

inline int barCountOnDisk(const std::wstring& path,FILETIME* stamp=NULL) {
    WIN32_FILE_ATTRIBUTE_DATA a={};
    if (!GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&a) || a.nFileSizeHigh ||
        a.nFileSizeLow<=sizeof(DWORD)) return 0;
    DWORD bytes=a.nFileSizeLow-sizeof(DWORD);
    if (stamp) *stamp=a.ftLastWriteTime;
    return bytes%sizeof(Bar) || bytes/sizeof(Bar)>MaxBars ? 0 : int(bytes/sizeof(Bar));
}
struct BarWindow {
    Bar rows[240+29]; // Visible bars plus the lookback for MA30.
    int start;
    const Bar& operator[](int i) const { return rows[i-start]; }
};
}
