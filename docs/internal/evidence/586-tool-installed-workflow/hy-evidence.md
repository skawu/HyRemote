# HyRemote Tool #586 安装态 QML Connection 页真实 Runtime 证据

本记录对应一次已经完成的项目内部安装态工作流。执行结果由 Local Owner 提供；Cloud Owner 对当前仓库中可读取的 manifest 和结构化报告文本进行独立复核，并检查了原样帧截图。该截图实际为 1920×1080 全桌面画面，包含外层 Huayan Designer 窗口及 Windows 任务栏、托盘和日期，并非 Tool-only 截图，因此已从当前分支树移除，不作为当前可发布的视觉证据。本记录不把 Local Owner 报告扩大为发行候选或客户环境验收。

## 固定验收身份

```text
LOCAL_EXECUTION=REPORTED_COMPLETE
CLOUD_REVIEW=PARTIAL
SAMPLE_FRAME_IMAGE=REMOVED_FROM_CURRENT_TREE_PRIVACY_CORRECTION
DIAGNOSTICS_PAGE_SCREENSHOT=NOT_AVAILABLE
SOURCE_SHA=62223df8c0a9b64885a4f212be6fe5864c827943
QT=6.8.3
OS=Windows
ARCH=AMD64
BUILD=Release
INSTALL=build-586/install
ARTIFACT=hyremote-tool.exe + HYREMOTE-MANIFEST.txt
HOST=examples/learning/03-generic/quick-app -> hyremote-learning-03-quick.exe
```

Manifest 原始记录见 [manifest.txt](manifest.txt)。其来源 SHA 与本次固定验收基线一致，Qt 版本为 6.8.3，QML、Generic、QPA 均启用。

测试 Host 的实际启动参数为：

```text
-plugin "hyremote:address=127.0.0.1;port=5921;input=off;security=insecure"
```

本次测试显式将 Host 绑定到 loopback、关闭远程输入，并使用无认证明文 RFB。该设置只适用于本机验证，不表示可在局域网或公网安全使用。Manifest 中的 `LISTENER_DEFAULT=0.0.0.0:5921` 是默认值记录，不是本次运行的有效绑定地址；本次命令行覆盖为 `127.0.0.1`。

## 安装态工作流观察

以下执行结果由 Local Owner 报告；Cloud Owner 未重新运行 Windows 安装产物。

连接页报告：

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

Local Owner 报告在显式点击 `Sample current frame` 后出现非空帧预览，并提供了以下样帧文字转录：

```text
An ordinary Qt Quick application
This file has no HyRemote import and the application links no
HyRemote library.
Launch it with -plugin hyremote to make it remotely viewable with no
source change.
```

Cloud Owner 曾检查原始截图并确认其中有非空样帧预览；但原始截图是全桌面捕获，含有与验收无关的工作站界面信息，故不保留在当前分支树。上述转录属于 Local Owner 已报告的执行证据，不应被表述为当前可下载附件支持的独立视觉证明。

## Diagnostics 报告内容

以下为 Local Owner 提供的 Diagnostics 页报告文本。当前没有可供 Cloud 独立检查的 Tool-only Diagnostics 页面截图。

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

报告字段核对：

- `state=connected`；
- `frames=1`、`receivedBytes=350750`、`frameWidth=460`、`frameHeight=190`；
- `endpoint=[redacted]` 且 `endpointRedacted=true`；
- `provenance=local-client-only`；
- `remoteControlRequested=false`；
- 报告不包含 sample image、PNG data URL 或业务像素；
- `wireSecurity=rfb-none-observed-UNENCRYPTED`，明确保留无加密事实。

结束连接后，Local Owner 报告页面状态为：

```text
Stage: Disconnected
Failure: None
Frame preview: empty ("Frame preview (explicit sample)")
```

## 当前发布的证据文件

```text
manifest.txt
hy-evidence.md
```

原始全桌面截图已从当前 PR 分支树删除，不再作为当前证据附件发布。此前已合并的 PR #1131 中仍保留这些图片的历史 Git 对象；本次没有重写共享历史，也不声称历史对象已被清除。Diagnostics 页的独立裁切截图尚未发布；如需完成视觉级复核，只需由项目内部 Local Owner 从已经存在的原始捕获中提供仅含 Tool Diagnostics 窗口的脱敏裁切件，不需要重跑安装、Runtime、CTest 或 GUI 工作流。

## 验收边界

- 本记录只针对固定 `SOURCE_SHA=62223df8c0a9b64885a4f212be6fe5864c827943` 的安装态补证，不是冻结候选验收。
- 当前结构化报告和 manifest 可由 Cloud 读取；实际 GUI 执行由 Local Owner 报告，Cloud 未在本执行环境中重新运行 Windows 安装产物。
- 当前分支树不保留样帧截图；Cloud 已检查的原始截图不作为发布证据。
- 未启动第二 Viewer，未启用控制输入。
- 本次连接为 loopback-only、无认证明文 RFB，不构成安全网络访问能力。
- 未联系报告问题的用户，未执行 RK3588/EGLFS 或客户业务程序测试。
- 未新增 CTest、CI 或测试框架。
- #586 在 Cloud 完成证据复核前保持 OPEN；本记录不授权候选冻结、main 合并、Tag、Release 或 Product GO。
