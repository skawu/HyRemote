# 公共 SDK 可选传输后端：装配与独立交付验收草案

状态：**V0.3.9.0 设计待审**。基线 `a26be7b3a94ad49a31b00eb2f356fcda6ecde6ca`。对应 [#1041](https://github.com/skawu/HyRemote/issues/1041) 的 P01/P02/P07。本文不增加支持配置、不定义具体协议、不授权实现或改变发行门禁。

## P01：一个 Runtime，后端准备成功后才提交会话

当前 `hyaccessinstance.cpp:1814–1821` 在传输不可用时返回 `TransportUnavailable`，早于 Session 组装。未来中立扩展沿该装配点接入；不把内部 `TransportFactory`、`RfbSecurityConfig` 或其注册函数当作公开接入 API，也不新增 Runtime 或采集线程。

1. **未配置可选后端：** 按现有支持范围使用标准 RFB。部署无额外文件、许可证或依赖要求；已发布 SDK 的默认配置与四类入口保持。
2. **显式配置后端但准备失败：** 首次启动失败，本次配置不开放服务；不得悄悄改走另一后端。重复启动/停止不残留监听、回调及持有的帧。失败只报告宿主可证事实。
3. **显式配置且准备成功：** 仍由原 Runtime 协调同一会话生命周期，接入点在安装 SDK 中和内部测试替换点分离。宿主保持状态、资源与应用授权责任。尚不定义第二后端的组合策略，不能从本草案推导双后端已受支持。
4. **停止/回滚：** 先阻止新活动，再收口传输、调度与已投递回调；回调退出、后台线程和所有权结清后才销毁对象。不能证明已收口时，保留对象或模块，不强行卸载。独立标准 RFB 回归以真实 SDK 应用和标准客户端证明。

## P02：按实际构建入口区分交付与内部配置

| 配置 | 当前源码事实 | 审签约束 |
| --- | --- | --- |
| Qt 5.15/qmake，Windows MSVC x64 / C++ Widgets | `hyremote.pro:19–20,70–72,89–97` 固定纳入标准 RFB 和共享源；现有安装入口包含 `hyremote.pri`。 | 保留现有默认路径；没有产品证据前不承诺 qmake 的其他后端或 Qt5 Quick。 |
| Qt 6/CMake，公共 SDK | `src/runtime/CMakeLists.txt:169–179` 按 `HYREMOTE_WITH_VNC` 决定是否编译同一标准传输；`hycomponentfactories.cpp:115–145` 没有默认后端时返回错误。 | 不把能配置或编译等同于可部署。普通交付如果没有可用后端应明确失败；未配置扩展时不得要求额外包。 |
| CMake，仅 Core 或内部测试 | 顶层 `CMakeLists.txt:113–122,147–150` 允许目的明确的仅 Core 路径；内部 factory 与 `RfbSecurityConfig` 绑定。 | 保留合法 Core-only、替身和源码测试；不允许它们生成“完整 Runtime 已可用”的交付声明。 |
| CMake 带测试构建／普通安装交付 | Runtime 在 `HYREMOTE_BUILD_TESTS=ON` 时定义测试导出宏；该宏控制内部 factory 的可见性。Runtime 同时安装同一 library target。 | **带测试构建生成的安装树不能直接作为正式 ABI 不含内部入口的证据。** 另核正式交付构建关闭测试导出，查实际安装头、包配置、动态库导出和依赖；不能只查 CMake 的 BUILD_INTERFACE 是否出现在导出配置。当前未复核正式构件的实际符号，不判定已泄漏或已通过。 |

## P07：先复用已有验证，不增流水线

- **Qt5/qmake：** 复用 `tests/consumer-qmake/app.pro` 的实装消费，记录构建 Kit、实际 SDK 身份、Running/Stopped，并保留真实标准客户端现有适用判据；不用 Qt6 CMake 结果替代。
- **Qt6/CMake：** 复用 `hyremote-cpp-installed-consumers`（`tests/consumer-installed-cpp`）验证实际安装前缀、运行与部署；其他入口保持原验证范围。安装前缀冲突、可选探测失败和重复查找的 SDK 改动独立跟踪 [#1264](https://github.com/skawu/HyRemote/pull/1264)，不把其草稿结果充当本设计合格。
- **失败/退出：** 优先扩展现有监听绑定及生命周期验证，覆盖无后端不监听、起停后不留旧状态和回调。没有能力隔离的资源测试不以输出“停止”代替实际清理。
- **证据分离：** 安装头/库符号/依赖核查由正式构件给证据；CTest 测试构建证明源码行为；实际 Kit 消费和标准客户端证明用户路径。三者不得互相顶替。没有对应精确 SHA、Kit、构件或真实执行就记未验证。

## A01/A02：设计冻结候选（供审签，不是已批准接口）

项目管理平台 SR123 产品需求已评审激活，技术 A01/A02 尚未通过。本节补核 `develop@5985feb5f0c0a0250d045734eaeec19b60ad8964` 的 [Session](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/core/include/hyremote/core/session.hpp)、[Transport](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/core/include/hyremote/core/transport.hpp)、[Runtime 装配点](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/runtime/src/hyaccessinstance.cpp#L1858-L1911) 与 [内部工厂](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/runtime/src/detail/hycomponentfactories_p.h)。原基线的运行时组合点已移动至 `hyaccessinstance.cpp:1858–1911`；仍只有一套 Session/Transport，内部工厂是进程级测试替换点并直接接受 RFB 专用配置，不能成为应用注册入口。当前 `ViewerCaptureDemand` 与 `frameQueueObserverOwnsDemand` 也依赖标准 RFB 的调度确认，因此不是中立 ABI。下表仅列出**候选约束与选择理由**，不冻结 C 头文件的二进制布局、签名或正式支持资格。

| 审签项 | 建议边界与必须关闭的设计差额 |
| --- | --- |
| A01：组合模型 | 首期每一宿主实例按本机可信配置显式选择一个后端，未配置使用内建 RFB；显式选择失败即拒绝。沿原 Runtime 内现有组合点配置、验证、起停；不公开全局 factory、不新增 Core 虚表、Session、采集线程或跨实例注册状态。并发多后端需要独立需求及聚合需求/资源结算设计，不进入首期。 |
| A01：版本及装配 | 先设计宿主按实例显式注册可信提供方的 C 接口表，优先验证同 OS/arch/编译器 ABI 的受控链接/装配；公开 SDK 不探测、默认装载或链接任一可选实现。动态模块加载若纳入首期，必须另审可信安装来源与模块路径、签名信任锚/摘要、同平台 ABI、撤销/更新与卸载生命周期；不以配置中自报摘要充当来源信任，不扫描当前目录，不声称进程内第三方代码具有安全沙箱。是否纳入动态加载、首期适用 Kit 与最低版本在 A04/A05 裁决，不预先承诺。 |
| A02：协议中立的 ABI | 版本协商必须在创建句柄、开放监听或接受帧之前完成。审签 C ABI 表的 size、major/minor、固定宽度标量、调用约定、保留字段、错误码、受限作用域句柄；未知 major 或截断必需字段拒绝，已声明兼容的 minor 只能按实际表长访问共同字段。接口不得传递 Qt/QObject、STL、C++异常、私有配置对象或平台隐式布局；由创建者分配/释放，外借缓冲区只在明确约定的借用期有效，异步持有须可追踪的显式 lease。具体尺寸/对齐、空指针、字符编码及返回值须在头文件草案逐项定义后再冻结。 |
| A02：运行与权限 | `Transport::enqueueFrame` 保持有界非阻塞；原 Runtime 持有服务状态、连接身份、输出保护和最终输入授权，后端仅提出受限事件/请求，不把连接事件等同授权。按实例和运行代次发放句柄，禁止旧代次回调/输入或凭据跨实例；拒绝未知能力及未授权输入。适配器回调内不得同步 stop/unload，通知返回、取消新活动、等待 dispatch/已进入的回调及所有 frame lease/线程实际结清后才销毁模块；不能证实安全结清则保持映射、错误态拒绝继续会话，不向宿主承诺已经卸载。 |
| A02：需求/背压与兼容 | 首期单后端以中立的需求/容量/关闭语义映射到唯一 Runtime，RFB 专用 observer 只留内部适配，不作为公共类型。默认证据仍沿既有标准 RFB 真实消费路径；可选后端失败不能改变现有显式认证策略或自动切换协议。多消费者、复合传输和跨 Qt-major 插件保证不在此范围。 |

**设计可验收出口：** A01 候选应另附协议中立的能力/配置、实例与模块信任、选择/失败/退出状态表；A02 候选附 C ABI 表头与函数/句柄/ownership/threading/cancel/error 逐项契约和适用平台清单。验收至少包括未配置独立 RFB、未知 major/截断接口/错误 Kit 或不可信模块、启动失败不监听、已取消/晚回调/慢端有界/未释放 lease 拒绝卸载，并按实际覆盖复用既有 Core/Runtime 测试及独立安装消费者。正式安装关闭测试导出另查真实符号/依赖；PoC、源测试或设计文本均不能证明 ABI 兼容或实际构件通过。

**当前裁决状态：** A01/A02 候选可进入设计审查，仍待选择及详细接口契约；A04 公共扩展实施范围、A05 版本/资格，以及既有 Gate-D/Gate-I 均未满足，禁止开始产品实现、合入开发基线后自行宣称扩展支持或发布。

顺序：先审签该装配和拒绝边界，再分解既有接口改动与实际消费验证；不先发布扩展契约，不改本期 SDK 基线、已在办候选或发行权限。
