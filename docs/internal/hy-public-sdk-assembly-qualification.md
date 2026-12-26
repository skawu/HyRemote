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

## A01/A02 联合审签附件：控制平面 C ABI v1.0 候选

**范围与裁决。** SR123 的产品要求已通过；本节连同前文是一次完整技术选型候选，不是已经冻结的正式头文件。提案为可信、与宿主同进程且同平台 ABI 的单实例显式静态注册（应用链接本身已校验的提供方，向本实例传入查询入口；Public SDK 无可选实现链接依赖）。允许将来另审显式路径的签名动态模块，首期不自动发现或装载 DLL/SO，也不承诺多后端。P01/P02 确定可选装配的控制平面；后续 P03 会话身份、P04 帧/敏感覆盖、P05 lease/Guard/慢端预算、P06 输入拥有权分别以独立版本化数据表接受审签，不用此控制表虚构真实协议支持。首期仅内部契约验证的提供方不允许开放对用户的监听。真实可选后端通过适用数据表、宿主授权策略、安全和资格门禁后才可启用。已有标准 RFB 不受该开关影响。

### 1. 确定接口表和字节布局

以下为**拟发布声明样式（文档示意，不是源码或最终 ABI 冻结）**。首期只审 x86-64 小端、8 字节函数/对象指针，Windows x64 平台 C ABI（MSVC，声明 `__cdecl`）、Linux x86-64 System V ABI（无额外调用约定）；自然对齐，不使用 #pragma pack、编译器 enum、bool、size_t、Qt 或 C++ 容器。整数以 stdint.h 固定宽度表示；32/64 位不得互换；所有保留位必须为零。表头固定 16 字节：size@0/u32、major@4/u16、minor@6/u16、kind@8/u32、reserved@12/u32，按所属 ABI 的字节布局解释而非网络序。表头对齐4，含 64 位值或函数指针的结构对齐8。C++ 调用入口以 extern "C" 包裹，不允许异常越过边界；这些尺寸与偏移是本次评审的验收值，后续实施需在实际编译器上 static_assert 及外部纯 C 独立消费证明。

```c
#include <stdint.h>
/* HY_CALL = __cdecl on Windows x64, otherwise empty on proposed Linux x64. */
typedef int32_t HyResult;
typedef uint64_t HyRun;       /* provider-owned opaque token; 0 invalid */
typedef uint64_t HyInstance;  /* host-owned opaque token, 0 invalid */
typedef uint64_t HyLease;     /* host-owned immutable storage lease; 0 invalid */
typedef struct {
    uint32_t size; uint16_t major; uint16_t minor;
    uint32_t kind; uint32_t reserved;
} HyHeader; /* 16 */
typedef struct {
    uint32_t size; uint32_t reserved;
    uint64_t advertised_caps;
    uint32_t max_queued_frames; uint32_t max_leases;
    uint64_t available_tables;
} HyCapsV1; /* 32 */
typedef struct {
    uint32_t size; uint32_t flags;
    HyInstance instance;
    uint64_t epoch; uint64_t required_caps;
    uint32_t max_queued_frames; uint32_t max_leases;
    uint32_t stop_budget_ms; uint32_t reserved;
} HyPrepareV1; /* 48 */
typedef struct {
    uint32_t size; uint32_t kind;
    uint64_t epoch; uint64_t sequence; uint64_t session;
    int32_t code; uint32_t flags; uint64_t value;
} HyEventV1; /* 48 */
typedef struct {
    uint32_t size; uint32_t state;
    uint32_t callbacks_inflight; uint32_t threads_inflight;
    uint32_t leases_held; uint32_t listeners_open;
    uint64_t epoch;
} HyStopInfoV1; /* 32 */
typedef struct {
    HyHeader h;
    HyResult (HY_CALL *post_event)(HyInstance, const HyEventV1 *);
    HyResult (HY_CALL *release_lease)(HyInstance, uint64_t epoch, HyLease);
} HyHostV1; /* 32 */
typedef struct {
    HyHeader h;
    HyResult (HY_CALL *inspect)(HyCapsV1 *);
    HyResult (HY_CALL *create)(HyInstance, const HyHostV1 *, HyRun *);
    HyResult (HY_CALL *prepare)(HyRun, const HyPrepareV1 *);
    HyResult (HY_CALL *query_table)(HyRun, uint32_t kind,
                                  uint16_t major, uint16_t minor,
                                  const HyHeader **);
    HyResult (HY_CALL *start)(HyRun);
    HyResult (HY_CALL *request_stop)(HyRun);
    HyResult (HY_CALL *poll_stop)(HyRun, HyStopInfoV1 *);
    HyResult (HY_CALL *destroy)(HyRun);
} HyProviderV1; /* 80 */
typedef HyResult (HY_CALL *HyQuery)(
    uint16_t requested_major, uint16_t max_minor, const HyProviderV1 **out);
```

| 对象 | 精确 v1.0 最小布局与检查 |
| --- | --- |
| Host kind 1，Provider kind 2 | Host size≥32（指针偏移16、24）；Provider size≥80（8个指针偏移16/24/32/40/48/56/64/72）；本候选中全部函数非空且版本1.0。单一 `HyQuery` 对不匹配 major 返回 ABI_MISMATCH，输出空；允许 minor 取双方较小且经过定义的一版，未知未来尾部只在共同版本内忽略，绝不按编译期 sizeof 盲拷整表。禁止用返回指针访问小于头或共同版必需尺寸的区域。 |
| HyCapsV1（输出32） | 输入 size@0=32、reserved@4=0；输出 caps@8、max queued@16、max leases@20、tables@24；输出容量由调用者提供，提供方不得越界写，失败不读部分输出；未实证的能力位为0。 |
| HyPrepareV1（输入48） | size@0，flags@4，instance@8，epoch@16，required_caps@24，queue@32，leases@36，budget@40、reserved@44；flags 首期0；stop_budget_ms 候选范围100–30000（默认2000，仅候选新提供方，不修改内建RFB退出规则），控制平面夹具 queue/leases 必须为0，实际产品的正数上限不得超过双方协商及P05批准预算；只读借用到本次调用返回，保留值需显式复制；该表没有密码、证书文件、设备目录或 Qt 对象。 |
| HyEventV1（输入48） | size/kind@0/4、epoch@8、sequence@16、session@24、code@32、flags@36、value@40；属于宿主作用域的 epoch + sequence，控制事件 session=0、flags=0。接收者按值拷贝，指针仅调用内有效。 |
| HyStopInfoV1（输出32） | size/state@0/4、callbacks@8、threads@12、leases@16、listeners@20、epoch@24；只提供本次一致快照，非多个独立读数拼接。首期 stop 结算要同时满足宿主自己的 callback/lease 账本和提供方的真实退出事实。 |

`HyQuery` 由显式注册传入本实例的宿主控制线程，不是动态链接器自动查找的公共入口名；每次实例创建获得新的非零 Host token；每次 create 获取专属 Run token，每代 prepare 获取宿主生成的非零 epoch（同一实例不重用，计数溢出就拒绝新建），不得从指针推导 ID 或跨实例共享资源。create 的 Host 表、query 的 Provider 表和 query_table 的扩展表均是各自创建方持有、不可变、到所有相关调用安全结算为止；Provider 表应在注册生命周期内稳定。调用者提供输出 buffer，不跨边界 free；成功 create 才可持有 run，失败必须 out=0 并由提供方清理局部资源。destroy 只在安全结算后调用一次；成功即废止 token。禁止以任意内存指针永久替代 handle；该契约保证合作的受信任提供方，不声称能隔离任意恶意本机代码。

### 2. 能力、状态和错误（候选值固定，后续不重解释）

| 编号/位 | 定义与宿主判据 |
| --- | --- |
| capability bit0 = CONTROL | 必须；仅控制 ABI、prepare/stop/回报，不意味着能传输产品画面。 |
| bit1 = SESSION、bit2 = PROTECTED_CPU_FRAME、bit3 = LEASE_GUARD、bit4 = INPUT | 分别为数据表 kind 3/4/5/6 的能力声明；available_tables 的 bit(kind)（即 1ULL << kind）对应可查询 kind。所有其他位首期0。只有验证相应数据表真实共同版本、强约束/权限与契约测试后才接受位；未知 required_caps 或位/表矛盾拒绝准备。kind3–6 表内布局由 P03–P06 单独定义；本候选刻意不伪造格式或无意义占位函数。控制验证夹具仅 bit0、无监听/真实画面；实际远程画面至少 CONTROL+SESSION+PROTECTED_CPU_FRAME+LEASE_GUARD 并经宿主授权闭环，申请输入另必需 INPUT，缺一失败，不使用默认 RFB 替代显式选择。 |
| 返回码 | 0 OK，1 PENDING，2 WOULD_BLOCK；负值 -1 INVALID_ARGUMENT、-2 ABI_MISMATCH、-3 CAPABILITY_UNAVAILABLE、-4 POLICY_DENIED、-5 BAD_STATE、-6 STALE_EPOCH、-7 RESOURCE_LIMIT、-8 START_FAILED、-9 CANCELLED、-10 STOP_TIMEOUT、-11 INTERNAL_FAILURE。其余值按不兼容失败处理。固定值不可复用，宿主以自身 ErrorCode 归类（配置/不可用/启动/运行），不把提供方字符串或用户秘密透传日志；未满足加密/认证策略不能自动降级。 |
| control event | kind=1 START_FAILED，2 FATAL_FAILURE，3 RESOURCE_PRESSURE，4 STOP_ACK；前三项携带归类后的负值 code（压力可为 WOULD_BLOCK），STOP_ACK code=0 且 value=0；类型1/2使宿主撤销运行，压力仅用于有界调度，STOP_ACK 只是通知不是卸载证明。sequence 每个 epoch 从1递增，由提供方在同一有界事件入口串行分配和提交（避免并发先后颠倒造成合法事件漏报），重复/倒序、错误 instance/epoch 拒绝；64位溢出关闭该代次。session=0，不允许把控制事件充当真实已认证客户端。 |

| 实际状态 | 允许调用与转移 |
| --- | --- |
| Unregistered → Created | 本机授权且 ABI/适用平台已通过后 inspect → create。inspect 查询静态能力，不得开启线程或监听。create/prepare 仅配置与内存资源，不得对用户可达、曝光帧或输入；部分失败保留可清理 Run 或直接失败返回0。 |
| Created → Prepared | prepare 仅控制线程调用。Host 按 inspect → create → query_table → prepare 次序验证实例/epoch、必要能力与数据表、实际授权、队列/lease 限额后接受；query_table 在 Created/Prepared 状态使用，未定义扩展返回 CAPABILITY_UNAVAILABLE 与空表，失败不尝试其他提供方。配置只在 Stopped 更改，实际新启动重新 create/prepare。 |
| Prepared → Running | start 只有完成所有正式安全及外部能力准入才调用，返回 OK 后 Runtime 才发布 Running，且必须立即核实实际 listener/endpoint 等状态。受控内部测试模式可验证无监听的生命周期，不对用户发布 Running。任何失败或并发取消，立刻停接收新会话/帧/输入，撤销代次，进入 Stopping 并结算，不能留下可访问未授权服务。 |
| Running/Prepared/Created → Stopping | request_stop 非阻塞、幂等，任何状态（包括部分失败）可调用，先由 Host 关闭新活动准入并取消 epoch，然后提供方撤监听、停止 worker 与新 callback、回收所有资源。不得在 provider→Host 回调栈内同步 stop、join 或 destroy；控制线程可轮询原子快照 poll_stop（无网络等待），直到观察实际退出。进入 Stopping 后 post_event 除受控 STOP_ACK 均拒绝 stale epoch；旧代次 release_lease 只接受自己的仍登记有效 lease、幂等拒绝重复，不允许再 acquire 或输入。 |
| Stopping → Stopped / Quarantined | stop_info.state 使用 0 STOPPING、1 QUIESCENT、2 QUARANTINED；QUIESCENT 仅在四计数全零且无实际监听/线程、宿主 in-flight/lease 也清零时接受，才允许 destroy。预算到期返回 STOP_TIMEOUT，宿主保持隔离/拒绝输出，继续有界收口，不能证明退出则不再用该实例，不强制卸载。宿主拒绝继续发放数据/输入及授权；这不等于能强制恶意同进程模块关闭它自行开的网络资源，必须依赖受信任装配前提，不能把控制协议当操作系统隔离。Quarantined 内部状态映射当前公开故障语义，不改变已有 RemoteAccess ABI。 |

控制调用由宿主已有生命周期线程串行化；所有跨边界返回和错误转换必须无异常。provider worker 的 post_event 可并行进入宿主；宿主以线程安全、有界 admission gate 按明确序号入队，不在回调中调用提供方或操作 UI，普通事件队列不足返回 WOULD_BLOCK；资源压力可合并，致命/停止事件先在宿主实例的独立有界终态槽锁存、再通知控制线程，不因普通队列已满丢失。提供方停止事实另由 poll_stop 读回。copy 成功返回 OK 表示已接纳事件而非业务已完成。lease release 允许任意工作线程调用，实际回收仍由创建者按线程亲和性完成。不同实例互不阻塞、不共享可变注册状态；不新增 Core Session 或独立全局调度器。

### 3. 从真实 Runtime 映射到候选（现存差额和后续隔离）

- [Frame](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/core/include/hyremote/core/frame.hpp) / [Storage](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/core/include/hyremote/core/storage.hpp)：现有 immutable frame + shared storage anchor、damage Unknown/Full/Regions 与内容 PTS 不得损失。P04/P05 才定义跨界只读 CPU plane 和 lease 细表，先以有界 CPU packed帧、严格像素格式/尺寸/stride/长度、内容PTS 与 release 为最小候选；不发布裸像素指针、QImage、GPU handle 或任意 `std::shared_ptr`。执行输出保护后才发可选 lease：现有 [RFB 私有装饰器](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/runtime/src/transport/hyrfbtransport_p.h) 保证水印失败不输出，不能把尚未验证的可选适配器接到 raw capture 来绕过策略。P05 要证明 stop 后 lease 归还，Host 不得在 provider 尚持有时释放复用。
- [Input](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/core/include/hyremote/core/input.hpp)：已是 transport-neutral 输入，但包含 C++ optional/string 与多项约束，P06 使用独立定宽跨界表，保持 sourceViewport 像素坐标/DPR、逻辑键、UTF-8 文本不日志；由宿主确认授权有效及当前 session + epoch，再向原 input sink 交付。当前 RFB 私有认证配置/密码不可跨 ABI 回读，P03 具体身份及授权方式另审；单纯 provider 自报 connected 不意味着授权，实际加密与安全机制能力必须可证。
- [Runtime](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/runtime/src/hyaccessinstance.cpp#L348-L461)：现在 ClientCountingTransport 从 RFB 事件维护匿名人数/需求；不能直接把提供方 event 增减到宿主会话，而应在经授权且去重的身份账本内派生连接数。当前 Runtime 的真实 startup/cancel/stop 和单 Session 仍为最终权威；适配器仅接在原 Transport 组合处。控制层不得独立发网络、读 Host 秘密、采帧或向 UI 注入输入。

### 4. 首期资格候选及 A01/A02 审签出口

| 平台 | 提议与限制 |
| --- | --- |
| Windows x64 MSVC，Qt 6.8.3/CMake | 第一资格候选，现有 SDK Runtime 标准 RFB 支持为基线（需实际复核公开支持表，不提升新扩展资格）；先验纯 C ABI 编译/符号及同一 Kit 独立应用、可信显式注册、最低正反契约。 |
| Windows x64 MSVC，Qt 6.12.1/CMake；Linux x86-64 GCC，Qt 6.8/6.12 CMake | 第二独立候选，已有开发验证不表示可选 ABI 或整个 Kit 认证；每种真实编译器/runtime/Kit/架构须独立核符号、布局、消费者及故障语义，无资格不能宣称支持。Qt 6.12 Linux 已有的 canonical SDK 构建证据只支持当前同源开发基线。 |
| Qt 5.15.2/MSVC x64/qmake | 保持既有独立 RFB SDK 消费，必须回归默认、未配置扩展无依赖；C ABI 设计不引入 Qt，但首期可选接口资格单列 NOT_RUN，不承诺 Qt5 provider 或跨 Qt-major 混用；待真正同 Kit 构建/消费后扩大。 |
| ARM/ARM64、32bit、其他 OS/编译器、跨进程/跨架构、动态模块 | 不在首期资格；后续受控扩展有独立设计/验证入口，不排除成为产品路线目标。 |

A01 审签判据：确定单实例静态显式注册、无动态自动装载、现有 SDK 兼容边界和首期平台建议；A02 审签判据：接受上述明确布局、函数、能力/状态/错误与所有权/取消/线程模型，确认 P03–P06 各表仍独立设计并为实际运行硬前置。后续工程验收矩阵至少包括同平台纯 C 头布局与实际安装产物消费、未知 major/短表/缺函数/未知能力/错 Kit 拒绝，双实例单独生命周期、同步或并发取消、旧代次回调、重复 release、非零活动账本不得销毁、缺产品数据表不能监听，默认 RFB 独立四入口按原实际适用标准回归。复用源码既有测试与真实安装消费者；本轮完成设计源码对照，文档示意声明在云端 Linux x86-64 C11 语法及7个结构 sizeof、5个关键 offsetof 检查通过（不涉及产品 SDK、Windows ABI、符号/链接或真实行为）；所有新增正式 ABI/扩展产品测试 **NOT_RUN**。A04/A05 仍需单独批准实施范围及版本/资格、既有 Gate-D/Gate-I 不变。没有正式实施、签名动态装配、正式支持或发布授权。

顺序：先审签该装配和拒绝边界，再分解既有接口改动与实际消费验证；不先发布扩展契约，不改本期 SDK 基线、已在办候选或发行权限。

## P03：会话身份、宿主授权与撤权控制（独立设计增量，尚未审签）

**审查纠偏记录。** 未获批的 P03–P06 旧候选 `003cc798462e9c02734808dc82386e49a0aee79e` 对照 SR122 原验收发现独立View/Control撤权、Target/Scope/Grant与末端证据定义不全。本修订仅整改这些未获批章节，不追溯修改A01/A02获批原内容；下述是P03–P06整体待审候选。

**批准边界和目标。** A01/A02 原设计冻结于 `5bff6cb86a9537da1edf2192b20661e918b86846`，本节只追加协议中立会话表候选，不改变已批准内容、Provider/Host 控制表的布局或 v1.0 既有字段。P03 归属产品研发需求 SR122，依赖 P01/P02；首期服务仍在宿主既有唯一Runtime中，未选择可选后端时公开SDK标准RFB保持原语义。P03只定义 Host 权威会话/Target/Scope身份、独立View/Control Grant、权限代次及撤权的接口与状态；不规定具体远端身份认证协议、商用身份服务、密钥交换、网络发现或新加密方案，不把匿名RFB会话当个人身份。正式产品可选后端运行必须另有可信实际验证机制和P04–P06适用数据表，A04/A05及Gate-D/Gate-I仍为实施/版本门禁。

### 1. 实际生产差额（同源 develop@5985feb5）

| 代码证据 | 保留不变量与P03差额 |
| --- | --- |
| [RFB 安全配置启动](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/runtime/src/hyaccessinstance.cpp#L1310-L1396) | Host在建立传输前验证安全profile和凭据配置；未实现的加密模式确定性拒绝，不回退未加密/无认证。当前受信RFB实现内部使用专用配置及验证机制，不能把密码、文件路径、私有身份对象或其配置类型暴露成公共ABI。 |
| [RFB 3.8安全协商](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/runtime/src/transport/hyrfbtransport.cpp#L1289-L1373) 与 [ServerInit/Normal](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/runtime/src/transport/hyrfbtransport.cpp#L1642-L1677) | 只有实际完成配置要求的安全协商、ClientInit和正常阶段后才匿名计“已连接”，错误版本或认证不进入正常会话；握手中的半连接不得算有效客户端。现有IP/Socket状态、连通性或Provider自报事件不是通用Host身份授权。 |
| [有界客户端/断连](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/runtime/src/transport/hyrfbtransport.cpp#L991-L1083)、[输出保护失败处理](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/runtime/src/transport/hyrfbtransport.cpp#L891-L925) | 当前每客户端在受信实现内持有Socket和输入状态，断连或输出保护失败释放已按下键鼠、清会话后才报告断开；P03不能允许新Provider只报告关闭而不结算数据/输入/资源。 |
| [共享计数层](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/runtime/src/hyaccessinstance.cpp#L348-L461)、[Host stop](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/runtime/src/hyaccessinstance.cpp#L1408-L1458) | 当前匿名ClientConnected/Disconnected增减聚合计数、驱动需求，Host stop先取消运行意图/监听恢复；可选后端需按Host授权会话账本派生唯一计数及实际需求，禁止另设Runtime或将未授权、重复、旧代次事件计入。显式stop后旧凭据/证据/消息不能复活会话。 |

### 2. P03 v1.0 表：身份不是认证凭据

保持A01/A02的 `HyHeader`、`HyResult`、`HyRun`、`HyInstance`、调用约定、x64自然对齐及既有返回码。下列为独立候选声明，非产品头文件。Provider查询 `query_table(run, kind=3, major=1, minor=0)` 获得 `HySessionProviderV1`；Host作为控制线程在create之后、prepare之前调用bind一次，由Host实际预选注册的唯一Target/Scope并随bind传入其opaque ID（仅当前Run受信本机Provider可见，不提供未授权远端的目标枚举；首期固定一Scope），为该Run注入 `HySessionHostV1`（kind=0x80000003 为Host侧表类型标识，不作为capability bit）。两表全部函数非空、版本1.0及最小尺寸检查通过才接受 SESSION 能力；任何缺表、错版本、短表、无可信Host验证器、无受保护输出或适用数据表时产品准备拒绝且不开监听。原控制表完全不变。

```c
/* Reuse the exact approved A01/A02 C scalar and header declarations. */
typedef struct {
    uint32_t size; uint32_t reserved;
    HyInstance instance; uint64_t epoch; uint64_t session_id;
    uint64_t target_id, scope_id;
} HySessionRefV1; /* 48; host-issued */
typedef struct {
    uint32_t size; uint32_t requested_rights;
    uint64_t channel_id; uint32_t flags; uint32_t reserved;
    uint64_t target_id, scope_id;
} HySessionRequestV1; /* 40; channel_id provider-local, never identity */
typedef struct {
    uint32_t size; uint32_t state;
    uint64_t epoch; uint64_t session_id; uint64_t policy_revision;
    uint64_t target_id, scope_id, view_grant, control_grant, view_epoch, control_epoch;
    uint32_t granted_rights; int32_t view_reason;
    uint32_t control_state; int32_t control_reason;
} HySessionDecisionV1; /* 96; host-authoritative snapshot */
typedef struct {
    uint32_t size; uint32_t state;
    uint64_t epoch; uint64_t session_id;
    uint32_t pending_io; uint32_t callbacks_inflight;
} HySessionPeerV1; /* 32; provider reports actual channel close for host settlement */
typedef struct {
    HyHeader h;
    HyResult (HY_CALL *begin)(HyInstance, uint64_t epoch,
                               const HySessionRequestV1 *, HySessionRefV1 *);
    HyResult (HY_CALL *request_admission)(const HySessionRefV1 *);
    HyResult (HY_CALL *read_decision)(const HySessionRefV1 *, HySessionDecisionV1 *);
    HyResult (HY_CALL *activate)(const HySessionRefV1 *, uint64_t view_grant, uint64_t view_epoch);
    HyResult (HY_CALL *request_control)(const HySessionRefV1 *, uint64_t view_grant, uint64_t view_epoch);
    HyResult (HY_CALL *note_peer_closed)(const HySessionRefV1 *, int32_t reason);
} HySessionHostV1; /* 64 */
typedef struct {
    HyHeader h;
    HyResult (HY_CALL *bind_host_session)(HyRun, const HySessionHostV1 *,
                                         uint64_t target_id, uint64_t scope_id);
    HyResult (HY_CALL *request_revoke)(HyRun, const HySessionRefV1 *, uint32_t rights,
                                       uint64_t revoked_grant, uint64_t revoked_epoch, int32_t reason);
    HyResult (HY_CALL *poll_peer)(HyRun, const HySessionRefV1 *, HySessionPeerV1 *);
} HySessionProviderV1; /* 40 */
```

| 布局项 | 具体检查 |
| --- | --- |
| Ref48 | size@0、reserved@4、instance@8、epoch@16、session_id@24、target_id@32、scope_id@40；均为Host在真实运行登记的非零作用域标识，绑定被授权且仍存活的Target/Scope，不可由Provider铸造。全部读写按五元Ref、真实Run和当前代次核验，不以指针、IP、显示名或channel_id代替身份。 |
| Request40 | size@0、rights@4、channel_id@8、flags@16、reserved@20、target_id@24、scope_id@32；flags/reserved=0，channel_id为该Run串行非零关联标识，不是身份/认证。Target/Scope只能由Host已登记并在当前合法授权上下文中提供的opaque ID选择，不接受任意字符串或未获准枚举；未知、已销毁、错Scope一律拒绝。 |
| Decision96 | size/state@0/4、epoch/session/policy_revision@8/16/24；target/scope/view_grant/control_grant/view_epoch/control_epoch@32/40/48/56/64/72；rights/view_reason/control_state/control_reason@80/84/88/92。Host原子快照，policy_revision为内部总策略修订，View/Control各有独立非零Grant及单调Epoch；未获权grant=0，过期/撤回的旧Grant不可复用。总修订变化不应误杀未受影响的单项Grant。 |
| Peer32 | size/state@0/4、epoch@8、session_id@16、pending_io/callbacks@24/28；供Host查实际对端状态，Provider报告非最终Host授权/结算证明。 |
| 两函数表 | Host kind 0x80000003、size≥64、6函数偏移16/24/32/40/48/56；Provider kind3、size≥40、3函数偏移16/24/32。按共同版本表长访问，未知或短表fail closed，不跨ABI释放内存。所有输入结构只借用到调用返回，各输出由调用方提供，失败不得读部分输出。所有表与ref仅在所属Run生命周期内有效；跨实例、旧epoch、已关闭或未知ref不得重新授权。 |

### 3. Host权威与会话事务

- **身份账本与证据来源：** Host在 `begin` 成功时以实例/epoch签发非零匿名session_id，限定每Run的待决/有效会话数，任何重试按同一channel_id及相同请求去重（不创建第二ID，不把已关闭channel_id重启）。Host内部保留channel绑定与授权记录，必须由已登记、与本机已选信任策略匹配的验证器在独立Host掌控路径验证实际通道/握手/证据后写入。验证记录绑定本候选Ref、真实通道、安全策略/版本、当前代次及有效期限，并单次消费；Provider的连接通知、URL、匿名ID、自报“authenticated”、请求rights、自己生成的channel_id、裸远端声明、任意字符串均不是验证证据或认证票据。**此公共ABI刻意没有向Provider授予“认证成功”提交入口、密码或私钥查询、可信证据ID铸造接口。** 具体密码、TLS或其他身份验证实现留各自独立受审产品合同；若不能在真实应用中取得绑定到该通道的Host控制验证结果，则 SESSION 不得完成实际远程授权，不用本候选虚构认证机制。此设计是同进程可信Provider契约，不声称能抵御恶意宿主插件越过进程内隔离。
- **授权判定：** request_admission只请求Host首次决策，允许非阻塞PENDING，Host根据真实验证、注册Target/Scope与当前配置、输出保护、资源预算独立签发ViewGrant；仅View有效可以进入数据会话，ControlGrant需另一次明确请求（初始请求同时表达两者时也分别决策，必须如实反馈Control拒绝，初始Control拒绝且未有明示仅观察选择时不接受自动View激活；用户可显式以View-only开始新会话，避免信任Provider代用户确认。View已活跃时用户另行请求Control若失败则原合法View继续，不假称控制获批或降低安全模式）。Host ControlArbiter优先现场操作者，同Scope最多一名远程ControlOwner；叠加/冲突Scope视同同一仲裁组，其他不冲突Scope的独立控制只有实际批准和目标可隔离后才有资格。首期每实例只启用一个受控Scope，符合该不变量而不冒称多Scope资格。request_control仅对当前有效且Host已明确准入的ViewGrant/epoch、真实Host授权与实际P06字段有效，未知rights拒绝；本地物理操作、现场策略和业务联锁始终优先，不由远端或路由服务代替。缺可信验证器、证据无效/过期/重复消费、过时revision、未就绪数据面均拒绝，Host不把Provider返回OK视为Host已审批。认证拒绝、协议/网络失败、Host策略拒绝分别分类，不把网络失败等同密码错误，不输出凭据、证据内文或对端原始reason。
- **激活与计数：** read_decision返回Host原子快照，仅ViewGrant AUTHORIZED时可提出activate；Host在activate检查Ref、view_grant/view_epoch未变且有效、当前代次、实际安全通道就绪和后续数据表/Guard均已准入，原子转换ACTIVE。Provider只能在Host确认ACTIVE且该次权限仍有效时进入允许的数据传输：握手前不暴露画面、输入或敏感目标元数据。只有ACTIVE计入Host唯一匿名客户端计数和共享帧需求；授权待决、重复/旧事件、已撤权与已关闭不计数。授权时尚未进入ACTIVE不能请求实际frame lease；P04–P06在每次请求及真正投递之前以同一Ref、对应ViewGrant/ViewEpoch或ControlGrant/ControlEpoch做最终检查，而不是仅使用一次缓存的授权结果。
- **撤权与权限栅栏：** Host策略、现场输入优先、服务stop、输出保护故障或真实断连可触发不同权利的原子revoke。撤ViewGrant必须级联Control，分别使旧Grant失效并推进ViewEpoch/ControlEpoch，停止frame/输入准入，一次从计数和需求移除，再异步关闭该会话；撤ControlGrant（现场优先、焦点/联锁失效）只推进ControlEpoch、清输入owner及未完成输入，保留合法ViewGrant/ViewEpoch、有效计数与保护帧，不断连、不误停其他会话、不废止无关View缓存；request_revoke使用rights+已撤Grant/Epoch准确指明旧权限，View撤回应分别回收关联Control并结束通道。副本及异步投递在最终提交前核对应独立Grant/Epoch与Guard；已排队旧权限数据丢弃或完成允许的真实结算。Host生成匹配释放，直到实际目标释放确认才允许该Scope新的ControlGrant；禁止远端自报已清。已真正发送给远端的数据无法追回，撤权承诺从本地fence后不再准入/投递，不声称抹去远端历史。无实际可信协议和P05/P06栅栏证据时不发布“撤权已生效”资格。
- **安全收口：** request_revoke非阻塞、幂等，在控制线程调用，不在session Host callback中回调Provider。note_peer_closed只通知真实对端已断开及原因，Host随即撤权，且不等于已清全部资源。poll_peer返回 Provider所见真实channel状态及尚未结束的IO/callback，Host结合A02线程及本次Ref自身lease、frame/输入未完成账本和实际target输入释放结果方可Closed；超时Quarantined，拒绝该会话任何新活动但不得假完成、销毁仍被持有对象或强行卸载。单一Run最终停止仍满足A02实际所有计数(线程、回调、lease、listener)结算。Closed或Quarantined的ID不可复活，须重连新begin/新session/新证据。

### 4. 候选编号、状态、时序和预算

| 类型 | 确定候选值和边界 |
| --- | --- |
| rights | bit0 VIEW=1，bit1 INPUT/CONTROL=2（必须同时VIEW且P06获审/可用），0无权；未知位拒绝。ViewGrant与ControlGrant分别Host签发/拒绝，Control撤回不得误清View；同一Scope独占且现场优先，重新申请Control须显式请求、原Control真实释放结算和新ControlGrant/Epoch，不能复用旧授权。 |
| Decision.state | 0 PENDING（无权）、1 AUTHORIZED（已Host审查，未Active）、2 ACTIVE（唯一计数入口）、3 REVOKING（无权）、4 CLOSED（已结算，终态）、5 QUARANTINED（无权，安全收口未证实，禁止复活）。初始begin生成PENDING；PENDING失败、超期、断连、stop直接到REVOKING，不能伪造AUTHORIZED。任何失效从AUTHORIZED/ACTIVE进入REVOKING，只有实际结算到CLOSED，预算超时进入QUARANTINED。 |
| Control.state | 0 NONE、1 PENDING、2 GRANTED、3 REVOKING、4 SETTLED、5 QUARANTINED；View ACTIVE不蕴含Control GRANTED。Control撤回进入3，真实GUI释放后4，预算失效5（该Scope不再授新控制，View可合法保留）。 |
| Peer.state | 0 OPEN_OR_CLOSING、1 CLOSED_PROVEN（Provider确认本channel无未完成IO/callback）、2 UNCONFIRMED；异常状态拒绝。Provider不拥有最终Decision.state。 |
| reason | 0 NONE，1 VERIFIER_UNAVAILABLE，2 AUTH_REJECTED，3 POLICY_DENIED，4 STALE_OR_REPLAY，5 DEADLINE，6 TRANSPORT_LOST，7 RESOURCE_LIMIT，8 HOST_STOP，9 OUTPUT_PROTECTION_FAILED；其他未知以内部失败处理，保留A02 HyResult全部取值，不新增非协议中立错误数据。主动正常断开可reason=0，实际连接/安全故障应归类，不能把APP/网络拒绝改称AUTH_REJECTED；Provider只提供断开原因候选，Host只有掌握真实认证拒绝证据才可输出AUTH_REJECTED。 |
| 每Run实际限制 | 候选基础策略待决+有效+撤回中最多8个（参照当前公开RFB上限，单独可选配置更低，无法分配直接RESOURCE_LIMIT；不得因撤权中未清理而释放其资源槽位）；一个Run只允许一个channel_id→Ref，ID单调不重用，闭合ID不需保存无限墓碑，按该Run的单调channel序列的最大已接纳值及当前有界索引拒绝重放。分配请求必须由Provider绑定的串行短入口排序。默认Host待决/已授权未激活合计10秒，以Host单调时钟从begin开始，超期拒绝和清理；仅候选可选Provider，不覆盖内建RFB原阶段时限。关闭预算复用已审A02、不得强行清理；真实平台资格再测。 |

函数结果约定：begin只在Ref与待决账本实际创建成功时返回OK，同一请求的有界重试允许返回同一仍有效Ref；request_admission返回PENDING表示已提交决策、OK也只表示已接受请求（必须read_decision），read_decision成功返回OK与当前一致快照。activate在Host已确认ACTIVE且传入view_grant/view_epoch未变时返回OK，同一Ref/Grant/Epoch重复仅幂等成功；request_control只代表Host已受理、后续read_decision查独立ControlGrant/状态；否则按实际权限/版本/状态返回A02错误，失败不产生计数。note_peer_closed接受已关联Ref的实际断开通知后返回OK并触发Host撤权，已进入撤权的重复通知不重复结算；旧epoch不重新激活。request_revoke仅按指定旧Grant/Epoch与rights幂等收回对应权限；Control-only不关合法View通道、不等待View lease；View撤回级联Control才关闭整个通道。poll_peer是通道关闭的有效快照，不用于伪造Control释放完成；Control结果由P06实际目标账本证明。所有非OK必须按A02定义处理，输出buffer不得在失败时读取。

时序：bind并验证接口/能力/可信验证器 → begin(PENDING，无权) → Host掌握的真实验证与request_admission → AUTHORIZED（不可发frame/input） → activate(真实链路已就绪且当前ViewGrant/ViewEpoch) → ACTIVE。Control另经request_control→独立Grant；仅Control撤回应原子关Input、回收旧输入与Owner、保持View ACTIVE，只有Control真实结算后新授权。View撤权/对端断连/失败才级联Control → 原子fence（无权、去计数）→ Provider request_revoke/poll_peer → Host和Provider的资源/输入双重真实结算 → CLOSED；不能证实则QUARANTINED。Host session函数由Provider worker非阻塞进入线程安全的有界账本，输出来自单次锁或一致快照；不得阻塞网络或等待控制线程/用户，返回PENDING后有限轮询或经内部事件唤醒，避免忙等。Host动作调用Provider仅在外层串行控制路径，不在callback/锁内重入。运行代次/版本/fence的顺序先于任何业务数据，Ref只标识会话不等同授权或认证凭据。

### 5. P03审签验收与后续依赖

既有产品设计批准语义仅作公共中立边界来源：[H-REVOKE/A、现场优先与RFB兼容决策](https://github.com/skawu/HyRemote/issues/843#issuecomment-6646988698)及历史公共Framework审查中设备侧Target/Scope与独立View/ControlGrant的约束；此处不复制任何协议实现、商业设计细节。P03独立设计出口是审查Ref签发、可信验证器权威、权限状态/撤权与会话容量、表及线程合同的完整性；不要求把P04帧格式、P05Guard契约、P06输入映射或正式身份验证机制偷做成占位实现。后续实际P03验证至少包含：合法可验证通道完整Pending→Authorized→Active→Revoking→Closed；匿名/错误/已过期证据、无验证器、伪造Provider自报、重复session/旧epoch/ref、跨实例、过时Grant/Epoch、跨Target/Scope、半开状态与容量耗尽均不得计数/输出；单独撤Control和现场优先必须令远程输入停止但合法View/计数保持，撤View必须级联Control；未配置依真实公开RFB的既有正反认证及独立安装路径回归；缺合格P04/P05/P06适用数据表无监听；撤权后无新frame/input及安全结算，由P04–P06接续真实契约和适用测试。不允许只靠PoC或虚构验证器宣称已具产品身份授权/公网能力。设计检查：将冻结A01/A02与本节的文档示意C声明组合，在云端Linux x86-64 C11的语法检查、P03修订的6个结构sizeof与6个关键offset断言（纳入最终联合21/23检查）均通过；这不是产品源码、独立安装SDK、Windows ABI或真实鉴权/撤权行为证据，正式实现测试均NOT_RUN。冻结A01/A02证据保持不变。本节仅为新增技术审签候选。

## P04–P06：保护画面、交付Guard与宿主安全输入（联合独立审签候选）

本增量归属 SR122，接续本次共同修订后的P03；历史 `58420ae4e130e62f7b5cb667c7ec7e42f73d966f` 已被本次联合审查候选替代；仅 A01/A02 获批字节保持不变。首期仅受信同进程、显式登记、单实例单传输后端，平台/Kit资格方案沿已批准A01/A02；不引入协议、商业实现、GPU跨ABI、终端硬件性能承诺或新无条件支持配置。下列 C 声明均为设计文档示意，沿 A01/A02/P03 已定义的类型、x64自然对齐、共同版本/表长检查及 HyResult 值；不是产品头文件。实际用户远程会话只有在 P03 的真实Host验证器及本节适用表、实际安全契约、正式安装/Kit资格均满足才能启用。不能用签名/PoC/静态布局结果替代上述真实资格。

### 1. 真实生产路径与必须保留的不变量

| 现有源码（精确 develop@5985feb5） | 设计映射/不足 |
| --- | --- |
| [RemoteFrame](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/core/include/hyremote/core/frame.hpp) / [FrameStorage](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/core/include/hyremote/core/storage.hpp) | 当前immutable storage anchor允许最后引用在任意线程释放，裸plane pointer不能超出storage寿命；PTS是内容时间，requestTime仅诊断；damage Unknown/FullFrame/Regions空列表不可混用。跨界不传C++对象，Host须掌握真实storage与租约。 |
| [水印帧装饰器](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/runtime/src/detail/hywatermarkframedecorator.cpp) / [RFB served frame](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/runtime/src/transport/hyrfbtransport.cpp#L804-L866) | RGBA plane宽高/stride/bytes验证、合成后独立不可变存储、失败拒绝输出；源damage不再代表合成像素，现RFB按实际served picture重新比较。可选后端不能接到raw capture，也不能自行宣布掩膜或水印已生效；公开默认RFB不因本设计退化。 |
| [Transport](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/core/include/hyremote/core/transport.hpp) / [Runtime计数及需求](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/runtime/src/hyaccessinstance.cpp#L348-L461) | existing `enqueueFrame` 必须bounded/nonblocking，Core容量为waiting+dispatch持有；传输侧另负慢端/排队责任。Host可选保护处理沿唯一Runtime受控有界工作，不另起Core Session或全局capture调度器。 |
| [中立输入](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/core/include/hyremote/core/input.hpp) / [Core输入投递](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/core/src/hysession.cpp#L468-L500) | source pixel grid、DPR仅元数据、逻辑键与UTF-8文本分离；Core的sink->post不是实际GUI事件已交付，不能用此计数关闭输入撤权。 |
| [RFB键鼠持有与释放](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/runtime/src/transport/hyrfbtransport.cpp#L1832-L1907) / [共享输入队列准入](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/runtime/src/detail/hyinputmailboxadmission_p.h) | 现RFB跨客户端按持有计数释放，正常队列64、受保护释放储备136；保留其默认公开行为。首期可选输入采用Host单一owner（多owner扩展另审），必须从实际已交付的持有账本完成释放、不能盲发任意释放或报告已清零。 |

### 2. 共同注册、会话/代次/保护版本和前置

| 表 | 提议 v1.0 准入 |
| --- | --- |
| Provider FRAME kind4（cap bit2） | query_table 返回 Host→Provider frame offer 表；只接收 P04 保护完成的 metadata+唯一lease，不直接拷出raw图像。必须与Guard kind5共同验证。 |
| Provider GUARD kind5（cap bit3） | 提供按Ref绑定Host Guard、撤回pending与真实使用读回；绑定Host表kind 0x80000005，Host侧kind不作为能力位。借用现有 A02 Host release_lease 回调，旧控制表尺寸不变。 |
| Provider INPUT kind6（cap bit4） | Host→Provider bind_host_input，注入Host表kind 0x80000006。只在P03明确请求INPUT、真实Host互斥owner和目标释放机制可用时启用；视图仍必须有SESSION/FRAME/GUARD。 |
| 调用顺序 | A02 inspect/create → query各所需表并检查header/kind/签名/size/能力位一致 → bind P03/P05/必要P06 Host表（同Run，生命周期内immutable、不得跨实例）→ Host根据P03真实验证器、输出保护、适用输入目标、资源预算验证prepare/start。任一必要表缺失、未知major、短表、错误Kit、无Host保护或真实授权，显式选择fail closed/offline，不回落RFB。未选择可选后端仍走既有内建RFB。 |

Ref使用P03五元组，P04/P05按当前ViewGrant/ViewEpoch查权，P06按ControlGrant/ControlEpoch及其关联有效ViewGrant查权；不得用总policy_revision的任一变化粗暴失效无关权限；viewport_revision由Host按规范化画面几何及实际目标变化或来源Unavailable/恢复的输出基线切换生成非零、递增且不重用；每个epoch内每Run的offer_seq、lease_id、guard_id分别由Host唯一发行且不跨Ref重复；输入sequence按Ref由唯一Provider入口串行接纳，不从指针/时钟推断ID。防重放检查绑定Run/Ref/epoch/当前权限版本，计数溢出拒绝新事务并重建新代次。只允许当前有效Host授权和对应保护数据；政策/目标变化先撤权和fence，不假设旧frame缓存自动合规。

### 3. P04：保护后的 CPU 帧表与真实像素契约

Host在现有Runtime的数据边界先完成：源storage/尺寸/格式/布局/PTS合法检查 → 在目标对应物理像素坐标系上归一化旋转镜像及透明度 → 按Host实际选定保护策略（敏感区域覆盖、输出限制及水印）进行合成 → 产生不可变的最终CPU storage → 按最终保护像素及相同policy/viewport比较或退化为整帧damage → 再签发Ref绑定的offer/lease。若策略明确“不需要”某项保护才允许省略；策略缺失、坐标不确定、区域越界/溢出、转换/掩膜/水印失败不能输出未保护帧，禁止传原始plane或仅提示警告。掩膜覆盖先完成，后水印只可叠加自身允许的文字，不得读取或恢复被覆盖区域；保护后的CPU每像素alpha必须不透明、RGB不保留原敏感色值，紧密行无源padding/未初始化字节。若Host尚未具备真实敏感区域权威或所需策略不能执行，则该配置未资格并拒绝可选运行、不得以当前RFB的水印能力冒称已有完整敏感屏蔽。

```c
typedef struct { uint32_t x, y, width, height; } HyDamageRectV1; /* 16 */
typedef struct {
    uint32_t size; uint32_t flags;
    uint64_t epoch, session_id, view_grant, view_epoch, frame_id;
    uint64_t offer_seq, viewport_revision, pts_ns; HyLease lease;
    uint32_t width, height, stride, pixel_format, alpha_mode;
    uint32_t damage_kind, damage_count, pts_source, dpr_num, dpr_den;
    uint64_t bytes; const HyDamageRectV1 *damage;
} HyProtectedFrameV1; /* 136 */
typedef struct {
    uint32_t size, state;
    uint64_t epoch, session_id, view_grant, view_epoch, viewport_revision, source_frame_id, offer_seq;
    uint32_t reason, reserved;
} HyFrameStatusV1; /* 72 */
typedef struct {
    HyHeader h;
    HyResult (HY_CALL *offer_frame)(HyRun,const HySessionRefV1 *,
                                    const HyProtectedFrameV1 *);
    HyResult (HY_CALL *offer_status)(HyRun,const HySessionRefV1 *,const HyFrameStatusV1 *);
} HyFrameProviderV1; /* 32 */
```

| 布局/编码 | 固定候选值 |
| --- | --- |
| Frame136 | size/flags@0/4；epoch/session/view_grant/view_epoch/frame_id@8/16/24/32/40；offer_seq/viewport_revision/pts_ns/lease@48/56/64/72；width/height/stride/pixel_format/alpha_mode@80/84/88/92/96；damage_kind/count/pts_source/dpr_num/dpr_den@100/104/108/112/116；bytes@120、damage pointer@128。flags及未知位0；frame_id为实际Core接受的非零内容身份，offer_seq另标识本次交付；Ref另绑定实际Target/Scope，Host不得以时间/地址代替。 |
| FrameStatus72 | size/state@0/4，epoch/session/view_grant/view_epoch/viewport_revision/source_frame_id/offer_seq@8/16/24/32/40/48/56，reason/reserved@64/68；state=1 Completed（实际新采集完成，与offer_frame的有效内容身份对应，不能用缓存重复伪造新完成）、2 Unchanged（有可信当前同策略保护像素/身份且确无变化，保留最后实际源身份，不新签frame/lease或PTS）、3 Unavailable（来源/保护/目标暂不可用，source_frame_id=0，不伪造Completed、不补旧图；停止该Scope发帧、失效delta基线、接收端遮蔽旧画面，同时Host提升viewport_revision并禁止该旧viewport的map/Guard，撤销旧待发保护帧，终端按同一真实可信状态通知遮蔽旧图；恢复后只能真实新保护完整基线，不伪造重新认证或控制撤销）。未知状态/原因拒绝。offer_status为状态变化的非阻塞通知，非画面或呈现ACK；真实frame关联状态、offer_seq与源身份必须一致。 |
| 像素与几何 | 唯一首期格式 pixel_format=1 RGBA8888（内存R,G,B,A，每像素4字节）、alpha_mode=1 OPAQUE，width/height正值、stride=width*4、bytes=stride*height，以64位checked multiplication并核宿主实际内存/预算；Host输出upright像素及与之匹配的viewport，不传裸GPU或底层原始storage。DPR为正的约化有理数num/den（1..65535），只做元数据；坐标真实width/height权威。不能安全表示转换后的几何时拒绝。 |
| PTS / damage | PTS始于本Host monotonic域，pts_ns为相对Run建立时选定的Host monotonic共同零点的内容ns（零点不得在当前Run内重置）；source=1 completion、2 render、3 presentation，合法源时间若早于共同零点或无法无损表示为非负ns则拒绝。不能用request time冒充内容；offer_seq不由PTS排序。damage_kind=0 Unknown、1 FullFrame、2 Regions；前两种count=0/pointer=NULL；Regions count=0准确表示完成可比的最终画面无变化（pointer=NULL），大于0必须每个rect正宽高、在目标边界内、checked x+width/y+height，最多256个；比较不足、保护/geometry变化或超限使用FullFrame，未知不得被解释成不变。 |
| 借用及资格 | frame描述/rects只借用到offer_frame返回；Provider只能复制经保护的metadata，FrameProvider header最小32、函数@16/24。它没有raw buffer入口。共享相同policy/viewport保护产物只允许Host内部复用immutable同一storage，仍为每个有效Ref单独计lease/guard/权限；不同Target/Scope、ViewGrant/保护Epoch、实例或代次不得复用；新ViewGrant/保护变更必须丢弃旧Delta、从新的安全Full基线恢复。真实敏感覆盖边界、帧几何/PTS/damage、保护前后对比及故障拒绝属于正式测试，尚非通过。 |

offer_frame由既有有界Runtime数据接线调用，Core dispatch不等待掩膜/编码/网络/GUI。若保护处理无法在已有线程受控完成，Host使用有界本实例处理队列（不另建采集Session），对慢端丢弃旧waiting保护候选并优先新画面；不能在Core dispatch上阻塞等待工作线程。frame状态另由P05 ledger保护，P04不承诺显示/时延或物理呈现。

### 4. P05：只读 lease、最终交付 Guard 与真实撤权结算

```c
typedef struct {
    uint32_t size; uint32_t flags;
    HyLease lease; uint64_t bytes; uint32_t stride, reserved;
    const uint8_t *data;
} HyMappedPlaneV1; /* 40 */
typedef struct {
    uint32_t size; uint32_t flags;
    HyLease lease; uint64_t epoch, session_id, view_grant, view_epoch, offer_seq;
    uint64_t requested_wire_bytes;
} HyDeliveryRequestV1; /* 64 */
typedef struct {
    uint32_t size; uint32_t reserved;
    uint64_t guard_id; HyLease lease; uint64_t wire_budget;
} HyDeliveryGuardV1; /* 32 */
typedef struct {
    uint32_t size; uint32_t outcome;
    uint64_t guard_id, actual_wire_bytes, pending_wire_bytes;
} HyDeliveryEndV1; /* 32 */
typedef struct {
    uint32_t size; uint32_t state;
    uint64_t epoch, session_id, view_grant, view_epoch;
    uint32_t queued_frames, held_leases, in_flight_guards, pending_io;
    uint64_t held_bytes, pending_wire_bytes;
} HyFrameUsageV1; /* 72 */
typedef struct {
    HyHeader h;
    HyResult (HY_CALL *map_read)(const HySessionRefV1 *,uint64_t view_grant,uint64_t view_epoch,
                                  HyLease,HyMappedPlaneV1 *);
    HyResult (HY_CALL *begin_delivery)(const HySessionRefV1 *,
                                      const HyDeliveryRequestV1 *,HyDeliveryGuardV1 *);
    HyResult (HY_CALL *end_delivery)(const HySessionRefV1 *,const HyDeliveryEndV1 *);
} HyGuardHostV1; /* 40 */
typedef struct {
    HyHeader h;
    HyResult (HY_CALL *bind_host_guard)(HyRun,const HyGuardHostV1 *);
    HyResult (HY_CALL *request_drop)(HyRun,const HySessionRefV1 *,uint64_t old_view_grant,uint64_t old_view_epoch);
    HyResult (HY_CALL *poll_usage)(HyRun,const HySessionRefV1 *,HyFrameUsageV1 *);
} HyGuardProviderV1; /* 40 */
```

| 布局/值 | 规则 |
| --- | --- |
| Map40 | size/flags@0/4、lease/bytes@8/16、stride/reserved@24/28、data@32；指针只读有效至该确切lease安全归还，且只能映射P04保护产物，不能从lease获得源FrameStorage或修改像素。 |
| Request64、Guard32、End32 | Request size/flags@0/4、lease/epoch/session/view_grant/view_epoch/offer_seq/requested_wire_bytes@8/16/24/32/40/48/56；Guard size/reserved@0/4、guard_id/lease/budget@8/16/24；End size/outcome@0/4、guard_id/actual/pending@8/16/24。所有未知flags/reserved拒绝。End outcome=0 no_write、1 partial_or_accepted、2 transport_error，actual≤预算，no_write需actual=0；只证明该次本地非阻塞传输提交实际接受字节，不表示网络ACK或远端呈现。 |
| Usage72及表 | size/state@0/4、epoch/session/view_grant/view_epoch@8/16/24/32、queued/leases/guards/pending_io@40/44/48/52、held/pending wire bytes@56/64；state=0 running、1 draining、2 quiescent、3 unconfirmed。两个函数表size≥40、函数@16/24/32。Provider使用快照不是Host最终结算判据，映射不跨分配/free。 |

**Lease 状态与所有权。** Host从已保护的immutable storage持有真实shared lifetime锚，登记Ref+ViewGrant/ViewEpoch+offer_seq与唯一lease，先处于OFFERING；offer_frame必须bounded/nonblocking且不主动递归调用Host，OK为承诺接收所有权，随后Host标记HELD；WOULD_BLOCK或错误则不得保存描述/lease，Host释放provisional记录。Provider worker在返回同步与Host提交间遇OFFERING（map_read、begin_delivery或release）只返回PENDING，按有限退避/工作唤醒重试，不能忙等、不能提前读取。HELD时 map仅在当前Ref、ViewGrant/ViewEpoch及保护viewport_revision均仍真实有效时提供只读plane，允许按约定跨worker持有直到匹配release；每个映射借用期必须由Provider真实结算。一旦取得lease，归还必须使用已批准A02的 `release_lease(instance, epoch, lease)` 一次成功归还（该ID在Host账本绑定到原Ref，不以当前权限变化阻止合法清理），重复或不匹配返回STALE_EPOCH/BAD_STATE且不再次free；若仍有guard/异步使用未完，返回BAD_STATE、不能提前归还。编码/复制/队列并不解除原lease责任：任何衍生可发送数据必须仍绑定同一Ref/保护版本/offer及有效lease；完整丢弃或完成所有发送/借用后归还。如果实际Provider必须持久缓存或跨帧压缩参考，另审其可撤回及资源上限；本候选未授权脱离lease的缓存。Host只能在所有真实引用清零后回收storage，并由所有者处理实际线程亲和性。无账本、错误Kit、无安全保护版本或旧epoch的读/交付请求拒绝。

**Guard 最终交付与撤权两阶段。** 每次向实际socket或经资格证明的最终本地非阻塞传输提交点写入保护数据（包括每块局部发送），必须持有Host签发的一次性guard。编码/应用队列接纳不是最终发送；不得在取得guard后只把数据放进无fence的Provider异步队列再延迟实际write，后续真实write仍需当时新guard。begin_delivery在Host与P03同一个原子准入栅栏上核ACTIVE、VIEW、当前ViewGrant/ViewEpoch、当前有效的保护viewport_revision（通过lease/offer账本核验）、offer/lease、最终保护产物及byte-budget；只接受正字节且≤本次预算，guard只允许一次有界非阻塞write，不可网络等待、不跨线程移转、不跨回调保留，不得用一个guard循环发多个包。成功grant不是用户已接收；end_delivery必须报告本次实际结果并在所有退出/异常路径归还guard（旧revision仍允许结算，不得凭旧guard申请下一次发送）；字节超额、重复/未知guard或事实不一致故障，撤权而不能继续发送。

针对View撤权T0（Host PolicyFence，本文原输出F0）：P03 Host原子撤销View并级联Control、分别提高独立Epoch、关闭受影响的frame/guard/map/input新准入并去计数；单独Control撤权只关旧Control输入，不改变合法ViewGrant/ViewEpoch、帧或计数。此前未进入guard的编码和pending queue必须丢弃，不许再取得旧guard。T0前已取得guard且与实际write交错的极短有界提交属于唯一在途区，必须真实end_delivery（允许未发送返回）；T1由受影响Peer真实有序最终提交域（网络对象所属线程）消费barrier并拒绝旧Epoch未来入队，实际取消/丢弃旧传输待发队列，无法选择性清除旧TLS缓冲时中止受影响连接，不以应用队列为空、postEvent、STOP_ACK、bytesWritten或远端确认代替。T1不是所有引用已结算：T2还须聚合T1、P06真实匹配释放、已进入Qt调用和Host/Provider实际资源账本；全会话关闭才要求其对应全部leases、callbacks、worker及网络对象引用清零。不得提前声称已关闭/撤权完成，也不承诺追回内核、在途或远端已见数据。未证T1/T2分别记录REVOKE_UNCONFIRMED/Quarantined，保留对象、拒绝新活动或卸载，不强杀对象、回收仍持有storage或以Provider声明代替实际结算。受信同地址空间Provider的接口合同并非OS隔离或DRM。资格测试实际注入T0与write竞态，证明T0之后首次资格检查拒旧、T1之后没有旧数据本地提交，并诚实区分已在途数据。

**最小明确预算（首期中立候选，A04/A05根据实际资格冻结）：** Host已有dispatch waiting容量不变；可选保护工作队列每实例最多2个waiting，处理中最多1个；每有效Ref最多2个HELD/OFFERING leases，同一时间最多1个guard；每Run最多3个独立最终CPU缓冲且全部保护工作/最终buffer总增量预算≤64MiB（已计入provisional、处理中、共享storage不可重复计成释放，每Ref引用亦独立计数）；单次guard≤64KiB。Provider每Ref衍生编码队列≤4MiB、未完成socket数据≤1MiB仅为中立受控夹具的候选分项上界，不能与更严已有产品预算叠加或替换。既有 V8 Native Profile 受管128MiB、raw96MiB、每Peer network pending512KiB上限不变；实际单Peer pending合计包含应用发送队列、TLS明文及密文缓冲和必要预留，衍生编码数据若属待发队列也计入512KiB，绝不只限socket或把4MiB与1MiB相加；受管128MiB核算真实Raw/Privacy/Lease/Codec/TLS峰值，raw96MiB独立满足，64MiB增量不得使其越限。Qt GPU/OS driver另行实测如实报告。适用更严约束时按其最小值预留与拒准入；在预算不足时WOULD_BLOCK、丢弃未交付旧帧或拒绝本配置，不盲扩内存、关闭保护或阻塞Core。候选1080p CPU边界不是4K、所有Kit或吞吐/时延资格，具体采用值由Host/Provider真实测量验证且不得靠Provider自报。任一慢端/断连不得导致其他已授权观看者或整个采集服务误停，输出保护不合格时按Host策略拒绝。

### 5. P06：中立输入与真正目标端释放栅栏

```c
typedef struct {
    uint32_t size, kind;
    uint64_t epoch, session_id, control_grant, control_epoch, sequence, viewport_revision;
    uint32_t width, height, dpr_num, dpr_den;
    int64_t x_q32, y_q32, scroll_x_q32, scroll_y_q32;
    uint32_t key, button, action, modifiers, text_bytes, reserved;
    const uint8_t *text_utf8;
} HyInputV1; /* 136 */
typedef struct {
    uint32_t size, state;
    uint64_t epoch, session_id, control_grant, control_epoch, accepted_seq, delivered_seq;
    uint32_t queued, held_keys, held_buttons, pending_releases;
} HyInputOutcomeV1; /* 72 */
typedef struct {
    HyHeader h;
    HyResult (HY_CALL *post_input)(const HySessionRefV1 *,const HyInputV1 *);
    HyResult (HY_CALL *read_input_outcome)(const HySessionRefV1 *,HyInputOutcomeV1 *);
} HyInputHostV1; /* 32 */
typedef struct {
    HyHeader h;
    HyResult (HY_CALL *bind_host_input)(HyRun,const HyInputHostV1 *);
} HyInputProviderV1; /* 24 */
```

| 布局/值 | 严格候选定义 |
| --- | --- |
| Input136 | size/kind@0/4；epoch/session/control_grant/control_epoch/sequence/viewport_revision@8/16/24/32/40/48；width/height/dpr_num/dpr_den@56/60/64/68；x/y/scrollx/scrolly signed Q32.32@72/80/88/96；key/button/action/modifiers/text_bytes/reserved@104/108/112/116/120/124；text pointer@128。Q32.32为物理帧像素坐标、wheel为逻辑步长；已核实真实viewport下按现有边缘夹紧/映射规则，无二次DPR。超出控制支持范围、不合理wheel绝对值>120步/事件、未知值、未用字段非0、无效或旧viewport均拒绝。 |
| Kind/键 | kind=1 MOVE,2 BUTTON,3 SCROLL,4 KEY,5 TEXT；button=1 LEFT,2 MIDDLE,3 RIGHT；action=0 none,1 DOWN,2 UP,3 REPEAT（只KEY且必须已有真实owner持有）；modifiers bit0 Shift、1 Control、2 Alt、3 Meta、4 CapsLock、5 NumLock，未知位拒绝，Host以自身实际持有/锁状态决定有效值，不相信Provider自报。key=0无效，1..21依次 Enter/Escape/Tab/Backspace/DeleteForward/Insert/Home/End/PageUp/PageDown/Left/Right/Up/Down/Space/Shift/Control/Alt/Meta/CapsLock/NumLock；22..31 Digit0..9，32..57 A..Z，58..69 F1..12，与现有逻辑键对应，不暴露平台VK/keysym/Qt Key。 |
| 事件字段与文本 | MOVE只坐标、viewport与modifiers；BUTTON另button和DOWN/UP；SCROLL另wheel（至少一轴非0）；KEY只逻辑键/action/modifiers；TEXT仅严格合法UTF-8非空、modifiers=0、≤4096字节（无NUL、不接受未配对码点或非法编码），文本不推导键/修饰状态、不记录。非Pointer事件viewport_revision/width/height/dpr及coordinates均为0；非TEXT text_bytes=0/text=NULL。所有reserved=0；输入文本只在调用内借用，Host接纳前有界复制到本实例队列，不记录凭据、键入原文或对端消息；清理后不保留原文。 |
| Outcome72/表 | size/state@0/4，epoch/session/control_grant/control_epoch/accepted/delivered@8/16/24/32/40/48，queued/held keys/buttons/pending release@56/60/64/68；state=0 idle,1 active,2 draining,3 settled,4 quarantined。此快照由Host实际递送账本产生，不引用Provider自报或Core posted计数。两表kind分别0x80000006/6、size≥32/24，Host函数@16/24、Provider函数@16。 |

**最终输入权威。** Host在P03审批INPUT时原子保留同一Runtime实例/实际Scope冲突域唯一的输入owner（Host ControlArbiter现场优先），其他观察会话无输入权限；忙时拒绝请求INPUT而非自动降级。现有内建RFB多客户端按持有引用释放的实现保持原样，不能借此宣称新可选Provider支持多owner。post_input只允许ACTIVE、当前完整Ref/ControlGrant/ControlEpoch（并关联可用ViewGrant）、实际Host授予的INPUT/owner及目标仍有效，sequence由Provider在该Ref和ControlGrant/Epoch有界串行提交、Host严格连续接纳（从1、重复拒绝；WOULD_BLOCK不前移，Provider不得无声跳过按键/释放，只能有限重试或结束会话），验收真实输入对象及最新已向本Ref发放的保护viewport；geometry改变则拒绝旧grid的pointer消息，对安全终端释放仍按实际已交付账本执行。不能用Provider声称的DPR、地理位置或设备标识替代Host权限。真实交付前目标/UI线程再核Ref/Target/Scope/ControlGrant/ControlEpoch/owner/现场优先/联锁/focus/viewport；输入在队列接受与真正GUI dispatch之间授权失效就丢弃未交付事件；现场物理输入、操作员优先或宿主联锁触发Control-only revoke，View合法时继续输出，不能误停。接受返回OK只表示Host接纳，对应accepted_seq；实际目标完成逻辑派发才更新delivered_seq/held ledger（丢弃与失败需单独可观测，delivered_seq是最后实际完成号，不得被用作所有较早序号都成功的证明）。目标不可达、丢焦点、安全异常、用户撤权、stop或通道断连触发P03按作用范围撤权（明确Control-only和View级联Control的差异）；具体适配器必须有真实GUI派发/释放完成内部确认，现有Core InputSink::post 的计数不够。不得因此更改已发布Core虚表或伪造目标ack。

**释放与有界队列。** 普通输入候选队列64，Host按现有逻辑键69+按钮3、普通在途最多64证明受保护释放储备136适用于单owner（已实际检查InputMailboxAdmission代码）；需要区分未执行press、实际Target已交付press与待清理release，不能把队列接受当实际按下。逻辑状态从实际已交付到目标的KeyDown/ButtonDown更新，重复KEY不增加持有计数，普通UP按同Ref已接纳的逻辑影子账本（包含已入列但尚未派发的DOWN）识别匹配并保留释放储备；实际GUI持有账本与该影子账本独立，不能用影子状态冒称已派发。若DOWN在T0前实际未派发，清理时不得为此合成无匹配release。队列压力不得吞掉真实匹配release。T0先关外部输入准入，丢弃未交付普通事件（保留实际交付记录），只由Host内部产生已交付远程按下状态对应的匹配release，在目标所属线程按顺序释放、不外推任意本机OS按键释放，也不清理非本Ref所属的本地/其他用户输入，不赋予任何Provider“合成Host释放”权限。T2输入结算必须实际确认全部Host生成release已派发/目标状态清零；在进入目标分发的竞态必须用Host admission gate串行fence与投递账本：T0前已进入的有限UI dispatch允许结算并随后释放，T0后不进入新的非release dispatch。Host不得等待同步GUI调用阻塞Core；在有限关闭预算超时或目标已销毁且无法证明持有态消失时标记quarantine，禁止新owner、不能声称释放完成。只有匹配Ref/旧ControlGrant的实际held=0、pending释放=0、in-flight callbacks=0、旧队列不可再进入，才确认Control SETTLED及允许新owner；单独控制撤权不得等合法View的P05资源清零。全会话关闭才须P05和P03全部真实结清。

### 6. T0/T1/T2既有 Host 撤权合同与独立末端呈现证据

既有 Human D-REVOKE=A 保持不变（见 [公共权威裁决记录](https://github.com/skawu/HyRemote/issues/1041#issuecomment-7092458004)、[技术可行性及预算约束](https://github.com/skawu/HyRemote/issues/1041#issuecomment-7092586821)）：**T0=Host PolicyFence**，即设备Host原子禁止旧Grant的新lease、最终发送资格检查及Qt受控执行开始，不由远端呈现决定；仅T0前已通过FinalCheck/guard与实际write交错的有限在途工作可进入T0–T1过渡窗口。**T1=受影响Peer最终用户态发送域真正执行撤权barrier**，实际writer在其网络线程拒旧、按需abort不可选择清除的旧TLS应用缓冲、已入域工作完成实际结算；不能从postEvent、bytesWritten、队列为空或远端确认推断T1。**T2=按撤权作用域整体结算**，聚合必要T1、已开始的Qt受控执行、真实匹配held释放及相关session/lease/callback/线程/网络对象引用；Control-only不等待合法View结束或无关Viewer关停；不能证明清零时保持REVOKE_UNCONFIRMED/Quarantined，不能报告已撤权/已卸载。RoutePermit撤销仍是路由层事件，不充当设备Host权威。实际目标输入派发或匹配release不等于设备实际业务执行，业务联锁/运行结果由原业务权威独立提供。

**独立终端呈现证据 P-RENDER（不是T0/T1/T2）：** 真实消费者的身份、Target/Scope、ViewGrant/ViewEpoch与viewport元数据须由受信可选传输在合法通道绑定并传至末端；撤权时实际终端更新fence、遮蔽缓存并拒旧epoch再次提交显示。失联或不可证实遮蔽时断链并记NOT_RUN/未知，不追溯消除已见像素；内建标准RFB不宣告这种新增细粒度末端能力。P-RENDER、真实T0/T1/T2及扩展产品资格均未执行；没有适用实际消费者或安全栅栏不宣告扩展支持，不以宿主证据替代末端实证。

### 7. 一次性联合设计复审与真实实施验收入口

| 联合场景 | 必须观察到的结果（后续正式验收，不是本次已验证） |
| --- | --- |
| A01/A02+P03准入正反 | 精确平台/Kit、独立安装C ABI真实符号和版本、短表/错major/错Kit/无可信验证器/缺必需table拒绝无监听；实际合法通道Pending→Authorized→Active与真实匿名标准RFB默认，跨Target/Scope/未知Grant、未授权/伪造Provider通知/重放零画面零输入；现场优先、同Scope冲突Control拒绝、Control-only保留View及计数、View撤回级联Control。 |
| P04保护画面 | 测试图+敏感区域+水印真实保护后的像素与宿主本机不修改；同一raw帧不同保护策略不复用，rect/stride/bytes overflow、策略不可用、透明/行padding、resize/rotation、PTS和三态damage正反例；Completed/Unchanged/Unavailable准确，Unavailable遮蔽旧图/旧Delta，恢复新保护Full基线；断言不可取得raw lease，旧策略缓存不得发送。 |
| P05 Guard/lease/backpressure | 无匹配Ref/跨实例/旧代次/旧revision无法map与begin，provisional及双release不产生free/UAF；慢端/队列满时真实bytes上界、其他viewer持续、Core不等待。P03撤权并发真实write：T0拒绝新guard、T1实际writer域消费barrier并结算其旧应用待发与在途工作，在T1之后无旧数据本地提交，尚未释放/线程未退失败为Quarantined无卸载；P-RENDER独立实际末端拒旧帧，T0/T1实际Host栅栏、T2范围内完整结算，不把内核/远端呈现混为通过。 |
| P06输入 | 实际目标press/release、未按键释放、TEXT UTF-8与恶意长度、错viewport/revision/owner、队列满和异步fence，GUI收到真实匹配release且无后续旧按键/按钮，本地现场优先引发Control-only撤回而View保留，其他会话/本机输入不被误释放，T2聚合必要T1、GUI实际派发/held释放及会话资源结算，不等同业务执行；目标失效未实际完成则隔离而非“全清”。复用现有Widgets/Quick/独立标准RFB适用真实测试。 |
| 发布资格 | A04/A05明确实际实施范围和预算、支持平台与真实消费矩阵后再准入；Windows x64 MSVC Qt6.8.3为首个候选、6.12.1与Linux GCC x86-64后续独立、Qt5.15.2现有默认回归不等于扩展资格，ARM/其他ABI仍未纳入。P04–P06只作为独立增量技术审签，不改A01/A02已批准选择，不授权正式实现/合入/发行。本轮将A01/A02+P03及P04–P06文档示例声明联合做Linux x86-64 C11语法检查，P04–P06首次增量14个sizeof、16个关键offset检查曾通过；本次按原验收纠偏后重新组合编译，P03–P06共21个结构sizeof、23个关键offset断言均通过；正式新ABI/保护/Guard/输入与实际安装产品资格均NOT_RUN。 |

## A04/A05 联合审签候选：实施范围、版次与资格（DESIGN ONLY）

对应禅道 SR123/P01–P02；依赖 SR122/P03–P06 独立技术合同与 SR121/P07 公共部署验收。A01/A02 已批准精确候选 `5bff6cb86a9537da1edf2192b20661e918b86846` 不改。本增量基于 PR #1265 `b6fe1e03ee4e66359c1113e14ef3c3ce93975ba8`，仅纠正待审数据平面与新增实施/资格设计。依据 [公共仓边界需求 #1041](https://github.com/skawu/HyRemote/issues/1041)、上述 D-REVOKE=A 记录及 [Runtime 装配点](https://github.com/skawu/HyRemote/blob/5985feb5f0c0a0250d045734eaeec19b60ad8964/src/runtime/src/hyaccessinstance.cpp#L1858-L1911)。历史正式 V15/V8/ADR 原件未逐字核验，不能宣称完成正式文档 redline 或放宽既有安全义务。

### A04：实施切片和边界

| 阶段 | 允许的目标与验收出口（全部待实施准入） |
| --- | --- |
| P01（SR123） | 冻结控制平面 C ABI v1.0 契约；正式安装头和符号、纯 C 独立消费，版本/截断/未知能力/错Kit明确拒绝；沿一个 Shared Runtime/Session，不导出原测试factory或Qt/C++对象；首个内部契约提供方仅CONTROL，无监听、无用户数据。 |
| P02（SR123） | 按实例可信、显式静态注册与装配（同OS/CPU/compiler ABI），无默认可选依赖；用户未配置则保持独立 RFB，显式错误拒绝不降级；已声明后端失败/取消/不完整退出与引用结算真实验证。通过 P01/P02 仍不授权开放真实产品监听或宣称可选扩展支持。 |
| P03–P06（SR122） | 在 P01/P02 后逐项落实经审签的会话权限、保护帧、Guard/Lease、最终 writer 与输入释放；同一Host最终裁决；T0/T1/T2 与 P-RENDER 分别实证，所有引用/队列真实结算。按上述中立候选与更严适用既有预算预留，超限拒绝，不扩容、不绕过。 |
| P07（SR121） | 依P02/P06完成 Public-only 实际安装及四接入适用路径、标准第三方RFB 独立工作，公开仓不依赖私有仓/协议代码/秘密、商业许可证、部署或构建授权。公开通过不等双仓兼容、商业 Viewer 或联合发行。 |

首期不含并发多后端/Dual、运行时动态模块发现或加载、任意未受信模块、跨进程沙箱、任意GPU/native/video混合Surface或新的捕获引擎、私有wire/密码/密钥/商业许可实现；不变更既有公开标准RFB能力、安全迁移、Qt5/qmake与Qt6/CMake消费边界。Trusted in-process 不能对恶意原生模块提供 OS 隔离。任何新增范围另审。既有 Gate-D（设计正式冻结）与 Gate-I（实施授权）及相应资格 G3 仍未满足；经 Human 技术设计审签也不自动进入产品实施。先重新校准实际 develop 与所有相关差额，再按正式范围、禅道已审需求、真实工作量拆分排期和准入；无新代码或虚拟研发工时。

### A05：产品版本与 ABI 独立资格

| 候选/回归范围 | 正式资格证据（目前均未取得本扩展实证） |
| --- | --- |
| V0.3.9.0目标；接口 C ABI 1.0 | 仅目标产品版次与独立 ABI 版本，不提前标为已发布/支持；不从 PR head 或已有发行 tag 推断 SDK 扩展版本。正式构件 tests OFF，检查安装头、实际动态库导出、包配置/依赖与外部纯 C 独立消费者；记录精确SHA/tag、Qt Kit/OS/CPU/compiler/CRT、构件摘要、实际测试结果与限制。 |
| 首个候选 Windows x64 MSVC Qt6.8.3/CMake | 生产安装前缀和外部消费；同Kit静态受信装配；缺表/错major/错Kit/失败不监听，取消与实际结算；若申请扩展真实服务资格另具受信实际消费者、受控1080p CPU、实际保护/预算/撤权/输入负例，T0/T1/T2/P-RENDER独立证据，不以控制夹具证明。 |
| Qt6.12.1 Windows MSVC x64、Linux x86-64 GCC | 各自独立精确Kit/构建与运行资格，逐项实际外部消费、ABI布局和行为，不能复制首个候选成功结论；Linux C11 示意语法检查不等 Linux 产品资格。 |
| 已有默认 Qt5.15.2/qmake 与 Qt6/CMake 适用入口 | 用现有独立安装、消费者和真实第三方RFB证明未配置可选后端不破坏已发布路径；Qt5默认回归不授予可选扩展 ABI；QPA exact Kit/Private ABI 继续限定。 |
| ARM/32位/其他编译器、任意混合GPU、动态、多后端 | 不在首期新增扩展资格，缺真实构件和适用实际证据则 NOT_RUN/不声明支持。 |

候选预算及适用平台系资格设计；不得以测试导出、Mock、PoC、源码CTest、标准RFB既有通过或单个平台编译替代正式扩展实物资格。Q01–Q04与完整发行门禁仍适用，声明精确通过范围、制品/安装与使用文档、校验及限制；仅另获 Human 发行批准后发布。本增量为设计候选，未改变既有控制/数据表代码示例、未运行产品测试、未启动开发任务、未获 A04/A05 或 P03–P06 批准、未合入或发行。
