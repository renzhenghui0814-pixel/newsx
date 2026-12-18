@echo off
setlocal
cd /d "%~dp0"
if not defined NEWSX_VC120 set "NEWSX_VC120=%VS120COMNTOOLS%..\..\VC\vcvarsall.bat"
if not defined NEWSX_XMD_SDK set "NEWSX_XMD_SDK=%~dp0..\native-newsx\C++_API_v1.0.9_20250825"
call "%NEWSX_VC120%" amd64 || exit /b 1
if not defined NEWSX_BIN set "NEWSX_BIN=build"
if not exist "%NEWSX_BIN%\worker" mkdir "%NEWSX_BIN%\worker"
if not exist build mkdir build
powershell.exe -NoProfile -STA -ExecutionPolicy Bypass -File compile-logos.ps1 || exit /b 1
rc /nologo /fo build\logos.res build\logos.rc || exit /b 1
rc /nologo /i "..\native-newsx\resources" /fo build\newsx.res newsx.rc || exit /b 1
set "FLAGS=/nologo /W4 /O2 /MT /EHsc /c"
cl %FLAGS% /I"%NEWSX_XMD_SDK%" /Fo:build\xmd_worker.obj xmd_worker.cpp || exit /b 1
cl %FLAGS% /Fo:build\market_store.obj market_store.cpp || exit /b 1
cl %FLAGS% /Fo:build\cross_market.obj cross_market.cpp || exit /b 1
cl %FLAGS% /Fo:build\intraday.obj intraday.cpp || exit /b 1
cl %FLAGS% /Fo:build\chart_http.obj chart_http.cpp || exit /b 1
cl %FLAGS% /Fo:build\history.obj history.cpp || exit /b 1
cl %FLAGS% /Fo:build\stock_logo.obj stock_logo.cpp || exit /b 1
cl %FLAGS% /Fo:build\news.obj news.cpp || exit /b 1
cl %FLAGS% /Fo:build\catalog.obj catalog.cpp || exit /b 1
link /nologo /OUT:"%NEWSX_BIN%\worker\newsx-xmd.exe" build\news.obj build\stock_logo.obj windowscodecs.lib ole32.lib build\catalog.obj build\history.obj build\cross_market.obj build\chart_http.obj build\intraday.obj winhttp.lib build\xmd_worker.obj build\market_store.obj "%NEWSX_XMD_SDK%\x64\xmdapi.lib" build\newsx.res runtimeobject.lib shell32.lib /OPT:REF || exit /b 1
copy /y "%NEWSX_XMD_SDK%\x64\xmdapi.dll" "%NEWSX_BIN%\worker\" >nul || exit /b 1
cl %FLAGS% /Fo:build\market_client.obj market_client.cpp || exit /b 1
cl %FLAGS% /Fo:build\settings.obj settings.cpp || exit /b 1
if not defined NEWSX_WEBVIEW2_SDK set "NEWSX_WEBVIEW2_SDK=%~dp0..\native-newsx\.tools\webview2\sdk\build\native"
if not exist "%NEWSX_WEBVIEW2_SDK%\include\WebView2.h" (
    echo Set NEWSX_WEBVIEW2_SDK to the WebView2 SDK build\native directory.
    exit /b 1
)
rc /nologo /fo build\site_theme.res site_view.rc || exit /b 1
cl %FLAGS% /I"%NEWSX_WEBVIEW2_SDK%\include" /Fo:build\site_view.obj site_view.cpp || exit /b 1
copy /y "%NEWSX_WEBVIEW2_SDK%\x64\WebView2Loader.dll" "%NEWSX_BIN%\" >nul || exit /b 1
cl %FLAGS% /Fo:build\main.obj main.cpp || exit /b 1
link /nologo /OUT:"%NEWSX_BIN%\NewsX.exe" build\main.obj build\logos.res build\site_view.obj build\site_theme.res "%NEWSX_WEBVIEW2_SDK%\x64\WebView2Loader.dll.lib" ole32.lib build\market_client.obj build\market_store.obj build\settings.obj build\newsx.res windowscodecs.lib runtimeobject.lib shell32.lib user32.lib gdi32.lib d2d1.lib dwrite.lib /SUBSYSTEM:WINDOWS /OPT:REF
exit /b %errorlevel%
