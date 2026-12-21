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

顺序：先审签该装配和拒绝边界，再分解既有接口改动与实际消费验证；不先发布扩展契约，不改本期 SDK 基线、已在办候选或发行权限。
