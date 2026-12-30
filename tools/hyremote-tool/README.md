# HyRemoteTool

HyRemoteTool 是面向 Qt 开发者、SDK 集成人员和故障定位人员的 **SDK 开发与诊断工作台**。它独立于业务应用运行，不链接 HyRemote Runtime，不承载远程访问服务。Qt 6 工作台提供静态环境核对、四种接入路线指导、只读连接验证和本机诊断；既有 Widgets 联调入口保留兼容功能，不作为正式远程访问产品扩展。

本文描述当前 V0.3.7.0 源码中的功能和使用方式，不代表该版本已经正式发行。实际支持范围以相应版本的发布说明为准。

## 启动

使用仓库的[构建与集成说明](../../README.md)构建、安装适用 Qt Kit 的工具。源码目录为 `tools/hyremote-tool`，安装后的可执行文件位于 `bin/hyremote-tool.exe`（Windows）。

```text
hyremote-tool
hyremote-tool --language zh
hyremote-tool --language en
```

Qt 6 工作台构建默认打开“开发环境”。Qt 5.15 兼容构建保留 Widgets 界面，不提供新工作台；不要将 Qt5 的兼容构建当作新工作台的安装资格。

## 完成一次 SDK 集成验证

1. **开发环境**：输入实际 SDK 安装根和应用使用的 Qt Kit 根，点击“静态核对”。查看来源、结果、缺项原因与下一步。Qt6 安装包检查 manifest、CMake 包及可见载荷；Qt5/qmake 安装布局可静态识别，但无 CMake manifest 时其构建身份未知。工具不会扫描磁盘、执行构建命令或修改项目。
2. **集成指导**：按应用选择以下一种接入路线，复制最小接入或完整指导，在自己的工程中完成构建、部署和实际运行。
3. **连接验证**：在授权的测试环境中输入已知主机和端口，点击“连接（只读）”。观察真实连接阶段、失败分类、帧尺寸、帧数、字节和吞吐。收到帧后可主动“取样当前帧”，结束会话后清除预览。连接验证不是持续远程操作工作区。
4. **诊断报告**：查看本机客户端观察 JSON 和 SDK 核对摘要。报告默认遮蔽端点，远端 CPU、设备身份和 Runtime 版本未知时保持未知；显式复制或保存本机报告，不自动上传。报告不包含单帧预览的业务像素。

| 接入路线 | 适用说明与完整指南 |
| --- | --- |
| C++ | [C++ 接入](../../docs/getting-started/cpp.md)：Qt6/CMake；已验证的 Qt5.15.2 Windows x64 MSVC Widgets 路线使用 qmake，沿用应用 Kit。 |
| QML | [QML 接入](../../docs/getting-started/qml.md)：使用已安装 HyRemote QML 模块。 |
| Generic | [Generic 接入](../../docs/getting-started/generic.md)：原应用无需包含或链接 HyRemote，保留原生 Qt platform。 |
| QPA | [QPA 代理接入](../../docs/getting-started/qpa-proxy.md)：普通 SDK 须核对精确 Qt 6.8.3 私有 ABI；Qt6.12.1 A0/A1 仅研发资格专用，使用对应配置开关与同 Kit 真实消费者指纹验收，不代表正式发行支持。 |

静态结果只说明观察到的文件、声明及其匹配关系。即使显示静态核对通过，也必须通过真实消费者的构建、部署与运行确认兼容性；开发版本哨兵 `0.0.0` 不是正式发行版号。

## 兼容联调入口

Qt6 工作台右上角“兼容联调入口”经确认结束当前只读会话后打开既有 Widgets 界面，也可显式启动：

```text
hyremote-tool --legacy-access
```

已有 `--connect host:port` 命令行连接方式保留，直接进入兼容界面；Qt5 兼容构建默认使用该界面，不需要 `--legacy-access`。

兼容界面支持既有连接档案、画面、帧统计和默认只读的键鼠联调。档案只保存名称、主机、端口和最近使用时间，不保存密码、权限或设备信任；选择档案不等于自动连接。损坏档案的恢复须确认并先保留备份。新连接、断开及故障撤销本机控制请求；请求远程控制不等于设备授权，最终由宿主输入策略决定。

## 语言与安全

默认语言 Auto 跟随 Tool 所在本机系统（zh-* 使用简体中文，其他使用 English）；手动选择保存在本机，`--language zh|en` 仅覆盖本次启动。

当前 Tool 的既有 RFB 连接支持 SecurityType None，不提供密码认证或加密。仅用于授权的本机联调或明确受保护的可信环境；不要暴露到互联网。研发工作台不发送远程输入，不提供设备管理、远端剪贴板、文件传输、TLS 或多会话管理。兼容联调的控制能力不得替代宿主授权。

---

# English

HyRemoteTool is the **SDK developer and diagnostics workbench** for Qt developers and integrators. It runs outside the host application, does not embed the HyRemote Runtime or provide a remote-access service. The Qt6 workbench provides static SDK/Kit inspection, integration guidance, read-only connection verification and local diagnostics. The existing Widgets entry is retained for compatibility, not expanded into the official remote-access client.

This guide describes the current V0.3.7.0 source implementation, not an already published release. Refer to the corresponding release notes for qualified support.

## Start

Build and install the tool with an applicable Qt Kit using the [repository instructions](../../README.md). The source directory is `tools/hyremote-tool`; the installed Windows executable is `bin/hyremote-tool.exe`.

```text
hyremote-tool
hyremote-tool --language en
hyremote-tool --language zh
```

The Qt6 workbench starts on Environment. The Qt5.15 compatibility build retains the Widgets interface and does not provide the new workbench or prove its installation qualification.

## Verify an SDK integration

1. **Environment:** enter the actual SDK install root and application Qt Kit root, then select Inspect. Review the source, result, reason and next step. Qt6 packages are inspected for manifest, CMake and visible payload files; Qt5/qmake-style layouts can be observed, but their build identity is unknown without a manifest. No disk scanning, command execution or project modification occurs.
2. **Integration:** select the applicable route, copy the minimal code or full guidance, and build, deploy and run the actual consumer separately.
3. **Connection:** enter the known endpoint in an authorized test environment and select Connect (read-only). Observe connection stage, failure category, actual frame size, counts, bytes and throughput. Sample current frame explicitly after receiving a frame. Ending the session clears the preview. This is not a continuous remote-operation workspace.
4. **Diagnostics:** inspect local-client JSON and the SDK inspection summary. Endpoints are redacted by default; unavailable remote CPU, identity and Runtime version stay unknown. Copy or save the report explicitly on the local machine; no automatic upload or sample-frame pixels are included.

| Route | Applicable guidance |
| --- | --- |
| C++ | [C++ integration](../../docs/en/getting-started/cpp.md): Qt6/CMake; the validated Qt5.15.2 Windows x64 MSVC Widgets route uses qmake and the application's own Kit. |
| QML | [QML integration](../../docs/en/getting-started/qml.md): installed HyRemote QML module. |
| Generic | [Generic integration](../../docs/en/getting-started/generic.md): unchanged application without HyRemote includes or linkage; retain the native Qt platform. |
| QPA | [QPA proxy integration](../../docs/en/getting-started/qpa-proxy.md): normal SDK: verify exact Qt 6.8.3 private ABI; Qt 6.12.1 A0/A1 are qualification-only, requiring the matching configuration flag and actual same-Kit consumer fingerprint, not release support. |

Static observations are not ABI or runtime qualification. Verify a real built and deployed consumer even when the static checks pass. The development sentinel `0.0.0` is not a release version.

## Legacy access

The Legacy access action in the Qt6 workbench ends the current read-only session after confirmation and opens the existing Widgets interface. Alternatively, use:

```text
hyremote-tool --legacy-access
```

The existing `--connect host:port` command enters the compatibility interface directly. The Qt5 compatibility build uses that interface by default and does not require `--legacy-access`.

The compatibility interface retains local connection profiles, framebuffer viewing, statistics and view-only-by-default input testing. Profiles store names, endpoints and recent-use times, not credentials, permission or device trust. Selecting a profile does not implicitly connect. Confirm recovery and preserve a backup for damaged profiles. Connection attempts, disconnects and failures revoke local control requests. A local request does not establish host authorization.

## Language and security

Auto follows the Tool machine's OS locale (Simplified Chinese for zh-*, English otherwise). Explicit language selection persists locally; `--language zh|en` overrides this launch only.

The existing RFB connection supports SecurityType None, without authentication or encryption. Use only authorized local testing or explicitly protected trusted environments; do not expose it to the Internet. The workbench does not send remote input or provide device management, remote clipboard, file transfer, TLS or multi-session management. Legacy control does not override host authorization.
