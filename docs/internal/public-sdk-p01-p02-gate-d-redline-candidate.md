# 公共 SDK 扩展 P01/P02：Gate-D 有限范围受控勘误候选

**状态：待审的设计变更附录，不是正式 ADR 修订、Gate-D 冻结、Gate-I 实施授权、G3 资格或发行批准。**

基线：公开仓 `develop@5985feb5f0c0a0250d045734eaeec19b60ad8964`；A01/A02 已审候选 `5bff6cb86a9537da1edf2192b20661e918b86846`，P03–P06+A04/A05 已审候选 [PR #1265 @87f9e6f1](https://github.com/skawu/HyRemote/tree/87f9e6f1cf967e57457fe077aa4218815df8e47e)。本次不重新定义接口表和安全契约，不新增任何实现；仅把公开仓首期 P01/P02 受控非监听实现的上位变更、影响、迁移和反证条件明确为有限审签对象。

## 1. 公开权威与旧→新受控差额

| 公开现行依据 | 旧合同内仍保持的义务 | 本期唯一需澄清的范围/变更 | 影响、回退及反证 |
| --- | --- | --- | --- |
| [ADR-0008](../adr/0008-stage02-human-approved-architecture-decisions.md)（AR-05、强制契约4/5；对应 English 版同条）与 [#1041](https://github.com/skawu/HyRemote/issues/1041) | 完整独立远程访问路径长期并存，设备端授权统一，标准RFB独立、一个Core/Runtime、四接入不变。 | ADR 的双协议目标是产品逻辑责任，不等于公开仓应交付其他协议的具体实现；按较新的 #1041，公开仓仅独立标准RFB及协议中立的可选接口，具体商业协议/组件不在此仓、本期不承担双后端。首期可信、显式、按实例单后端、静态装配。未来独立路径、双协议组合和已批准的产品级安全义务仍保留，须相应独立实现准入。 | 公共依赖、SDK默认及已有版本无变化；无扩展时无需任何额外源码、许可、动态模块或仓权限。显式选择不可用扩展时拒绝而不自动回落RFB。回退为不显式启用尚未交付的扩展，独立标准RFB依原合法配置运行；不可借回退绕过安全准入。实际公开SDK独立安装/消费和标准第三方RFB回归是终态证据。 |
| [ADR-0007](../adr/0007-four-integration-runtime-architecture.md) 与 [ADR-0008](../adr/0008-stage02-human-approved-architecture-decisions.md) AR-04 | Core与Qt对象/具体协议隔离、Runtime拥有目标适配，四个前端平等，精确Kit的既有Qt Private内部例外不扩大。 | 不把原生实现、测试factory、Core虚表或Qt/QObject/C++容器变为公开扩展ABI。P01使用已审版本化纯 C 控制接口；P02沿Runtime原本组合点显式注册。首期不要求四入口各自新增注册界面，不凭控制夹具声称产品有第五入口或跨Qt-major二进制兼容。 | 保留已发布头/链接符号与用户构建路径；实际安装SDK必须关闭测试导出，检查公开头、包、动态库符号/依赖、外部纯C消费；已发布API/ABI不得被测试替换或私有类型污染，必要新增中立接口只限获实施授权的精确范围。 |
| ADR-0008 H-02/D-02/D-08、强制契约1–3以及公开 [撤权裁决](https://github.com/skawu/HyRemote/issues/1041#issuecomment-7092458004) | 监听之前可信准入、同Scope默认独占控制且现场优先；输出过滤、权限按作用域；现有标准RFB配置/安全与未来部署机制区分；无信任时拒绝，认证失败不能降级。 | P01/P02 进行 CONTROL-only 候选验证，缺必需数据表及真实验证机制时不允许开放外部监听、发像素或注入输入；不得借新中立接口扩展设备授权、默认端口、默认密码、TLS、控制策略。真实远程行为须随后经独立 P03–P06、真实授权与资格验证。 | 短表、未知major、空函数、缺能力、错误平台、不可用提供方均拒绝且无监听；无用户数据。保持实际Host T0/T1/T2定义，终端呈现证据单列；既有预算不放宽，候选约束不替代真实峰值。后续安全负例与回归须观察实际监听、输入与输出，不凭返回值认定。 |
| [现行路线图](product-version-delivery-roadmap-2026-10-23.md) V0.3.9.0 行与 V0.3.8 并行许可 | 公共组件独立使用与现行Qt Kit、版本、发行资格维持；技术准备并行不自动激活 train。 | 仅拟在实际 P01/P02 受控实施授权后形成非产品开启的工程候选；产品 V0.3.9.0 目标、ABI v1.0 与安装实物资格是三个不同事实。各平台先独立证明，禁止凭 Word/PR/CI 声称实际扩展支持。 | 不改变现有机读 release train、compatibility、版本号或发布文档；不申请正式发行。本期受控候选可撤回功能分支/未交付构件，无迁移旧版用户配置的要求。 |

## 2. 当前源码接线核对（不是实现）

以下定位均在上述实际 `develop`，与批准的接口设计相符：存在扩展接线的内部位置，但**还没有正式中立装配接口**。

| 位置 | 已有证据与首期禁止事项 |
| --- | --- |
| [Core Session](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/core/include/hyremote/core/session.hpp#L209-L246), [Transport](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/core/include/hyremote/core/transport.hpp#L48-L69) | 已有配置、取消、停止、非阻塞和回调结算合同；不修改Core公开虚表、不新增Session，不以停止事件替代实际退出。 |
| [Runtime装配](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/runtime/src/hyaccessinstance.cpp#L1858-L1911) | 当前创建标准后端，失败先返回，再构造同一Session；保持失败不开放服务的边界，不新增第二套根对象或采集线程。 |
| [内部工厂](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/runtime/src/detail/hycomponentfactories_p.h#L51-L68), [Runtime构建](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/runtime/CMakeLists.txt#L163-L179) | 测试启用控制私有导出，内建RFB可按现有构建开关选择；不得将内部测试替换点、临时导出或无后端的测试构建当正式SDK。 |
| [消费包配置](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/cmake/HyRemoteConfig.cmake.in#L37-L57), [现有 qmake 路径](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/hyremote.pro) | 已有Qt代际隔离与合法Qt5/qmake、Qt6/CMake接入；不能使已发布独立RFB消费路径依赖新扩展，不能推定跨Qt代/编译器或所有四接入支持。 |

## 3. 有限 Gate-I 建议对象及实际验收入口（未授权）

最小受控切片只包含 P01/P02，依次完成已审控制平面 v1.0 的正式候选声明、按实例的可信显式装配和内部非监听契约提供方；不进入 P03–P06 数据/输入运行，不新增真实服务监听、对外扩展支持、动态装载、并发双后端或发布。公开SDK安装候选与纯C消费需以独立测试安装前缀核实新增中立接口和旧ABI兼容；不是已发布SDK。

| 实施后检查 | 证据边界及失败出口 |
| --- | --- |
| 精确布局/签名、共同版本、短表/错版本/错Kit/空函数/未知能力 | 纯C外部实际编译和消费、安装头及符号/依赖回验；坏配置不会进入实际监听路径。未通过则保留原基线与失败报告。 |
| 无提供方/显式错误提供方/两实例隔离/启动失败 | 同一Runtime事实、无提供方不引入依赖；RFB默认实际握手和受权基本路径保持；显式错误拒绝，无 socket、无数据、无隐式回退。两个实例不能互相污染控制生命周期。 |
| 取消/晚回调/线程和实际引用 | 真正运行中的并发起停和错误回收，按Host及提供方实际账本确认；未结清必须保持隔离，不强行销毁，不宣称卸载。 |
| 既有公开入口与资格 | 现有 C++/QML/Generic/QPA、标准RFB、Qt5/qmake与Qt6/CMake的适用独立消费回归按真实风险范围执行，不重复已证无关矩阵。不扩大已发布支持，不以模拟提供方证明完整产品。 |

实际拟采用验收的首个新增资格为 Windows x64 MSVC Qt6.8.3；Qt6.12.1、Linux GCC x86-64分别取得资格，Qt5默认路径回归不等于扩展资格。全部新增P01/P02实际行为及安装ABI目前 NOT_RUN。

## 4. 准入、提交与边界

- 本附录是待审勘误候选，仅把现有产品设计原则映射到公开仓，不能替代任何上位正式文档自身的受控编制、逐原子签收和最终 Human 冻结决定。没有公开仓对私有仓的依赖或私有协议实现。
- 本期可以明确请求 **限定 P01/P02 的有条件技术冻结**，其条件是核对原正式设计源与公开 ADR 旧/新条款一致、审查未触及的既有约束保持、后续义务仍保留，并由 Human 明确签收本精确候选；不得将此表当作整个产品 Gate-D 已完成。需求/任务/验收由禅道对应 SR123 管理。
- Gate-I 必须另行明确实际首切片、精确届时 develop、正式实现准入、可执行WBS及人员/迭代容量、一次必要质量门禁与实际证据。无真实条件不能编造或启动任务；其他已授权研发不受牵连。Github PR/CI 不能替代冻结、开工或产品发布裁决。
