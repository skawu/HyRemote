# 排错

> 语言 / Language：**中文** ｜ [English](../en/guide/troubleshooting.md)

本文覆盖 C++ API、Generic Plugin、QML API 与 QPA 四条产品路径。优先检查产品级错误、部署结果和兼容矩阵，不需要先进入 HyRemote 内部实现。

## 收集同一份诊断报告并核对安装身份

先从**实际运行的应用进程**收集 Runtime 报告，不要用 build tree 中的程序替代已部署程序：

- **C++**：在持有的 `HyRemote::RemoteAccess` 对象上调用 `diagnosticReport()`，复制返回的完整文本。
- **QML**：在 `RemoteAccess` 对象上调用 `diagnosticReport()`，复制返回的完整文本。
- **Generic / QPA**：从**应用进程日志**复制 Shared Runtime 输出的完整 `KEY=value` 块；零代码接入不需要链接 C++ SDK 或新增诊断工具。如果插件根本没有加载，则不会有 Runtime 报告，这首先是加载/部署问题，不能据此判断 Runtime 已启动。

优先依次核对 `INTEGRATION_ROUTE`、`STATE`、`LAST_ERROR_CODE` / `LAST_ERROR_MESSAGE`、`LISTENER_CONFIGURED` 和 `LISTENER_EFFECTIVE`。仅当 `STATE=Running` 且 `LISTENER_EFFECTIVE` 有值时，才说明监听已建立；`0.0.0.0` 是监听通配地址，不是 viewer 要输入的远端主机 IP。再用 `SECURITY_PROFILE` / `SECURITY_ENABLED`、`REMOTE_INPUT`、`CONNECTED_CLIENTS` 排查策略和连接变化。不要在故障报告里粘贴密码、密钥或安全描述文件。

**安装候选身份**来自执行 `build.cmd install` 时输出的 `HYREMOTE_INSTALL_ROOT` 下的 `HYREMOTE-MANIFEST.txt`。核对该文件的 `SOURCE_SHA`、`QT_VERSION`、`OS`、`ARCH`、`BUILD_TYPE` 和选定的 `CPP/QML/GENERIC/QPA`；将其与运行报告的 `BUILD_IDENTITY`、`QT_VERSION`、`OS`、`ARCH` 比较。安装 manifest 表示**安装根目录候选**，不自动证明最终应用部署目录加载的就是该候选；若用户复制、更新或回滚过 payload，还需确认实际运行的二进制和 plugin 来源。

**水印事实** `WATERMARK_ENABLED` / `WATERMARK_POSITION` / `WATERMARK_OPACITY` / `WATERMARK_FONT_SIZE` / `WATERMARK_COLOR` / `WATERMARK_TEXT_CODE_UNITS` / `WATERMARK_POLICY_ERROR` 来自同一份 Shared Runtime 策略，四条路线一致。报告只给出文字**长度**，绝不给出文字内容；`WATERMARK_POLICY_ERROR` 不是 `none` 表示操作者启用了水印但配置不可渲染（文字为空/不可见字符/越界不透明度或字号/非法颜色/未知位置），此时**远端输出被拒绝**而不是无提示地发出无水印画面，宿主应用本身继续运行。修好配置后重新 `start()` 即可。

**宿主路径事实** `HOST_CONFIG_FILE` / `HOST_STATE_DIR` / `HOST_SECRET_FILE` 连同各自的 `_ORIGIN`，以及 `HOST_PATHS_ERROR`，来自 Shared Runtime 的**同一份路径合同**，因此 C++/QML/Generic/QPA 对同一次部署给出一致答案，而不是各自描述自己传入的原始字符串。`_ORIGIN` 取值：`explicit`（应用或启动参数显式选择）、`environment`（`HYREMOTE_CONFIG_FILE` 这类专用环境变量，当前已实现并用于安全描述文件）、`config-relative`（相对配置文件所在目录派生的状态目录，不以启动工作目录为锚点）、`platform-default`（本机桌面缺省）；`none` 表示没有该选择。相对路径与 UTF-8/空格路径按规范化后的绝对位置报告。`HOST_PATHS_ERROR` 不是 `none` 表示**显式或环境选择已给出但不可用**：依赖该路径的功能失败关闭并给出可操作错误，绝不会改用另一个可写位置。失败只作用于**依赖该路径的功能**：不可用的状态目录不会阻止一个可读的安全描述文件被使用，不可用的秘密引用也不会让配置和状态目录一起失效。Runtime 实际使用安全描述文件及其 `passwordFile` 进行认证，并使用 `HOST_STATE_DIR` 持久化水印策略；`HOST_SECRET_FILE` 仅报告已解析的选择，**不代表**凭据管理功能已经交付；这些字段是位置信息，不是凭据，安全描述文件与 `passwordFile` 的内容仍然不得进入报告。

`UI_FAMILY` 现在来自实际 Qt target（C++/QML）或当前已接纳且可见的 surface（Generic/QPA）；因此 `unknown` 表示当前没有可观测的受支持 UI family。`DEPLOYMENT_IDENTITY` 表示运行中可执行文件旁边找到并通过边界校验的 canonical `HYREMOTE-MANIFEST.txt`。干净的 **installed** `hyremote_deploy()` 部署会携带这份 manifest，因此可以做候选关联；干净的 source/add_subdirectory 部署不会携带它，预期报告 `unknown`。如果复用或自定义部署目录，目录里也可能由其他操作遗留 manifest，所以这个字段识别的是**可执行文件旁的 manifest**，并不能证明应用是通过哪种 acquisition 得到的。在 canonical project version 仍为 `0.0.0` 时，`HYREMOTE_VERSION` 继续报告 `unknown`。若源码包嵌入另一 Git 仓库，无法验证 HyRemote 自身 SHA 时，`BUILD_IDENTITY=unknown` 也是预期的诚实回退。所有这些 `unknown` 都表示**缺少可信事实**，不代表匹配或失败；不要仅凭文件名或构建目录猜测身份一致。

## `find_package(HyRemote)` 找不到包

`find_package(HyRemote CONFIG REQUIRED)` 面向 installed SDK。

确认：

- HyRemote 安装前缀已加入 `CMAKE_PREFIX_PATH`；
- 当前应用没有同时混用 installed SDK 与 `add_subdirectory(HyRemote)`；
- 使用的是与当前 Qt/toolchain 匹配的 HyRemote SDK。

源码接入见 [`install.md`](install.md)。

## `RemoteAccess::start()` 返回 false

检查 `lastError()`，并确认：

- target 是存活且受支持的 `QWidget` 或 `QQuickWindow`；
- 配置在 Runtime 停止状态完成；
- 端口合法且未被占用；
- 监听地址是有效数字 IP；
- 当前安全 profile 的配置完整；
- `AuthenticatedEncrypted` 没有被误当成当前已实现能力。

如果选择 `AuthenticatedEncrypted`，V0.1 会按设计返回安全能力不可用并且不打开监听器。

## QML `enabled: true` 又变回 false

QML 的启用是显式请求。若 Runtime 启动失败，`enabled` 会回到 false。

检查：

- `target` 是否是有效的 Quick 顶层窗口；
- 端口/地址是否可用；
- 安全配置是否允许启动；
- `errorCode` / `errorString` 的产品级错误。

正常使用不需要通过 `Component.onCompleted` 手工补启动逻辑。

## Generic Plugin 没有生效

先确认部署使用了：

```cmake
hyremote_deploy(TARGET MyApp GENERIC)
```

然后确认运行时通过 Qt generic-plugin 机制激活，例如：

```text
MyApp -plugin hyremote
```

如果插件没有加载，检查应用部署树中的 Generic Plugin 目录和 Qt plugin search path。

Generic 的关键特征是**保持原生 Qt platform identity**。如果应用从 `windows`/`xcb` 等正常 platform 变成 `hyremote`，那不是正确的 Generic 路径。

## 查看端连不上

先确认对应 frontend 已经真正启动：

- C++：`start()` 成功；
- Generic：Generic Plugin 已成功加载；
- QML：`enabled` 保持 true 且状态到达 `Running`；
- QPA：应用以 `-platform hyremote` 启动。

同时确认：

- 查看端使用正确地址/端口；
- 默认地址是 `0.0.0.0:5921`；
- 端口没有被其它进程占用；
- 应用进程仍在运行；
- 防火墙/安全软件没有拦截预期连接。

## 查看端能看到画面，但输入没有反应

远程输入默认关闭。

- C++：`setRemoteInputEnabled(true)`；
- QML：`remoteInputEnabled: true`；
- Generic：Generic specification 中设置 `input=true`；
- QPA：`-platform "hyremote:hyremote-input=true"`。

如果只有特定按键、输入法或组合键异常，查看 [`../input-model.md`](../input-model.md) 和 [`../known-limitations.md`](../known-limitations.md)。

## 查看端连接后画面为空/不完整

确认应用目标属于当前兼容范围：

- QWidget top-level；
- QQuickWindow；
- 或兼容矩阵中明确声明的复杂组合。

QOpenGLWidget、QQuickWidget、Quick3D、自定义 FBO、foreign/native windows 不应从基础 Widgets/Quick 支持自动推导。

详见 [`../compatibility.md`](../compatibility.md)。

## 指针坐标不正确

记录以下信息：

- 目标逻辑尺寸；
- frame 像素尺寸；
- device-pixel ratio；
- 当前缩放；
- resize 前后的窗口几何。

对于 QPA/自动 surface 组合，还要确认当前远程画布与顶层 surface 几何。

## 断开后按键/按钮像是还按着

HyRemote 会在远端异常断开和 Runtime stop 时清理已识别的 held key/button state。

如果仍可稳定复现，请记录：

- viewer；
- 按下/释放顺序；
- 是否异常断开；
- 是否同时存在第二个 viewer；
- 应用目标类型。

这类行为应视为产品缺陷，而不是让应用自行补发按键释放。

## QPA 部署说不可用

确认生成 HyRemote SDK 时启用了：

```text
-DHYREMOTE_WITH_QPA_PROXY=ON
```

同时确认消费者使用**精确 Qt 6.8.3** 和匹配的 private Gui 开发组件。

QPA 不导出一个供应用链接的 `HyRemote::QpaPlatform` target；应用本身仍是 Qt-only。

## QPA 拒绝 Qt 版本

这是预期的 fail-closed 行为。

QPA 使用 Qt private ABI，当前参考为 **Qt 6.8.3 exact**。不要通过手工复制 `qhyremote` 或修改 package metadata 绕过版本约束。

如果需要另一条 Qt private-ABI 线，应先完成对应资格化。

## 部署后的应用找不到 HyRemote Plugin / Runtime

正常部署应该从应用自己的部署树运行，而不是依赖原始 SDK。

不要长期通过这些方式“修好”部署：

- `QT_PLUGIN_PATH` 指回 Qt/HyRemote SDK；
- `QT_QPA_PLATFORM_PLUGIN_PATH` 指回构建目录；
- `LD_LIBRARY_PATH` 指回 HyRemote build tree；
- 手工复制内部 Core/transport/capture 文件。

重新检查 [`deployment.md`](deployment.md) 中对应的 `hyremote_deploy()` 调用。

## Windows 运行时找不到 Qt/HyRemote DLL

确认应用已经执行产品部署，而不是只完成编译。

installed/deployed 应用应从自己的目录解析：

- Qt runtime；
- `HyRemoteRemoteAccess`；
- 对应 Generic/QPA/QML payload。

不要把开发机 Qt `bin` 永久加入产品环境来掩盖部署缺失。

## Linux 只有设置 `LD_LIBRARY_PATH` 才能运行

构建树调试时临时设置 `LD_LIBRARY_PATH` 可以帮助定位问题，但正式部署不应该依赖原 HyRemote/Qt SDK 路径。

如果 deployed app 离开 build tree 就失败，应按部署问题处理。

## Headless/offscreen 能跑，但本机显示行为未知

Headless/offscreen 只说明对应代码路径能运行。

它不自动证明：

- 物理显示器正常；
- 本地键鼠正常；
- QPA native delegate 的全部行为正常；
- 特殊 GPU/rendering path 已经兼容。

> **Owner #563 / TODO V0.4：** 仅 Windows x86_64 local + remote coexistence 是强制物理资格；Linux/嵌入式缺少测试条件不阻塞版本，用户可带 Qt/BSP/日志提交 Issue 申请针对性 hotfix。

## 慢客户端导致资源增长

HyRemote 的 frame handoff、transport 和输入路径设计为有界。

如果一个慢客户端能够让内存、队列或工作量持续无界增长，应视为产品缺陷。不要简单通过扩大队列上限掩盖 backpressure/ownership 问题。

## 安全问题

V0.1 不提供加密 RFB stream。

如果你遇到：

- 指定的本机地址或网卡无法监听；
- `AuthenticatedEncrypted` 无法启动；
- viewer password 与预期不一致；

先阅读 [`../security.md`](../security.md)。

不要为了“先连通”而把当前产品直接暴露到公网。

## 仍然无法定位

请记录至少：

- HyRemote 版本/commit；
- Qt 精确版本；
- OS/architecture；
- integration frontend；
- Widgets / Quick 目标类型；
- viewer 与版本；
- 启动参数；
- `lastError()` / 日志；
- 是否为 source build 或 installed SDK；
- 是否使用 `hyremote_deploy()`。

这些信息足以让问题首先按产品边界定位，而不是从内部模块猜测。