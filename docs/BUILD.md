# 构建与维护

## 工程结构

| 目录 | 用途 |
| --- | --- |
| `server` | C++17 命令行、Windows 服务、HTTPS/WSS、配对与身份验证、SQLite、按会话启停的 TURN |
| `desktop` | C++17 Win32 托盘与状态条、WebView2 宿主、DPAPI 本机配置、锁屏处理、当前用户登录自启 |
| `web` | 本地页面、资源、WebRTC 信令、设备测试和媒体控制。客户端不依赖外部 CDN |
| `packaging` | NSIS 中文安装器、逐角色文件清单与字节校验 |
| `tools` | 构建脚本、客户端证书核验脚本、手册生成和发布归档 |
| `tests` | 临时回环服务、独立 Chromium 模拟设备、认证与状态切换测试 |

原计划的原生 libwebrtc 改为 Win32 加 WebView2 内置 WebRTC，便于 Windows 与浏览器共用媒体控制。服务器通过内嵌 CivetWeb 提供 HTTPS 与 WSS。白板自启使用 HKCU Run，在已配对用户登录后运行，无需创建提升权限的计划任务。服务器以 LocalService 身份延迟自动启动。运行时不访问外部 STUN/TURN。

## 开发机

在 Windows x64 上使用 PowerShell 7。构建目录和依赖缓存使用独立的本地英文路径，源目录允许中文。脚本会从缓存目录调用 CMake，避免部分版本在中文 OneDrive 工作目录崩溃。构建所需的工具列在下面。

- MSYS2 UCRT64 GCC/G++、binutils、windres、Ninja、CMake 3.24 以上，确保 UCRT64 在编译器搜索路径前部。测试使用 GCC 14.2、CMake 4.2、Python 3.12。
- `python.exe`、`curl.exe`、支持 zstd 的 `tar.exe`。Windows 桌面测试需要 WebView2 Evergreen。证书测试使用 Windows PowerShell 5.1。
- 扩展联调和 PDF 构建使用 Playwright Python 及其 Chromium。建议使用虚拟环境。开发机需具备微软雅黑字体。

```powershell
python -m pip install playwright==1.59.0
python -m playwright install chromium
.\tools\build.ps1 -MediaTests
python .\tools\manual.py
python .\tools\release.py
```

请在项目根目录执行。`-Python` 可传入安装了 Playwright 的 python.exe 完整路径。`-BuildDir`、`-Kit` 和 `-OutDir` 可覆盖默认构建目录、依赖缓存与输出目录。省略 `-MediaTests` 仍会执行基础回环测试、证书只读校验和桌面测试。发布归档脚本默认读取 `output`。

## 离线构建依赖

脚本在构建时按需下载下面的三个归档，核验 SHA-256 后解压到独立缓存。文件名、地址和校验值见 `tools/build.ps1`。在准备好工具链的机器上，将以下三个已核验文件放到同一个目录，传入 `-Kit` 并添加 `-Offline` 即可复用，避免运行时下载或修改系统工具链。

- `mingw-w64-ucrt-x86_64-openssl-3.6.5-1-any.pkg.tar.zst`
- `mingw-w64-ucrt-x86_64-sqlite3-3.54.1-1-any.pkg.tar.zst`
- `nsis.zip`，版本 3.13

Releases 中的 ClassWindow-1.0.0-Source.zip 包含上述离线缓存，GitHub 自动生成的源码下载不含缓存，解压后可直接用下面的命令。只有编译和单元测试需要开发工具，部署机器无需安装编译器、Python 或 NSIS。

```powershell
.\tools\build.ps1 -Offline -Kit .\build-kit -MediaTests
```

如解压到含非 ASCII 字符的目录，请把 `build-kit` 中的三个归档复制到短英文路径并调整 `-Kit`。MSYS2 包中的 OpenSSL 和 SQLite 静态链接进服务程序。`third_party` 中包含 libjuice 1.7.6 的原始源码、哈希由 CMake 核对。`server/vendor` 含 CivetWeb 1.16、nlohmann/json 3.12.0 与许可证。CivetWeb 仅在启用 `CW_MAX_WS_FRAME` 时限制帧长、要求客户端掩码并处理停止状态下的读取。`desktop/third_party/webview2` 含 WebView2 SDK 1.0.4402.50 所需的头文件、x64 加载器及许可文件。

Release 构建使用 GCC 路径映射，避免源目录和临时目录进入发布二进制。重新生成 MinGW 导入库时，应从工作目录用相对文件名调用 dlltool，避免将构建机器的用户名写入对象名称。

## 回归与发布

```powershell
$b = "$env:TEMP\classwindow-release"
ctest --test-dir $b --output-on-failure
python .\tests\devices.py
python .\tests\media.py "$b\ClassWindow-Server.exe" --mode relay --hold 120
python .\packaging\verify.py $b .\output
```

- `tests/media.py` 支持 `--mode direct`、`--mode relay`、`--mode both`，`--hold` 为每种模式连续播放秒数。可用 `--shots` 指定仅用于假设备和临时账号的测试截图目录。`--mode relay --hold 28800` 可进行 8 小时合成设备持续播放测试。应同时安排现场稳定性测试。
- CTest 的 `HiddenSyntheticMedia` 是可选项目。仅在确认独立 WebView2 进程启用假设备、静音且枚举设备全为合成输入时申请指定模拟设备，否则报告跳过。真实产品不使用这些测试开关。
- 服务端首次部署使用交互式 `setup`。独立开发测试使用临时目录、回环 IP 和动态端口。`config/server.example.json` 是字段示例，不能替代初始化。管理命令和目录见部署手册。
- 安装包校验脚本适用于签名前的 NSIS 3.13 solid LZMA 文件，直接检查归档与权限清单。若后续进行组织代码签名，请在签名后重新生成发布校验清单。
- 归档时将三个原始构建依赖放在 `%TEMP%\classwindow-kit`，或通过 `python tools/release.py --kit <目录>` 指定。归档仅收录项目源文件、构建依赖、设计图、文档和测试，不携带运行时凭据、数据或调试日志。
