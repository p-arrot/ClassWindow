# 班级电子窗口 1.0.0

供一名教师在校园内网连接一块已配对的西沃白板。服务端、白板端、Windows 教师端为 x64 程序，浏览器端由服务端提供。本版面向 Windows 和浏览器，暂未提供安卓独立 APK。

[下载 Windows 部署包](https://github.com/p-arrot/ClassWindow/releases/download/v1.0.0/ClassWindow-1.0.0-Windows-x64.zip) · [全部发布文件](https://github.com/p-arrot/ClassWindow/releases/latest) · [构建说明](docs/BUILD.md) · [测试报告](docs/VALIDATION.md)

![教师端待机界面，使用回环地址和示例门牌号](docs/screenshots/idle.png)

## 如何开始

解压 Windows 部署包，先阅读 pdf 目录下的《部署及使用说明》。源代码中的 [离线说明](docs/guide.html) 可下载后在本地打开。请先获得学校授权并告知教室人员。

1. 在服务器以管理员身份运行 `ClassWindow-Server-Setup.exe`，填写已分配的固定内网 IPv4、端口、门牌号、显示名和账号密码。首次部署务必记录控制台输出的证书指纹、地址和 30 分钟一次性配对码。
2. 在两台客户端的日常账号下，用 `Trust-ClassWindow.ps1` 对照服务器指纹核验并信任公钥证书。请按说明书执行。只分发 `ClassWindow-CA.cer`，切勿复制服务器私钥。校验失败请联系网管。
3. 在白板上运行 `ClassWindow-Classroom-Setup.exe`，完成告知和授权后配对，测试摄像头、麦克风、扬声器并保存。配对后默认当前用户登录自启，平时仅显示托盘图标。
4. 在 Win11 运行 `ClassWindow-Teacher-Setup.exe`，或在 Edge、Chrome 访问 `https://服务器内网IP`。默认账号 `teacher`，密码由首次安装人设置。没有预置密码。

服务端默认使用 TCP 443 和 UDP 3478、50000–50049。请仅对获准终端开放。客户端需要 Microsoft Edge WebView2 Evergreen x64。服务器需要具备 Universal CRT。安装器未附代码签名，使用前核对随包 SHA-256 并按学校的软件部署策略处理。

## 使用原则

经学校授权和事先告知后，教师可直接发起连接。白板右上角显示连接人、使用中的设备和「结束」。看教室时教师麦克风默认关闭。按住按钮或空格喊话，松开停止，也可开启持续通话。纯语音入口会尝试打开双向语音，全程不启用摄像头。上课前请先检查声音大小。

教室端只有在桌面状态条显示后才申请采集，断开、锁屏或断网后释放设备。重连只恢复待机。教师端失焦会停止发声，离开时请主动断开。系统不提供录像、录音或回放。认证、配对、上下线和连接起止事件约保留 30 天。教师令牌有效期 12 小时，教室凭据有效期 365 天。

## 维护与验证

- [编译、依赖、测试与打包](docs/BUILD.md)
- [通信协议](docs/PROTOCOL.md)
- [测试结果与现场验收](docs/VALIDATION.md)
- [部署及使用说明的 HTML 源文件](docs/guide.html)
- `design/*-approved.png` 保留了已确认的界面图。

发布包经过模拟设备和本机回环测试。目标系统兼容性、现场防火墙、登录自启、真实音视频表现和长时间运行仍需实机验收。
