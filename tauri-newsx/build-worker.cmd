@echo off
setlocal
cd /d "%~dp0"
if not defined NEWSX_VC120 if defined VS120COMNTOOLS set "NEWSX_VC120=%VS120COMNTOOLS%..\..\VC\vcvarsall.bat"
if not defined NEWSX_VC120 (
  echo Visual Studio 2013 x64 tools are required. Set NEWSX_VC120 to vcvarsall.bat.
  exit /b 1
)
if not defined NEWSX_XMD_SDK set "NEWSX_XMD_SDK=%~dp0..\native-newsx\C++_API_v1.0.9_20250825"
set "STAGE=%~dp0src-tauri\target\release\worker"
if defined NEWSX_WORKER_OUT set "STAGE=%NEWSX_WORKER_OUT%"
if not exist "%STAGE%" mkdir "%STAGE%"
call "%NEWSX_VC120%" amd64
if errorlevel 1 exit /b 1
cl.exe /nologo /EHsc /O2 /MT /I"%NEWSX_XMD_SDK%" /Fo"%STAGE%\worker.obj" /Fe"%STAGE%\newsx-worker.exe" sidecar\main.cpp "%NEWSX_XMD_SDK%\x64\xmdapi.lib"
if errorlevel 1 exit /b 1
copy /y "%NEWSX_XMD_SDK%\x64\xmdapi.dll" "%STAGE%\xmdapi.dll" >nul
exit /b %errorlevel%
