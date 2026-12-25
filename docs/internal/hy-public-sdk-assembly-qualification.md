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
