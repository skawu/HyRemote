# #586 安装态 QML Connection 页真实 Runtime 证据

本目录是 Cloud Owner 复核所需的项目自有、可读证据。截图保留完整桌面以证明运行在安装树上的真实 Tool 窗口；已核对截图不含端点秘密或客户业务画面，工具报告中 endpoint 为 `[redacted]`。源代码编辑器背景不是产品证据，不作为验收依据。

## 固定基线

```text
SOURCE_SHA=62223df8c0a9b64885a4f212be6fe5864c827943
QT=6.8.3
BUILD=Windows x86_64 Release
INSTALL=build-586/install
ARTIFACT=hyremote-tool.exe + HYREMOTE-MANIFEST.txt
HOST=examples/learning/03-generic/quick-app -> hyremote-learning-03-quick.exe
HOST_ARGS=-plugin "hyremote:address=127.0.0.1;port=5921;input=off;security=insecure"
```

Manifest 实测：`manifest.txt`

```text
SOURCE_SHA=62223df8c0a9b64885a4f212be6fe5864c827943
OS=Windows
ARCH=AMD64
QT_VERSION=6.8.3
BUILD_TYPE=Release
CPP=ON
QML=TRUE
GENERIC=TRUE
QPA=TRUE
LISTENER_DEFAULT=0.0.0.0:5921
AUTHENTICATION_ENABLED=OFF
```

## 执行方式

使用 Windows UI Automation 驱动安装态 `hyremote-tool.exe`，未新增测试框架、CTest 或 CI：

1. 打开 QML Connection 页。
2. 默认 host `127.0.0.1`、port `5921`。
3. 点击 `Connect (read-only)`。
4. 观察 `Connected`、帧统计和本地观察值。
5. 点击一次 `Sample current frame`。
6. 切到 Diagnostics 页读取脱敏报告预览。
7. 回到 Connection 页点击 `End`，观察 `Disconnected` 与预览清空。

## 观察结果

### Connection 页

```text
Stage: Connected
Failure: None
Local observations: frames / bytes / FPS / throughput = 1 / 350750 / 0 / 0.0
Frame size observed in client diagnostics: 460 x 190
```

事件记录：

```text
2026-11-30T10:06:52Z | Connecting | None
2026-11-30T10:06:52Z | Handshaking | None
2026-11-30T10:06:52Z | Connected | None
2026-11-30T10:08:28Z | Disconnected | None
```

### 显式单帧取样

点击一次 `Sample current frame` 后，Connection 页出现非空真实帧预览：

```text
An ordinary Qt Quick application
The file has no syUxRects input and the application links no
HyRemote library. In this example, a single frame is enough to make it
visually clear whether something changes.
```

这是 client-observed 本机预览，没有把图像/业务像素写入诊断报告。

### Diagnostics 页脱敏报告

```json
{
  "clientMeasurements": {
    "fps": 0,
    "frameHeight": 190,
    "frameWidth": 460,
    "frames": "1",
    "mbitPerSecond": 0,
    "receivedBytes": "350750"
  },
  "endpoint": "[redacted]",
  "endpointRedacted": true,
  "generatedFromObservedUtcMs": "1796033282287",
  "lastFailure": "none",
  "nextStep": "none",
  "port": 5921,
  "provenance": "local-client-only",
  "recentClientEvents": [
    {"failure":"none","observedUtcMs":"1796033212218","state":"connecting"},
    {"failure":"none","observedUtcMs":"1796033212293","state":"handshaking"},
    {"failure":"none","observedUtcMs":"1796033212299","state":"connected"}
  ],
  "remoteControlRequested": false,
  "remoteCpu": "not-available",
  "remoteDeviceIdentity": "not-available",
  "remoteRuntimeVersion": "not-available",
  "reportType": "hyremote-tool-client-basic",
  "schemaVersion": 1,
  "state": "connected",
  "wireSecurity": "rfb-none-observed-UNENCRYPTED"
}
```

确认：

- `state=connected`
- `frames=1`、`receivedBytes=350750`、`frameWidth=460`、`frameHeight=190`
- `endpoint=[redacted]` / `endpointRedacted=true`
- `provenance=local-client-only`
- `remoteControlRequested=false`
- 报告中没有 sample image / PNG data URL / 业务像素字段
- `wireSecurity=rfb-none-observed-UNENCRYPTED`，未把明文连接描述为加密

### End 后

```text
Stage: Disconnected
Failure: None
Frame preview: empty ("Frame preview (explicit sample)")
```

## 证据文件

```text
manifest.txt
01-initial.png
02-connection-page.png
03-connected.png
04-sample-frame.png
05-diagnostics.png
06-ended.png
```

## 边界

- 这不是冻结候选验收；只针对 #586 固定 SHA 的安装态补证。
- 未启动第二 Viewer。
- 未启用控制输入。
- 未联系用户、未做 RK3588/EGLFS 或客户业务程序测试。
- 未新增 CTest、CI 或测试框架。
- #586 仍需 Cloud Owner 复核；本证据不等于关闭 Issue、创建 tag 或发布。
