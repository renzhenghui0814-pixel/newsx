# NewsX

Windows 桌面悬浮组件。当前开发版本采用 Rust、Tauri 2、WebView2 与 C++ 行情子进程，位于 `tauri-newsx/`；早期 C++20 / Qt Quick 6.8 版本保留在 `native-newsx/`。

- TORA 实时行情、自选股票和五档详情。
- 微博热搜、账号登录及官方网页详情。
- 小红书官方网页登录与浏览、财联社头条阅读。
- 深浅主题、不透明窗口、置顶及常规 / 极简 / 四边隐藏模式。

## 使用

安装 `dist/NewsX-NSIS-Setup.exe`；当前版本源码构建后运行 `tauri-newsx/src-tauri/target/release/NewsX.exe`。
行情服务器地址在界面中设置。浏览网页需要 Microsoft Edge WebView2 Runtime。

快捷键：`Ctrl+1` 自选、`Ctrl+2` 微博、`Ctrl+3` 财联社、`Ctrl+5` 小红书；`Ctrl+R` 刷新，`Esc` 返回或关闭弹层。

## 构建与打包

当前 Tauri 版本需要 Node.js、Rust MSVC 工具链、Windows Build Tools，以及 VS2013 x64 工具和 TORA xmd SDK。详细依赖与配置见 [Tauri README](tauri-newsx/README.md)。在仓库根目录执行：

```powershell
.\tauri-newsx\build.cmd
powershell -NoProfile -ExecutionPolicy Bypass -File .\tauri-newsx\package.ps1
```

NSIS 安装包输出至 `dist/NewsX-NSIS-Setup.exe`，包含主程序、行情子进程、xmd 运行库和第三方许可；打包不会启动应用或安装包。

### 早期 Qt 版本

需要 64 位 Windows、Visual Studio 2026 C++ 工具和 CMake 3.24+。准备以下依赖（不提交 Git）：

- Qt 6.8.3 MSVC x64 SDK：`native-newsx/qt/6.8.3/msvc2022_64/`
- TORA C++ SDK：`native-newsx/C++_API_v1.0.9_20250825/`

在仓库根目录执行：

```powershell
.\native-newsx\build.cmd
.\native-newsx\run.cmd
```

生成 NSIS 安装包：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\native-newsx\package.ps1
```

`build.cmd` 全量编译原生程序，不运行测试；默认输出 `native-newsx/build/app/NewsXNative.exe`。启动和打包脚本均读取 CMake 当前输出目录。WebView2 SDK 与 NSIS 工具按需下载并校验，安装包输出至 `dist/NewsX-NSIS-Setup.exe`。

## 数据与目录

当前版本配置、缓存及账号数据保存在 `%APPDATA%\NewsXTauri\`，首次启动兼容读取早期版本 `%APPDATA%\NewsXWidget\` 的配置和缓存；微博会话使用 Windows DPAPI 加密。官网账号由官方登录页面处理。

- `tauri-newsx/frontend/`：本地网页界面、图表与证券搜索。
- `tauri-newsx/src-tauri/src/`：Rust 业务、窗口和 WebView2 控制。
- `tauri-newsx/sidecar/`：TORA xmd 行情子进程。
- `tauri-newsx/installer/`：当前版本 NSIS 安装脚本。

- `native-newsx/src/`：业务、行情和窗口控制。
- `native-newsx/qml/`：界面及网页容器。
- `native-newsx/installer/`：NSIS 安装脚本。

设计记录：[全网页界面改造要点](docs/web-ui-migration.md)。

Qt SDK、TORA SDK、依赖目录、构建产物和安装包不纳入 Git。品牌图标来自 Simple Icons（CC0）。
