# SR142 / V0.3.8.0 — Qt 6.12.1 原生 QPA A0 限定技术方案（待审）

## 1. 版本目标与本次真实独立切片
V0.3.8.0 构建部署与 Qt 6.12 资格；SR142 的产品需求已审，技术实施范围尚待审定。复用已完成的公共SDK独立消费证据，但不替代QPA或Viewer实机资格。不重复既有公共Qt兼容和双仓安装证据。当前独立技术设计，不开启QPA资格或产品发布。

**建议A0**：仅官方 Linux x86_64 GCC Qt6.12.1 的原生 qxcb Factory Trampoline、共享Runtime私有输入边界、显式编译/部署Kit身份及清洁已安装Qt-only应用原生行为资格。必须真实 qxcb，不以 offscreen/minimal/软件仿真代替。保留6.8.3 exact生产参考路线、Qt5.15.2原有C++/Widgets及实验Quick范围；Qt5不启QPA。Windows qwindows、Quick真实远端联验、原生GL PBO/D3D11/QuickPrivate、Wayland/ARM以及任何产品支持声明后续另审；A0的Qt Quick私有能力不能因已获头文件而自动启用。无SDK公开API/私有协议/Gateway改动。

## 2. 实际精确源码与Kit调查
当前公共HyRemote develop `471be7358de58550037ed646691923af5000734f`。以下16文件已从GitHub精确提交和既有隔离checkout逐一核Git blob匹配；无源码修改：
| path | Git blob |
|---|---|
| CMakeLists.txt | 4556ff8692eaa87d7427f824983bc4e46089b338 |
| cmake/HyRemoteBuild.cmake | 61080ccd9f9e0bd06ed0e75bbcfce71ed84033d5 |
| cmake/HyRemoteDeploy.cmake | 1574e87f37ad27f64dfe9627cddad9cf1d651980 |
| cmake/HyRemoteInstall.cmake | 5cb30e908bcde3d5923590b8c7d41e3a38c0823c |
| cmake/HyRemoteConfig.cmake.in | 3ef2cf5ec623e066f66c22e83f3ee9381e56982f |
| src/integrations/qpa/CMakeLists.txt | 7f14ae3fda8cefa719e16ad9450b37e793cae687 |
| src/integrations/qpa/hyremoteplatformplugin.cpp | a672b9c34ff0a7f4d776631e85a0265dd552649a |
| src/integrations/qpa/hyqpaconfig.cpp | d83fec3e2ef5f666b505d782efa64ec2dd9feb4e |
| src/runtime/CMakeLists.txt | 53d337e2a2bf91b0bb6d37825922ff3de8026093 |
| src/runtime/src/detail/hyqtwindowsysteminput.cpp | 03703574e794c26c0471b7e62cd9b7faf743d4a4 |
| src/runtime/src/quick/hyquicktarget.cpp | 8407be1bf6494e7953bcb7a1973c2ea33320f816 |
| src/runtime/src/quick/hyquickglpbocapturesource.cpp | 4cbe7ec8c7e051bb1701cb1d4ce6a72df0201750 |
| src/runtime/src/quick/hyquickd3d11stagingcapturesource.cpp | d3565ba82b5abf0ae8ae11c589eb23dcba1b40a0 |
| src/integrations/qpa/tests/CMakeLists.txt | cf33f851a38422084398370ac39d63ad73fad8da |
| src/integrations/qpa/tests/hyqpanativesemantics.cpp | 1210383f7cd5c639c5d458d3542572e8602aebaa |
| tests/consumer-installed-qpa/CMakeLists.txt | 10b5d2b9085b91afcddf596e4261841f46093f02 |

实际门禁链：`cmake/HyRemoteBuild.cmake` :852/922/933旧选择器只发现6.8.3 QPA；顶层 CMakeLists 218固定find_package exact6.8.3；QPA CMake 42–44固定宏；hyremoteplatformplugin 22–25 static_assert 和 runtimeIdentityError版本检查；HyRemoteDeploy 548/552 source/缺metadata回落6.8.3，当前仅比较版本；HyRemoteInstall/Config生成实际Qt版本却没QPA资格Kit指纹；tests/consumer-installed-qpa/ CMake 14固定6.8.3，deploy fixture/negative也绑定旧值。仅改顶层版本锁会造成构建、运行、安装不一致或同版本异Kit被错误接受。runtime CMake 319–449 已有Qt6私有Core/Gui exact同Kit及Qt6.12条件include表达式核验，不能重复造框架；其258–303原生GPU/QuickPrivate gates保持6.8.3。运行时QPA现只持工厂插件，实际返回Qt原生delegate对象，不应包裹/复制虚表。

当前官方Qt6.12.1 Kit缓存（2026-12-29已真实包校验和C++ Core/Network/Gui/Qml/Quick编译运行，非QPA资格）：QtBase archive SHA256 `4d788ab11c38af56f0d6fead23cf6e133e5fb9c8c31ffe41bfc1df2a21c1dc39`，Declarative `f1099a9debf5c610ea4d59504dda85b62536febc62e68f47e47cb65c870f08d5`，ICU `5e2f2e0016e4c3264a2eb38073e65f4a39b7aea8d48424e205551b3ac44c5937`；Linux x86_64 GCC14.2。本地实际官方Kit具备 GuiPrivate/QuickPrivate Core私有头，Qt6GuiPrivateTargets采用条件 `_qt_module_has_private_headers`，qxcb插件和Qt6XcbQpa库完整。实际6.12.1 Core so SHA `c18d2792c2317835f47d54356e43fd0233df81a2b2f3db106b4578cd699704f8`，Gui `9e9451a49d3b41f23025c4bcdbe111846fed33ad51a9f41a5d145afd372191cb`，XcbQpa `293e7789d489b28384840418a58f779d50a436fd9ce0efbbf326c1cf850ebe13`，qxcb `eed31ddbb0b43e3715f797aa5024d57edfa9c9438f6080a9a24e51a8586146f5`；设置已校验Kit的库搜索路径后，实际ldd无未解析qxcb依赖。仅Kit准备，不代表原生加载。

对比实际6.8.3和6.12.1私有头：QPlatformIntegrationFactory::create与QPlatformIntegrationPlugin::create四参数声明保持；两实际QtGui动态库均导出对应符号 `@@Qt_6_PRIVATE_API`（不同地址），所以可保留现有 trampoline，不能由符号同名推断ABI兼容。QPlatformIntegration capability枚举有追加/弃用，QWindowSystemInterface tablet签名由int变qreal、handleThemeChange签名不同，QHighDpi native window geometry收敛到QWindow*并调整QDpi类型；当前本项目使用的鼠标/滚轮、QHighDpi::toNativeLocal/GlobalPosition及QWindow参数声明仍存在。Qt6.12.1 QQuickWindowPrivate::renderControl/windowManager仍存在，但实际循环/线程/后端行为未证。禁止对未调用的ABI虚函数做人工模拟或盲目增加兼容层。A0须实际用新Kit构建、加载真实delegate并由原测试native mapper/native interface/window handle/Qt-only应用行为证伪，失败只修有证据的窄调用契约。

## 3. 单一可审实施边界
- **显式内部资格 profile**：建议现有 `--cmake=HYREMOTE_QPA_QUALIFY_6121=ON` + 显式官方 `--qt-prefix`，仅Linux x86_64 GCC、exact6.12.1单配置Release、QPA启用才允许。默认auto-discovery和旧6.8.3路径保持原样，不能把6.12.1变成自动默认；wrapper对profile/实际Kit作build identity字段，禁止旧6.8.3目录复用/跨Kit缓存、无明确prefix拒绝。顶层必须从实际resolved Qt6Core_VERSION与明确profile选exact private ABI，不能由调用者单独注入expected version跳过；在真实source QPA target上实际验证Qt6Core/Gui/GuiPrivate/CorePrivate同Kit，沿既有runtime校验语义，复用而非再建权限系统。编译期宏依据已核定实际版本生成，静态assert和运行qVersion核验保留。6.8.3默认语义及Qt5原有别名、运行时DPI/输入行为不改。
- **实质Factory/私有边界**：保持原native qxcb真实对象直接返回，不新增代理virtuals、包装nativeInterface、替代QPA/桌面采集。实际6.12 private API编译/ABI签名有不兼容时只做最窄version guard（不可从6.x大版本放行）；Qt5/6.8.3路径保留。Runtime默认GPU gates不变，A0 profile必须明确关闭未证PBO/D3D11/QuickPrivate；不能通过旧缓存强行开启。使用现有public fallback仅用于A0功能边界，不将其当原生GPU资格。
- **内部SDK同Kit身份与防混用**：沿现有HyRemoteInstall/Config/Deploy，不新增公开SDK API。QPA source acquisition准确从已构建target的profile/Qt版本取得metadata，不再给显式A0使用固定6.8.3；installed acquisition读取实际包内exact版本和internal qualification标记。针对6.12 profile生成私有QPA资格元数据：选中Qt版本、Linux/x86_64 GCC/Release、官方archive来源及实际QtCore/QtGui/QtWidgets/QtQuick、qxcb/Qt6XcbQpa（实际native链路）对应二进制内容SHA256；以同一实际配置imported target的文件及native plugin真实路径比对，无可解析单一位置即拒绝，不信任调用方任意路径字符串；同一版本异prefix只允许所有已核内容一致的合法relocation，任何不同相关库/插件或缺失metadata在部署前拒绝。私有头源root在编译时 canonical 绑定公共Core/Gui；二进制指纹不能证明任意修改的外围ABI或不经部署入口的手工替换，因此不能承诺任意同版本用户系统安全。A0仅隔离内部prefix，manifest标记 `QPA_QUALIFICATION_ONLY=ON`（或既有等价内部资格字段），正式支持矩阵/release admission不得将其当qualified生产构件；不改变已有6.8.3工件或正式发布授权。部署层元数据须可搬移、不得嵌入构建机绝对路径或泄露环境。
- **测试入口适配**：保留既有hyqpanativesemantics、proxy-smoke、remote-config实际测试、部署helper的source/installed负例及Qt-only E4真实消费者。现有consumer CMake精确6.8.3，在资格profile明确6.12.1而不是任意Qt6；同源外部构件不链接HyRemote应用目标，共用唯一路径。6.8.3的默认测试、旧错误patch及部署行为保持。修改测试profile/fixture只补真实差额，绝不将optional GUI或GPU跳过记PASS。原 `product_fit.py` 启动参数只有端口，QPA默认AnyIPv4，因此实际内部测试须明确使用现有 `hyremote-address=127.0.0.1` 绑定和独立保留端口（必要时仅补现有fixture参数，不修改产品默认、不开放公网），核真实监听地址/释放。只在授权独立本机测试进程中运行，合成数据，无真实设备/用户凭据。

## 4. 实际验证计划（尚未实施、NOT_RUN）
A0-AC1【正确/错误Kit】官方精确Qt6.12.1/GCC/x86_64 C++生产配置安装，明确资格profile、独立build/prefix，固定完整source SHA/Kit/header&artifact digests，动态依赖核实单一Runtime、无Qt私有头/API暴露。实际configure/compile/link错误版本（6.8.3 opt-in、任意未支持patch）拒绝；无GuiPrivate/同版本foreign private root/版本相同但不同Qt binary/插件fingerprint/缺metadata实际负例拒绝。优先用现有deploy-helper fixture，不假称另一个完整真实Kit已具备：本地另有同6.12.1 PySide二进制但非dev Kit，只能作为真实差异二进制fixture的负例材料；缺真实第二完整Kit时限定拒绝覆盖。6.8.3同Kit保留exact原路径（仅实际受影响配置和定向部署/配置测试）；Qt5.15.2禁启QPA路径必须保真、没有本地Windows Qt5物理资源即NOT VERIFIED，不重跑历史全矩阵。
A0-AC2【真实原生入口】在具备实际X11隔离显示服务时，用原`hyremote-qpa-platform`及既有 `hyremote-qpa-proxy-smoke`、`hyremote-qpa-native-semantics`、`hyremote-qpa-remote-config-test` 实际启动，明确 `QT_QPA_PLATFORM=hyremote:hyremote-address=127.0.0.1:…`、独立端口/Qt plugin path，真实qxcb且nativeDisplay连接、windowHandle、native keymapper、shortcut/queryModifiers、GLX/EGL适用接口可达；保留真实键鼠/基本焦点语义现有oracle，无 offscreen代替。可利用真实Xvfb X11服务证明Linux virtual-X11 qxcb委托，不能称物理显示、多屏DPI或Windows资格；不得合并整套runtime GROUP=all或GPU例程。原native input translation的Qt6.12差额只补其实际调用编译和受影响真实输入断言；若需要扩大场景则先明确新切片，不虚构全AC2。
A0-AC3【源码/安装外部真实入口】使用同源build目标、正式install命令及既有`tests/consumer-installed-qpa`外部Qt-only E4与现有`run_release_evidence.cmake`中installed-qpa-product-fit/source-qpa-product-fit实际入口；核心只需满足适用A0的真实构建、部署、启动、监听和生命周期。复用真实同源构件，禁止重复整套SDK构建；源+安装两获取路径实际独立配置必要时使用同一已构建产品payload以免重建不相关目标。必须以清洁环境测试部署tree，明确loopback，没有源码/Qt路径偷渡，记录精确artifact和manifest完整hash。错版本及同版异库必须失败在部署前，不新增局部违规payload；真实release evidence返回未验时保留NOT VERIFIED。仅合成RFB握手不是商业Viewer/物理Windows，#43后续验收独立。
A0-AC4【停机与资格边界】测试所有本次创建进程正常退出或受控清理，确认仅本地监听且无残留；无原生GPU/Windows/真实远端Viewer或发行授权。原6.8.3及Qt5兼容与真正同源不足的项逐项标记，不承诺整体SR142或V0.3.8完成。严格实际结果/独立审查，按适用必要CI及Human精确仅develop授权，不以设计或编译代测试。

## 5. 资源、容量与排期
建议限定不超过4h：0.5工具及实际Kit，1.5精确profile/真实源码及部署身份，1.5定向正反与真实Linux委托及外部安装，0.5独审证据。实际排期、负责人和持续容量以项目管理平台原生记录为准；不占用不可替代的本地测试资源。
目前标准官方Qt6.12.1 C++ Kit实际存在，但云无cmake/ninja及DISPLAY/Xvfb；正式实施可在隔离prefix准备官方CMake/Ninja、合法可获得的Linux Xvfb/头文件，不全局安装、不改变宿主；先真实验证资源，不具备X11/正确Kit则仅交付已证范围、保留明确恢复条件，不能以offscreen或目录存在伪通过。若实际需要更长或额外技术变更，原生暂停并按精确差额调整。Windows qwindows/GL/D3D11实际资格留后续S03–S04按真实Local资源及单独审签；不能因本次Linux通过放开Windows或GPU。
**需一次限定技术审签**：A0范围与4h预算。获准才依项目管理平台原生计划/任务/负责人开工，避免重复测试工作。实现/验收通过之后仅精确develop审查批准，不正式发布。
