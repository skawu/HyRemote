# ZT-22 / SR139：C++ 宿主管理型本机凭据事务（技术候选）

> 状态：**待技术评审 / DESIGN ONLY / NOT IMPLEMENTED / NOT RELEASED**。仅 SR139 的 C++ 首阶段；不替代已批准的 V15/V8、不启用新协议、不批准开发或发行。原技术候选 `b17bc5cb830cff303e4b876763335797f46e9121`（原基线 `61c6c65e5bf31658e44f1a78278ee082e43018a6`）保留历史；前次设计修订 `fc52d4ab0f72b0491dbb05faea8fa747cf0d9cae`（复核基线 `3e5b6c2bc1a14ce0214d5e8e04401dc57a04b6cc`）同样保留历史；现行复核参考 `develop 5cc77b5d23ed01dba3233be9c58e13f430b63a0f`。#69 / PR1283 已合入 develop，仅完成 SR139 AC2 的共享密码文本校验首片；复用已合格校验，不重复测试或声称事务已实现。#62 / PR1285 已仅合入 develop（SR123 / P01a 控制 ABI 公开声明安装及独立 C11 消费资格），属于独立 Gate-D 范围，该切片未启用 provider、注册、监听或数据面，本凭据事务不承接这些能力、不扩大 SR139 安全授权，也不承接其 Windows #73 验收。禅道仍为需求与工作权威，#22 守恒剩余计划 6.5h、S02 原日期 2027-01-04—01-06 未变。

## 1. 用户结果及现有边界

本机授权宿主能首次设置密码、停止服务后修改密码、重启以新密码接入，无须编辑内部测试文件。错误密码拒绝，旧连接在停止时断开，修改后旧密码拒绝；异常保留确定的旧有效配置或安全停止。维持原 C++/QML/Generic/QPA 共用 Runtime、现有 RFB 兼容和真实安全声明，不承诺传统密码认证加密，也不增加远程/在线改密、协议或原密码读取。QML/Generic/QPA 后续受保护引用/本机预配与四入口资格仍属 S03。

现有 `RemoteAccess` 只提供实例作用域、profile、描述文件及 start/stop（`src/integrations/cpp/include/HyRemote/RemoteAccess.h`）；`AccessInstance` 已有独占作用域锁和实例标记、共享路径与认证加载、停止生命周期（`src/runtime/src/hyaccessinstance.cpp`）；`hysecuritydescriptor.cpp` 读取 v1 描述文件及密码材料，`HostPaths` 是已有可读文件选择而非安全凭据写入。旧 `isConfigurable()` 只看 desiredActive/session，不能单独证明生命周期静止。现有正式产品需求与历史设计批准不等于已冻结以下 API、文件所有权/权限与恢复机制。

## 2. 候选 API 与生命周期合同

在现有 C++ Pimpl facade 增加两个非虚方法（名称、签名待评审，保持原布局、旧符号和 Qt5/Qt6 消费方式）：

```cpp
bool selectManagedLocalCredentials();
bool setLocalPassword(const QByteArray &password);
```

- 初设：`setInstanceScope(id, existingProtectedDir)` → `setSecurityProfile(Authenticated)` → `selectManagedLocalCredentials()` → `setLocalPassword(input)` → 显式 `start()`。每步必须检查结果；select 成功仅表示持久选用托管方式，并不表示已有有效密码。
- 修改：显式 `stop()`，旧连接完全断开后调用 setter，成功后再显式 start；任何步骤不自动切换为 None、自动重启或静默截断密码。进程重启：同实例/目录、Authenticated、显式 select 后 start，不要求再输入原密码。
- 只有构造者 owner 线程、无生命周期 transition、无 transaction busy、真实 Stopped、desiredActive=false、没有残余 Session/watcher/activeTransportSecurity 时才允许选择或写入。严格拒绝 Starting、Stopping、Faulted、接口等待，以及同步通知回调重入，不能只使用旧 isConfigurable。与作用域、profile、描述文件、同实例目录持久化及生命周期相关的 setter 和 start 共享 owner 线程/忙碌/状态守卫；守卫必须先于有副作用的读取或恢复（现有 start 的 restoreWatermarkForSelectedStore）、配置修改、通知发布、事务或启动动作。事务期间已静止的 stop 保持安全无副作用，不执行重入动作；通知回调不得在 guard 释放前开始/改写。错误发布时仍持守卫，退出清临时状态；尤其现有 start 在 composeAndStart 前保存 activeTransportSecurity，已由真实 Stopped 进入本次启动事务后的所有失败出口必须清除该次认证快照、确认无本次残余 Session/watcher/legacyStateUse 或监听意图；入口拒绝（如既有运行、重入）不得扰动既有运行会话。不以旧认证快照重新起监听，无 Session 或失败不等于可复用旧秘密。
- 已持久选中托管方式的 scope 在 attach/start 无条件识别 managed-required，即使调用方漏 select、试选 Insecure 或改用外部 setSecurityConfigFile，也不得绕到弱安全访问。持久选择只允许 Authenticated+显式 select+同 scope；标记损坏、pending 未决或保留命名异常也作 managed-required/fail-closed，不默认为普通 scope。首次 select 需在保护与归属验证后独占写入持久 managed-required 标记才返回成功，即使尚未写密码也不能在重启时回退。既有未托管/无 scope 的正常 legacy 行为保持；本阶段不加入解除托管或自动迁移接口。
- 无可用认证能力/保护后端的平台：新选择/写入拒绝、不得留下虚假成功或明文；已有持久托管 scope 仍拒绝弱化启动。只在真实后端资格通过的平台承诺托管可用。
- 私有 Runtime 统一验证和事务；调用方借用密码字节，不提供 getter、信号、命令行、环境变量、普通配置、报告或日志。内部尽早校验限制、短期有界缓冲、对自身拥有的数据尽力安全擦除（不能保证调用方或所有 Qt COW 历史副本被清除）。用户提示为“密码格式不符合当前连接方式，请检查输入”，用户指南推荐使用八个英文字母或数字组合，技术 SDK 仍说明已有 RFB 有效字节范围，不静默截断、不把字节术语当普通用户界面提示、不改变此前合法字节策略。#69 已合入的私有 `hysecuritydescriptor.cpp::validatePasswordBytes` 目前在匿名命名空间；实施时仅通过私有 `hysecuritydescriptor_p.h` 抽出同一规则供 setter 与 loader 调用（不得公开 ABI、复制校验或改动已验证的 legacy 诊断契约）。`setLocalPassword` 的 QByteArray 是原始密码字节，不去除尾部 CR/LF、不截断；可选的单个末尾 LF/CRLF 仅为旧 passwordFile 的读取兼容。两路径共同拒空、超过 8 字节、CR/LF、NUL 和起首 UTF-8 BOM，保持既有合法字节形态；新 API 错误映射到脱敏产品提示。

## 3. 管理文件归属与单一原子提交

使用已锁定、现存、可信的 canonical 实例目录，私有固定保留名称（具体命名一并评审）：owner 标记（schema/instanceId）、pending 标记（owner/instanceId/事务代次/严格自有旧新引用、无密码或短密码 hash）、稳定 v1 descriptor、随机唯一代次的密码材料文件。descriptor 的 credentialId 绑定 instanceId 与 generation（既有 scope ID 最多 64 个 ASCII 字符；使用确定的短 schema 与固定长度代次编码，完整 credentialId 必须满足现 v1 非空且 ≤128 UTF-8 字节的限制），passwordFile 只指当前同目录自有代次。托管 v1 descriptor 仅 Authenticated 所需字段；不借可选证书字段扩展托管授权。路径以实际目录句柄、scope/代次与身份校验，不接受任意密码目标路径、HYREMOTE_SECRET_FILE 或 ambient。现有 scope 标记和锁不等于每个文件归属；非自有预存同名、未知/损坏标记或不明代次不收养、不覆盖、不删除。

**单一提交点**是原子发布 v1 descriptor（不是直接覆盖原密码文件）。流程：

1. 持锁验证生命周期、具备真实平台保护、既有托管归属和旧当前代（如有）、输入格式，验证无路径逃逸；持久创建严格自有 pending（独占 no-clobber），记录本实例和本事务代次。
2. 同目录独占创建保护的新代秘密（创建时权限收紧，不先写明文再 chmod/ACL），完整写入并 flush、实际回读其身份/完整性/权限，暂存不向外提供原文。托管秘密读取必须基于已验证的实际句柄执行完整有界读取、核实 I/O error、预期长度或完整 EOF、当前身份及 owner/ACL/权限；禁止将短读/读取错误后恰好符合密码格式的前缀当作有效密码。旧有效描述文件及旧密码尚不改变。
3. 创建保护的同目录新 descriptor，内容仅非秘密 v1 字段，严格引用已证明新代；首次发布必须真正原子 **no-clobber**，不能用会覆盖未知目标的普通 rename；更新仅对经验证仍为本实例上一代的稳定 descriptor 原子替换。文件与目录持久化、提交后回读身份/ACL/完整性及指针；重新取样如有不符不得承诺成功。
4. 只清理本标记/本事务可证明、自有且不再被 descriptor 引用的旧代和临时材料；清 pending 作为最后持久步骤，方可报告成功。成功后只允许新密码，删除旧文件不承诺 SSD 物理擦除。

**失败/恢复矩阵**：

| 实际状态 | 产品行为 |
|---|---|
| 输入、状态或权限验证失败，没有开始提交 | 明确脱敏原因，不改旧材料；若旧配置确定有效且没有 pending，保持原状态。 |
| 暂存写失败、短写、flush 失败，能够证明旧 descriptor/权限完整且本事务未发布 | 可仅清理明确自有暂存并清 pending；检查仍为旧有效后允许用户显式以旧配置 start。 |
| 替换、回读、ACL 或清理失败，无法证明提交结果；进程中断；存在 pending/未知或坏损标记 | **安全停止**；start 及重启一律拒绝，不能凭可读旧 descriptor 或临时秘密自动选旧/新、自动恢复/降级。 |
| 已证明 pending 为当前已锁定 scope 自己的事务 | 本机维护者重新供应新密码执行明确新事务；只能按严格记录处理自有代次，成功验证后才清 pending；未知/非自有材料不自动处理，要求维护者检查。 |

不要将普通文件 flush 当作系统掉电持久性证明。阶段资格包含实际进程中断和所验证本机文件系统故障，任意电源掉电/恶意全盘回滚 **NOT VERIFIED**。

## 4. 平台保护及共享认证路径

- **Linux/POSIX首阶段**：真实受保护的目录链/已打开可信 dirfd，当前有效账户所属 0700 目录、0600 常规文件；逐级 no-follow / no reparse 等价、openat 独占 no-clobber、拒符号/多硬链接及不明身份，检查每次打开句柄的 inode/owner/mode。创建与发布的文件 fsync 和目录 fsync 有序；首次用已证明的 Linux `renameat2(RENAME_NOREPLACE)` 或等效原子 no-clobber，更新只在同目录经过当前旧身份验证执行原子 replace；禁止直接写回退。无法证明本地文件系统约束拒绝。
- **Windows后端候选**：仅本机支持真实保护的 NTFS。不是 QFile permissions，而是真实 owner + protected DACL、受信当前宿主账户/SYSTEM/Administrators，明确受信 SID 核验；拒 NULL DACL、Everyone/Authenticated Users 等不可信读取/写/删除/改 ACL 权限、无法证明的 ACE/继承和额外数据流。检查父目录链可信，最终 OPEN_REPARSE_POINT 不能证明父路径安全；每个相关句柄 identity/volume/file-id 与目标一致，拒父/末端 reparse、相对/ADS/别名/多硬链接、文件系统无法证明保护（含 FAT、网络共享）。通过 CreateFileW CREATE_NEW + explicit SECURITY_ATTRIBUTES 创建即保护，FlushFileBuffers 后回读 DACL/owner/handle；首次同卷原子 no-replace，更新 ReplaceFileW 正常 ACL 保留语义（禁 IGNORE_ACL_ERRORS）。该 API 不支持 WRITE_THROUGH，部分失败可能改变文件名/继承 ACL/stream，而普通文件 flush 不能证明掉电持久性；所有未决结果由 pending 拒启动且回读确认，不宣称Windows电源中断资格。现有用户目录不暗中放宽/修改 ACL。
- 认证加载仍是一个 Runtime 路径；不仅检查 QFileInfo 或文字路径。普通 legacy/其它scope 无法借符号链接、reparse、hardlink、相对/大小写/保留名字别名访问托管材料：按实际打开句柄和 resolved canonical parent 核对归属、credentialId+scope+generation，非本scope或未显式托管授权不加载。对于原本普通外部材料保持正常兼容；托管读取不得以现有 `QFileInfo` 路径预检代替实际打开句柄的身份/ACL 与完整读取，亦不得将现有命名 scope 的 `QLockFile`/marker 本身视为文件保护。无法证明归属的多硬链接/别名材料属于新增安全拒绝的边界，应明确在本技术评审中认可（不静默改变承诺）。不试图防范拥有同一账户全部文件任意篡改能力的攻击者；不以保留名本身作为信任依据。

平台原语参考：[Microsoft ReplaceFileW](https://learn.microsoft.com/windows/win32/api/winbase/nf-winbase-replacefilew)、[CreateFileW](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-createfilew)、[File security](https://learn.microsoft.com/en-us/windows/win32/fileio/file-security-and-access-rights)、[Linux fsync](https://www.man7.org/linux/man-pages/man2/fsync.2.html)、[Linux openat](https://www.man7.org/linux/man-pages/man2/openat.2.html)。

## 5. 状态、用户指南和验收计划（限本差额）

复用现有 bool 与 lastError/状态 snapshot，无密码材料；以 InvalidConfiguration（输入、状态、范围、归属错误）、SecurityUnavailable（能力/保护无法满足）、RuntimeFailure（IO或未决事务）及稳定脱敏信息分别区分：未配置、仍可证明旧有效、未知必须重新供应并恢复。禁止自动忽略错误。中英文宿主指南给出真实顺序、返回值检查、保护目录、旧外部描述符选择、正误密码、恢复及可信LAN/不加密说明；不展示实际密码或内部位长提示给普通用户。

| 用例族 | 应取得的真实差额证据 |
|---|---|
| C++初设/更新 | 新API首次设置成功→真实连接正确/错误；运行/接口等待/同步回调重入拒绝；stop断旧连接→改密→旧拒新通→同实例重启时仍有效。 |
| 作用域与绕过 | A/B独立；漏select/Insecure/external-config不得绕开已managed；legacy普通外部文件保持；跨scope、路径别名、符号/硬链接、不自有文件、宽权限、非受保护FS拒绝并检查旧材料未改。 |
| 故障/生命周期 | 短写、磁盘/flush、初设竞争/原子no-clobber、replace/回读/清理、pending坏损、进程中断，旧有效或安全停；受控重输恢复；失败后无旧认证snapshot复用、不泄露秘密、不影响宿主正常结束。认证关闭构建与未支持后端明确拒绝。 |
| 交付资格 | 现行公共Qt5/qmake和Qt6/CMake真实使用同一Runtime；新增平台依赖与符号可独立SDK消费。复用#69合法/非法文本验证及#19旧文件连接证据，只验证新托管路径的差额，不声称当前全部四入口或物理Windows已经通过。 |

## 6. 资源与批准出口

原 #22 剩余 6.5h 是当前S02 Cloud仅 POSIX 可落地首切片估算，不是完整双平台资格的承诺。技术审签后可优先按 0.75h API/生命周期、2.25h 共享事务/归属与故障恢复、1.5h POSIX真实保护、2h 定向认证测试/SDK指南这一首切片执行（合计6.5h）。Windows真实保护后端、双Kit与真实ACL/NTFS差额如不能在上述预算内以同合同兑现，按实际完成范围重新估算补足（候选额外Cloud 2–4h并非已批准容量）；不削弱安全边界、不把缺后端平台说明为可用，不标整个 #22/SR139 完成。

必要 Local 资格候选 1–1.5h，S02 Local 1.5h 已用于原 #73 独立 SDK 资格，不挤占；后续平台资格真实可用容量仍待确认而未创建任务：同源Windows安装SDK、新API、非管理员宿主账户和另一个受控账户的实际DACL拒读/宽ACL拒绝，实际Viewer或独立真实回环认证初设正误→停改启→旧拒新通→重启、进程中断的明确安全停，去敏证据。不是Human手动测试、不是重复#19，也不是电源掉电/全部S03或商业产品资格。

**技术评审决策**：两个API名称及显式托管/legacy选择语义；持久管理强制、文件命名/代次/所有权与no-clobber、未决恢复、真实平台权限/可信账户/文件系统及别名兼容安全边界；独立Local平台资格与必要资源重估。批准仅此 C++ 技术设计，后续按禅道已审需求、任务和适用精确门禁实施，不含其他入口、在线改密、私有协议、发布或版本升级。


## 附录 A（新增待审，2026-12-28）：未决持久化故障、真实文件系统资格与恢复合同

> **DESIGN ADDENDUM / 待审 / HOLD / NOT IMPLEMENTED**。Human 于 2026-12-28 08:25:27 批准的原技术设计精确提交为 `bd231e4cdccee5f319cbb57bdbd5c555cb8565a6`；上文原合同原样保留，本附录不修订其已批准的用户行为、API、权限、故障语义或平台范围，不是实施、合入、交付批准。本文此前的 6.5h/日期为历史规划；#22 实际同一 S02 内调整至 12/28 开始、截止 01/06 不变，0.17h 已原生登记（工时日志 #105）、剩余 6.33h，原生暂停。此附录不自行增加任务或容量。

### A.1 已证事实与尚未闭环的危险边界

私有组件候选 PR1286（HOLD / Draft）head `66a34b3bcc16bb23e1d8bd1ae1038a365678f766`，tree `21886a0e37192ba248d27a12de2c015fca355fb2`，base `5cc77b5d23ed01dba3233be9c58e13f430b63a0f`。实际 Linux GCC 14.2、Qt 6.8.3、transport security ON，既有 security-descriptor CTest 1/1 PASS，LastTest SHA256 `d51a30516c7a6be823b9536e98bbdb5cf9643d0ef9787626f5cefd918d90dd7a`。测试证实受保护句柄、归属、权限、独占、两处实际 SIGXFSZ 写入中断，以及从旧未决事务重输到新事务持久 pending 移交时不先清旧标志；当前提交结束前必须核实实际存在的精确 pending，缺失或不符不能报告成功。**以上仅 tmpfs 进程级**，并非持久介质/掉电/平台资格；该私有组件尚未接 Runtime/公共 setter/start、未合入，真实认证未测试。

危险反例：最终已验证新 descriptor/secret，调用 unlink(pending) 成功，随后的目录 fsync 报错。在本进程可返回 Indeterminate 并尝试重新创建保护标志；但若恢复写或后续同步也失败，或进程在其间退出，另一进程可能看到 marker 不存在而新 descriptor 仍可读。仅凭这一观察不能判断曾发生异常，亦不能证明原事务有完整的持久完成证据。内存 latch、再次读取、再次 fsync、最佳努力重新创建 marker 均不是独立持久失败证明。**该实际精确故障尚 NOT RUN / 跨进程持久拒启 NOT VERIFIED**；在解决前不允许接入公共成功链，也不允许把候选原样视作安全生产存储。

### A.2 三种机制比较（仅候选，未选择未经批准的新合同）

| 机制 | 能证明的内容与优势 | 未决危险和代价 |
|---|---|---|
| M1：原 protected pending + 已验证本机持久文件系统 | 最小机制、原用户体验不变。独占、原子发布、逐级持久化、从旧 pending 无间隙移交到新 pending；存在 marker/未知命名均拒启。正常完整成功时可无重复输入地重启。 | 最终 unlink 与目录持久化失败之间不存在跨进程必然可见的失败证据；同一介质任意故障不能由尽力恢复证明。仅在具体平台及故障模型实证满足 fail-closed 后可资格化；不能仅因 ext4/XFS 名称就假定这一点。 |
| M2：永久受保护的代次完成凭据/两相记录 | 代次绑定 owner、descriptor、secret 身份和 pending/committed，保留受保护的非秘密完成证据与严格移交；不依赖简单的 marker 缺失，可能更易辨认中途故障并保留审计事实。 | 完成凭据本身最后持久写/目录同步也会失败；可见的新 committed 记录不等于持久成功，更不证明调用方收到成功。不得自动把可能出自 Indeterminate 的可见记录当作授权；同一故障介质仍不能无条件解决最后动作的不确定性，记录命名/状态及维护语义须另审。 |
| M3：额外独立本机持久权威 | 若在明确独立故障域中可证明与 scope、代次及完成状态的顺序/一致性，提供不依赖原介质最后动作的证据；条件不满足或权威不可用必须拒启。适用性需实际原型和故障实验。 | 引入空间、密钥/系统保护、双权威一致性与可用性风险；本机 OS 凭据库或另一逻辑分区不天然独立，最终操作/应答仍有不确定性，共因故障不自动可解。不能假设远程服务、不能增加强制联网或弱化离线体验，选择此机制须另行技术审查。 |

问题的核心不是“再写一个 marker”，而是同一故障介质上的最终可见状态可能同时来自正常完成和未决错误的执行轨迹。若任何允许模型中的两条轨迹在重启时仍不可区分，则不可能凭该状态既自动接受全部已成功事务又安全拒绝全部未决事务。不许用自动选择旧/新、每次正常重启重输密码、忽略目录同步错误或仅将错误记日志来绕过批准合同。需要更强的真实权威或显式维护者恢复语义时，必须先确认它可区分这些轨迹，并由正式技术裁决批准；不可承诺所有介质永久损坏或恶意整盘回滚下的绝对持久证明。

### A.3 建议的限定准入与状态合同

优先保留 M1 的原产品行为：先在具体受支持、真实本机持久文件系统上证明有序同步和精确失败边界（首片只 POSIX；tmpfs/overlay/网络共享不计持久资格，不因云测试引入生产绕过）。M1 只有在整个已声明故障包络内可证明下列结果时才能准入。若其中最后目录同步失败的安全停止不可证明，则暂停公共接合，单独比较 M2/M3 的实际故障证据；不能以限定文件系统名称、排除正常可返回的 I/O 错误、或“先做再补”弱化失败关闭。明确维护恢复出口：在拒启后经本机已授权维护者显式新密码重输，以可信句柄核验当前 scope 与确实自有的待定材料，再开始全新可证明事务；未知/非自有文件不自动删除或接管；无法证明当前存储完整性时仅允许维护者按另经审定的受保护全新作用域恢复，不自动沿用原文件。正常已确认成功的重启仍不要求重复输入。

| 状态/故障 | 必须允许或禁止的结果 |
|---|---|
| Success | 已证明受保护新代、descriptor 的唯一归属与真实持久完成，最终清理持久成功且不存在未知/pending；调用方可显式 start，新密码有效，旧密码无效；同实例正常重启无需再次输入。若成功证明不充分，不能返回 true。 |
| Rejected（提交前确定未变） | 初设失败不得回退为弱安全；已有完整、无 pending 的已证明旧有效配置不变，可按原合同显式 start。禁止把始于 pending 后的未知故障当作普通输入错误。 |
| Indeterminate | 返回 false/脱敏未决错误；当前进程停止，禁止新监听。重启也必须从实际持久证据中确认拒启，不能因 marker 消失或 descriptor 可读自动选择。若当前方案无法证明该点，暂不被生产接受；只能走显式新事务/维护恢复，不能把仅进程 latch 当完整实现。 |
| 进程中断 | 已知 pending、未知/损坏材料或未能证明完成时始终拒启；精确中断阶段的判定和恢复必须跨新进程验证。完整成功证明和无未决证据时才可按原合同启动；“没有观察到错误”不构成成功证明。 |
| 正常宿主重启 | 检查同 scope 的持久归属、保护、精确已完成证据、没有 unresolved；只有在受审故障模型内证明确定性才能自动接受已成功配置，否则安全停止。 |
| 永久介质事故、共同故障、完整回滚 | 若记录或权威不可获得、出现损坏/矛盾则拒启，进入维护；不承诺同介质能无条件发现所有不可见的完全回滚或任意共同故障，不自动恢复未知旧/新。若要求更强资格，另需独立信任源、实际故障模型和审查。 |

不增加公网服务、远程改密、密码读取、弱降级、在线自动恢复或其它入口，也不接 Gate-D provider。不改变 #73 的现有 Local 窗口或抢占 Windows 资格，不把当前 6.33h 当成任何新机制的已批准充分预算。

### A.4 资格实验与准入 Checklist（仅计划，本轮均不标 PASS）

1. 在经批准的独立本机持久测试环境确认实际文件系统类型、挂载配置、持久介质与支持的同步/原子原语（实际 findmnt、设备及挂载证据）；不能使用仅进程级 tmpfs、overlay 或模拟路径冒充。选定具体支持单元，不自动延伸到其它文件系统。
2. 对每处创建、完整写、文件同步、原子发布、目录同步、旧代清理、pending 原子移交的断点，使用受控测试环境实际进程终止；新进程使用同一真实目录独立检查状态及权限/身份/哈希。复用已通过的两处 SIGXFSZ 等证据作为特定单元辅助，不重复原正例全集。
3. 单独覆盖最终 marker unlink 前/后及目录 fsync 失败，恢复动作再次失败、故障后进程退出/新进程重启；不同返回轨迹必须由实际持久证据正确区分。定向故障注入仅存在测试进程/测试环境，不在生产留下绕过开关；模拟 syscall 错误和真实介质事故分别标注，不可用注入结果称实际掉电/媒介损坏已通过。
4. M2 或 M3 若进入新技术审查，应额外列出 completion record/独立权威的每个最终同步失败、不可用、冲突、不同完成记录同一外观的反例，并证明无自动旧/新选择；不满足即 HOLD，不引入未经审查的公开成功语义。
5. 在上述存储资格和独立技术审查通过、且公共 setter/start 集成另经准入后，以精确同源产品候选测试真实初设/停改启、旧拒新通、进程重启、未决时无监听且不复用旧认证快照、显式重输后的正常恢复。此前真实认证、Qt5/Windows/NTFS 实际保护与完整 SR139 均保持 NOT VERIFIED；不建立重复验收任务。留存精确 SHA、Kit、环境及去敏日志，不记录实际秘密。

**拟请技术裁决**：是否批准以上有限故障模型、真实持久文件系统资格、独立反例验证及维护者恢复出口作为下一阶段的审查方案，保留原已批准用户行为并维持 PR1286 HOLD，禁止在证明之前接合公共 API。此审批不意味着选择或实现 M2/M3，不等于当前首片生产准入/合入或 SR139 通过。
