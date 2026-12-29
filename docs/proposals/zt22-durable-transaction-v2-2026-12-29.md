# SR139 / ZT#22：单权威受保护事务信封 v2（设计候选）

**待技术审批 / DESIGN ONLY / NOT IMPLEMENTED / NO MERGE**。2026-12-29 08:06:36 Human 已批准[产品边界](https://github.com/skawu/HyRemote/blob/a4b9c53ed03bc983b1ded3f3ca0bd94c0a05ab39/docs/evidence/zt22-t1-authority-qualification-2026-12-29.md)：原调用 Unknown 永不追认成功；后续独立权威查询/启动可依据重新取得的完整一致持久证据。原生备注 08:07:30，#22 暂停，累计0.24h、剩6.26h、截止01/06。已审原合同 `bd231e4c` 与 T1 附录 `f3bea095` 保留历史，仅按本次授权替换未决启动/接口结果语义。本候选不是新产品审批或实现授权。生产 PR1286 `66a34b3bcc16bb23e1d8bd1ae1038a365678f766` / tree `21886a0e37192ba248d27a12de2c015fca355fb2` 保持 HOLD；既有 M1 反例 `498b9cc1` 不重复、不以普通测试冒充真实介质资格。

## 1. 方案选择与为什么重新持久化

- 否决 M1（临时 pending 删除代表成功）以及 M2 的简单永久 receipt 方案：receipt 可见不证明真正完成数据与目录同步；fsync EIO 后读回/再次对同一原 inode fsync 成功可能遗漏先前写回错误且页缓存仍可见。即使进程新建，同一 OS 仍可能读缓存。
- 不选 M3 TPM/钱包/独立服务：T1 无现实独立权威；最终 ACK 丢失仍不可区分。SQLite/WAL 或文件式数据库额外引依赖不改变这一边界。
- **推荐 V2：同目录单一永久权威信封 + 主动重新持久化**，保留原私有组件的 dirfd、scope lock、受保护文件、完整有界读、原子 no-clobber/replace、password predicate。将原 v1 descriptor 的 canonical 身份数据与确切秘密置于同一个 0600 权威文件，取消管理型启动依赖独立秘密 pathname、清 pending、更新第二文件的多重提交点。v1 legacy 外部文件及 loader 原语保持、不增新公开描述文件格式，托管 v2 只由同一 Runtime 私有 loader 解码。未发行的 PR1286 v1 托管实验目录不是合法生产迁移来源；遇到旧 managed 名称不自动迁移/认领/删掉，要求维护者显式清理或新建合规 scope。
- 信封相位 PREPARED（确切事务授权已持久，禁止启动）/ COMMIT_INTENT（稳定权威名已原子发布的完整最终内容）。后者只是**已发布的授权提交候选**，不是已然持久收据。只有调用本身或未来恢复流程真正重新持久化成功后，才有权在该次流程中返回 Committed/允许启动。证明不靠保存“上次成功”布尔值，也不增加另一最终 ACK 文件。新的恢复只完成已经原子发布且完整验证的同一 intent，绝不从旧代、暂存文件或 PREPARED 推断新密码；无匹配稳定 intent 时拒启。调用 Unknown 只能由后续明确查询得到当前权威状态，原调用历史不变。

## 2. API、作用域与状态机

正式签名建议（本次待技术审定，C++ Pimpl 非虚、原 ABI 不改）：
```cpp
bool selectManagedLocalCredentials(); // 同一受保护实例，Authenticated，真实停止
enum class ManagedPasswordCallResult { ConfirmedCommitted, RejectedBeforeMutation, Unknown };
enum class ManagedPasswordState { Committed, Prepared, Unverifiable, NotConfigured };
// token: scopeEpoch(128bit), strict expectedRevision(uint64), random transactionId(128bit)
struct ManagedPasswordTransactionId { /* 不含秘密，固定长二进制字段 */ };
ManagedPasswordCallResult setLocalPassword(const ManagedPasswordTransactionId&, const QByteArray&);
ManagedPasswordCallResult recoverLocalPassword(const ManagedPasswordTransactionId&, const QByteArray&); // 仅显式维护、同scope已证PREPARED/受控故障态
ManagedPasswordState queryLocalPasswordTransaction(const ManagedPasswordTransactionId&);
```
旧 bool setter 从未发布，此处不保留一个会混淆 Unknown 的 bool 新接口。token 由本机授权宿主预生成随机 UUID 或受审 helper 构造，作用域绑定在选定实例中；先通过只读非秘密 status snapshot 取 scopeEpoch/currentRevision（未配置 revision=0），生成 token 并自行保留 transactionId，然后调用 setter；契约明确 Unknown 时仅使用该 token 查询，无盲目自动写重试、无密码 getter。snapshot 不含 secret、checksum、路径，不表示事务已持久或可启动；仅供乐观并发 token。query 需要 owner 线程、真实 Stopped、显式 Authenticated 选择、同 scope 锁；可能对同一权威记录进行重新持久化（逻辑内容不变），不隐藏 I/O、副作用或性能成本。查询不到历史或代次失配只给 Unverifiable，不猜 Aborted/Committed，不泄露其它 scope。start 使用内部相同 qualifyCurrentCommitted()，不因外部查询未调用绕过验证。
- 重试/防重入：相同 token 且当前 COMMIT_INTENT 不再执行写入，返回 Unknown 并指示查询（重复提交的拒绝不代表原事务未提交）；同 UUID/different epoch/revision 拒绝。不会比较或接受第二份输入来改变既有 intent，重复普通 setter 无副作用，不把旧调用 Unknown 追认。PREPARED 同 token 只有在该相位本身也通过完整重新持久化才查询返回 Prepared（仍拒启），否则 Unverifiable；普通 setter 不自动继续。维护者调用独立 recoverLocalPassword，必须显式重新供应密码的新恢复 token，expectedRevision=当前 PREPARED revision，下一 revision 加1，经完整授权写入（不是清标记/恢复旧密码）。
- **判定先于持久副作用**：owner 线程、生命周期、授权、scope锁及完整只读身份检查、输入、token 的 epoch/revision/UUID、是否重复/过期/跨 scope，必须在任何重新持久化写入之前完成。重复或过期普通 setter 不得先写旧 authority 作 requalification；精确当前 token 重复直接 Unknown 并指向独立 query（异 token/前置非法拒绝），无持久副作用。只有实际接受的新操作才执行旧代重新资格化、prepare、commit；一旦进入任何本次持久操作（即使只是旧代重新资格化写），其后失败一律 Unknown，绝不返回 RejectedBeforeMutation。查询也先核 token 与 owner guard，错误 token 直接 Unverifiable 不触发重写。
- 单 scope 串行，无并发写：所有操作在原 owner thread/事务 guard/真实 Stopped、desiredActive=false、无 residual Session/watcher 下和原 scope 独占锁内执行；guard 在通知回调前建立，失败路径清当次认证 snapshot，已有运行会话入口拒绝不扰动。事务 guard 贯穿初始化和启动快照，密码修改前必须 stop 完全断旧连接；不自动重启，禁止远程、在线 C++ 改密及其它入口扩展。
- scopeEpoch 持久于新 owner-v2 0600 文件；实例 ID 实际 .hyremote-instance 验证同原方案。每次进入 protected managed-required 逻辑识别 owner/authority/stage 任一受保留命名，不因缺文件/空配置或未选 managed 而回到 legacy。owner 初始独占创建、文件/目录同步成功后 select 才成功；既有 owner 只允许精确匹配真实 scope，不重选 epoch。初始化 owner 可见但第一次 sync 未决时，后续显式 Authenticated select 只可对精确可信 owner 重新发布并成功同步，未配置不可启动。owner/authority 缺一、旧 managed-v1 冲突、未知名称/权限异常，强制安全停止。
- scope 内 revision 64 位单调（从0到1或+1，检查溢出）；PREPARED 与其 COMMIT_INTENT 使用同一 revision/token；其它 token 只能在精确 expectedRevision 匹配且新 UUID 下进入下一 revision；维护者恢复也增加 revision。token 查询若无精确当前 record 则 Unverifiable，即使 owner-only；NotConfigured 仅供无 token 的 scope snapshot 显示未配置候选且仍拒启。只保存当前权威记录，不维护无界历史；早期 token 一旦被后续事务替换只能 Unverifiable，绝不重复执行原写入。全盘恢复旧 epoch/revision 是明确不支持的回滚故障，不承诺仅文件式机制检测；若业务必须抗整盘恶意回滚则本方案不得上线，另需实际防回滚权威。

## 3. 物理格式、持久化原语与可信证据

单信封固定<=512 bytes、二进制 big-endian、固定魔数/版本/状态/长度（无隐式字节裁尾），包含 instanceID 原始合法ASCII、scopeEpoch、revision、expectedRevision、transactionId、canonical descriptor 字段：仅 Authenticated、credentialId=`managed-v2-<scope>-<txn32hex>` 严格<=128 UTF-8 byte；private schema 无外部 passwordFile/path，直接绑定原始 0..8 字节 secret 长度（PREPARED=0，COMMIT_INTENT 合法非空通过 #69 已审 predicate）。内部 protected envelope 尾部 SHA256 校验覆盖全部前述字段及原始 secret，拒绝短读、截断、未知字段、错误枚举、无精确 EOF、reserved 非零、scope/epoch/代次/txn 失配。校验只为无意损坏检测、绝不输出或另存 secret hash；不宣称密码哈希保存或同 UID 恶意篡改防御。短密码仍是现行 RFB 原字节，0600 写入，owner-only 0700，临时复制和 Qt COW 历史尽力清除，日志/错误/API/报告不得泄漏秘密、密码相关摘要、内部路径。
- 固定名 `.hyremote-managed-owner-v2`、`.hyremote-managed-authority-v2`、独占暂存 `.hyremote-managed-v2-stage-<txn32hex>`（单事务最多1个，重资格化使用独占随机 stage suffix；严格长度/唯一性），在现有 scope lock + dirfd 下。完整目录链、uid、mode、单硬链、inode/device、实际相对句柄、EOF 复核沿用现组件；禁止 symlink/外部链接、宽权、未知预存名、tmp/网络FS。固定 owner 和 authority 均是 managed-required 检测对象；任何未知 stage 或损坏对象拒启，不覆盖、不认领。仅同 scope/token/phase/完整字节和 stable authority 匹配且严格保护的**完全重复** recovery-copy 暂存可由持锁维护流程确认清理、同步目录后重新资格化；非完整或不同 phase 的 stage 一律安全停止，明确维护者处理，不自动提升暂存。
- 持久化 `publishExact(oldHandle,newEnvelope)`：同目录 O_CREAT|O_EXCL|O_NOFOLLOW 0600 新 inode，完整写每个字节（短写/任何 I/O 错误停止），实际 fsync(newfd)==0（禁止只 reopen+fsync old inode）；复核新 inode protection/bytes/EOF；预先 fsync(dir)==0 证明暂存目录项，确认目标仍为原经验证 inode/内容；首次 Linux renameat2(RENAME_NOREPLACE)，更新同目录同一锁下原子 rename（只对经证明旧目标），失败即 Unknown；随后 fsync(dir)==0、重新 open stable name 验证同一新 inode及精确完整 bytes/权限/scope、检查所有保留名与 scope 仍一致。任何一次失败或不一致不得返回成功或允许启动，不做 best-effort 恢复标记以证明成功；不再用 unlink 清掉权威。临时文件失败只清除当前持有、确证本次创建身份的非权威材料并同步；不能证明则保留并拒启。
- setter：先完整验证旧稳定 COMMIT_INTENT 资格（或合法初设 owner-only），create PREPARED 无秘密新 revision 并 publishExact 成功，之后才组装受保护新密码 COMMIT_INTENT 并 publishExact。原调用明确成功仅当整个 PREPARED 和 COMMIT_INTENT barrier/读回成功；前置拒绝可返回 RejectedBeforeMutation，任一 mutating 操作或同步结果未知则 Unknown，原密码 material 不能作为回退。PREPARED 持久后安全停止是有意的，维护者可重输下一代。若 PREPARED 尚未发布就失败，只有不存在非完整/异相/未知 stage、且旧完整 COMMIT_INTENT 为唯一合法当前权威时，才可能通过同一独立资格化恢复旧状态；有任何不能证明等同该 stable authority 的残留即拒启，不自动认旧；并非自动选择未知旧/新、也不会声称新 token 已 abort/success。若新稳定名是 PREPARED 或缺失/未知/损坏即拒启。 
- 统一 qualification：先持锁取得真实稳定 authority；只允许 exact COMMIT_INTENT 且 scope/owner/身份/保留名自洽。读取完整受保护字节只是**候选**，然后按 publishExact 在新 inode 写入同一完整信封（含 descriptor+secret、相同 revision+token）、新 inode fsync、目录项同步、原子替换、再次目录同步和完整身份/字节复验，全套新 barrier 都成功才返回本次新的 Committed 或创建当次认证 snapshot；不改变 token、revision，不将其它文件/暂存升格。该过程是对明确已发布授权 intent 的再次完成持久化，而不是从可见文件推断先前成功。若任何 barrier 再次 EIO 或重新持久化失败，必须拒启并仅返回 Unverifiable/Unknown；不因为可见记录存在而放行。即使后续独立进程有同样可见 receipt，也必须重复该全套独立写入，直到真实完整持久证明或失败停止。冷重启可恢复的完整内容是额外证据，不证明原调用成功或任意物理灾难，仍需该次重新资格化后才启。
- 储存写入模型：只拟支持已通过真实故障资格的本地持久 ext4 data=ordered、可信单主机、原子同目录 rename/no-clobber、真实文件与目录 fsync、底层诚实 flush/barrier、无故障隐藏。必须核查实际文件系统/挂载/保护；旧 `supportedFilesystem` 的 tmpfs/XFS/Btrfs 允许列表不足，生产初始只在明确已资格的 ext4 配置中启用，未资格环境（含测试tmpfs、overlay、远程/不知设备）拒绝。参考 [Linux fsync](https://man7.org/linux/man-pages/man2/fsync.2.html), [write](https://man7.org/linux/man-pages/man2/write.2.html), [ext4 journal](https://www.kernel.org/doc/html/latest/filesystems/ext4/journal.html), [ext4 mount](https://docs.kernel.org/admin-guide/ext4.html)；均非本项目实际持久资格。不能承诺底层谎报成功、共同介质欺骗、完全回滚、同 UID/admin 恶意篡改、物理擦除/任意掉电；若平台无法证明诚实同步，拒启并维持产品 HOLD。
- Legacy：原 v1 外部 descriptor/passwordFile 只在没有 managed-required/异常保留名且真实非托管 scope 继续原行为；统一 loader 以实际打开句柄/来源身份禁止 legacy 读取 v2 managed protected names、跨 scope、符号/硬链接/别名、原认证 profile None。也不能把 v2 原始字节作为普通 passwordFile（格式本身不合规，但仍必须实际身份拒绝）。Windows 后端保留 SecurityUnavailable，真实 owner+DACL/no-reparse/NTFS barrier + 同合同故障资格另审，不能以 Linux 实证替代。

### 格式与写入细节（机器可测候选）

权威 Envelope 按顺序：[magic 8 bytes ASCII HYCREDB2][u16 schema=2][u16 totalLength][u8 phase=1 PREPARED/2 COMMIT_INTENT][u8 profile=1 Authenticated][u16 reserved=0][u8 instanceLength 1..64][u8 credentialIdLength 1..128][u8 secretLength 0..8][u8 reserved=0][scopeEpoch 16 raw uuid][u64 revision][u64 expectedRevision][transactionId 16 raw uuid][instanceID utf8/ASCII][canonical credentialId ASCII][secret raw][SHA256 32 raw checksum]。全部固定宽度大端；固定字段逐项相加为 68 bytes（8+2+2+1+1+2+1+1+1+1+16+8+8+16），故 totalLength=68+instanceLength+credentialIdLength+secretLength+32，上界300，严格拒绝其他值。epoch/UUID非零，revision=expectedRevision+1且不溢出，profile不可扩展。owner envelope 仅 magic HYOWNER2、schema=2、长度、scopeEpoch、instanceLength、instanceID、SHA256，不含 secret；scope marker 同旧原语。固定名称 authority 不存多个可被选择的 slot；stage 仅采用恰好两组小写32hex txn/临时 nonce 且 scope/txn 归属可严格验证，不允许靠 pattern 认领内容。真正维护者恢复仍只能处理实际已知/保护范围；未知或坏损文件不自动认领或删除，先由授权维护者在既有管理流程外明确解决，恢复 API 不接受任意文件路径。

## 4. 可执行故障验收（本次未实施）

|情景与操作|唯一验收判定（进程级注入不能冒称冷重启）|
|---|---|
|成功初设/停止修改 + 真实 C++ 安装 SDK 与认证构建|ConfirmedCommitted、query 新状态、真实正确/错误密码、stop断开旧连接→修改→旧拒新通，新独立进程完成重新资格化再启动；复用已验 legacy，实际无泄漏。|
|初次与更新的 PREPARED 前/后短写、fsync、rename 崩溃|未知/非法材料拒启；有效旧记录存在且能独立新写证明时只代表当前已知旧状态，不为新 token 声称成功；PREPARED 拒启、显式恢复新 token 可验证。|
|COMMIT_INTENT rename成功后目录 fsync EIO，恢复失败后二次 EIO|setter Unknown；新进程读可见记录后若 requalification 新 inode 或任何后续 barrier 失败，query Unverifiable、实际 start拒绝，无旧认证 snapshot。特别注入旧inode EIO 已消耗、再次fsync旧inode返回0：不得绕过 fresh write 路径；跟踪 inode 与 syscall顺序证明确有完整重写，而不只读回。|
|同一故障后实际恢复可成功完整写/同步|原Unknown不改，另次新进程精确 token query 经真实完整重新持久化才报告 Committed；无需重新输入密码，但只能认证精确当前稳定 intent，旧密码拒绝。独立新进程再次验证；途中 SIGKILL 再进入，不能依赖进程缓存或置位。|
|权限/归属、短读、坏校验、错误scope/epoch/revision/token、未知stage、symlink/hardlink、回滚旧token|拒启、无None、非自有不覆盖/删除；重复token不再执行写入、不变revision，只能查询（不得替换为不同密码），过期/其他scope查询不泄漏且不能重放；部分 corrupt/rollback 可检测拒绝，整盘回滚与恶意同UID明确非资格。|
|真实物理持久资格|在实际授权并隔离的持久 ext4 配置查明设备/挂载真实性，执行真正独立进程加受控系统冷重启、回读完整唯一记录并再资格化，复现实际认证。测试注入仅证明 syscall/进程边界；若无可用冷重启/实际故障资格，不能对掉电、物理存储或正式发布作 PASS，维持未资格平台禁用。|
|功能回归/交付材料|#69输入与旧描述 v1 保持，生命周期/重入与 scope 保护，正式 C++ 安装 SDK/脱敏用法（Unknown后显式查询、失败恢复、用户影响）。Qt5/Qt6实际支持矩阵与 Windows、四入口尚未证，不得称整SR完。|

## 5. 实施范围与资源出口

仅提请批准此具体 Linux/C++ 私有后端设计、同一 Runtime 受保护资格门禁与受控 API 事务语义，不能直接批准 PR1286 原内容合并。以已有原生 #22 余额6.26h为限、同一S02日期，阶段预算建议：v2 strict codec/私有保护与 fixture 1.15h；原子流程和重新资格化/故障测试 2.0h；C++ owner-guard/query/snapshot/真实认证和 legacy 绕过差额 1.7h；实际定向构建/SDK使用指南/真实环境资格准备 1.41h（合计 6.26，非实耗估计，缺资格只保留实际剩余）。优先私有组件和信封故障资格，未验证不接公开成功链；新代码候选另审精确合入。真正冷重启和目标持久文件系统资格需要安全隔离授权资源，不擅自使用用户服务器、主机、块设备或新增服务、不要求Human手工测试。Windows及四入口由后续正式容量另安排，不挤Local #73。**无实际物理资格，产品未交付；不为进度弱化门禁。**