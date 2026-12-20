# 控制面协议 v1

* GET / 等同 /teacher.html。只向浏览器提供教师资源。GET /healthz 返回 {ok:true}。教室页面和桌面教师端使用本地 WebView2 的 https://room.classwindow.local 和 https://teacher.classwindow.local 虚拟源。服务端允许这两个源的 CORS 预检。
* POST /api/login {username,password} → {token,room,displayName}。POST /api/pair {pairCode,room,deviceName} → {token,room}。失败 HTTP 4xx {error:"中文说明"}。POST /api/logout {token} 注销教师令牌。
* WSS /ws 第一条 JSON 消息 {type:"hello",role:"teacher" 或 "classroom",token,room}，服务端回复 {type:"welcome",room,displayName,online:布尔,busy:布尔}。教室注册即算在线，状态变化时教师收到 {type:"status",online,busy}。
* 每端每 5 秒发送 {type:"heartbeat"}，回复同名，15 秒无心跳断开，双方结束会话。令牌失效或冲突时 {type:"error",code:"auth" 或 "busy" 或 "offline" 或 "invalid",error:"中文说明"}。
* 教师发起 {type:"teacher_call",mode:"view" 或 "audio"}，view 看听，audio 纯双向语音。两端收到 {type:"start",sessionId,mode,displayName,iceServers:[标准 RTCIceServer]}。教师创建 offer，教室 answer。透传 {type:"offer" 或 "answer",sessionId,sdp:字符串}、{type:"ice",sessionId,candidate:RTCIceCandidateInit对象}。画质 {type:"quality",sessionId,quality:"auto" 或 "360" 或 "720" 或 "1080"}。透传且只发对端。
* 任意一方 {type:"hangup",sessionId,reason:"可选中文提示"}，服务端向双方发送 hangup 并广播状态。掉线也需通知对端 hangup。连接断开即释放音视频，重连只恢复待机。
