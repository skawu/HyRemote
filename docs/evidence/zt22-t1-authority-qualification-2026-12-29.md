# SR139 / ZT#22 T1 限定资格论证：早停与合同裁决候选

**T1 SCREENING COMPLETE / 严格合同下无合格现实候选 / NO PRODUCTION CHANGE / HOLD**  
Human 2026-12-29 07:58:06 限定批准：设计附录 `f3bea095285e01970de5690fb395b57a06e6b409` tree `cf01dd40ae239b555ffb936444d97a36f793ab16`，仅存量工时内 T1 1.5h 上限（非 M2/M3 设计冻结或实施权限）。原生继续 08:00:50。生产 PR1286 精确候选 `66a34b3bcc16bb23e1d8bd1ae1038a365678f766` 保持 HOLD；既有 M1 实际双故障负例 `498b9cc1c5c63bb7743f61469e23e617b80314ca` 不重复。

## 1. 实际可访问环境（只读）
2026-12-29 08:01:02 UTC+08，Debian 13 Linux 6.18.64 x86_64，uid1000。在本任务沙箱视图：
- `findmnt`：/workspace ext4 ro，/tmp tmpfs ro；不把本沙箱只读视图外推为物理介质属性。
- Python sqlite3 3.55.0，kwallet-query/dbus-send/busctl 可见；无 DBUS_SESSION_BUS_ADDRESS，/run/user/1000/bus、/run/dbus/system_bus_socket 不存在。
- /dev/tpm0、/dev/tpmrm0、/sys/class/tpm/tpm0、/dev/tee0 不存在；tpm2_nvread、tpm2_getcap、secret-tool、keyctl、sqlite3 CLI 未找到。无独立权威可实际调用。
未安装软件、未写钥匙串、未访问设备或共享存储、未连接外部服务。无新故障注入/实际硬件或 Windows 测试；NOT VERIFIED，不以模拟代替。

## 2. 官方语义筛选（2026-12-29 查阅）
|候选|权威依据与实际边界|严格合同资格|
|---|---|---|
|SQLite|[Atomic Commit](https://www.sqlite.org/atomiccommit.html), [Transactional](https://www.sqlite.org/transactional.html), [Synchronous](https://sqlite.org/pragma.html#pragma_synchronous)；事务的恢复与原子性是状态保证，不提供原调用者收到成功确认的额外独立证据；同一存储仍受共同失效。|REJECT，不能把 ACID 当原确认或独立故障域。|
|Secret Service/KWallet|[API Introduction](https://specifications.freedesktop.org/secret-service/latest/ch01.html), [What is not included](https://specifications.freedesktop.org/secret-service/latest/ch10.html), [Collection and items](https://specifications.freedesktop.org/secret-service/latest/ch03.html)；登录会话服务，锁定项目可能需交互，接口不保证独立持久故障域与确认失败原子性。现环境无可访问会话服务。|REJECT/不可实证。|
|TPM NV|[TCG TPM 2.0 Part 3 commands v185](https://cdn.trustedcomputinggroup.org/production/Trusted_Platform_Module_2_0_Library_Part_3_Commands_Version_185_pub_87a5c10230.pdf), [Esys_NV_Write](https://tpm2-tss.readthedocs.io/en/latest/group___esys___n_v___write.html)：NV 权威可能真正独立，但 ESAPI Finish 明列未收到响应超时/响应不足；命令完成与调用者已知成功仍不等价。此处无 TPM/工具设备，实体持久性/失败语义不能实证。|REJECT 当前严格合同；不能凭硬件名称判定。|
|Windows Credential Manager|[CredWriteW](https://learn.microsoft.com/windows/win32/api/wincred/nf-wincred-credwritew), [CredReadW](https://learn.microsoft.com/windows/win32/api/wincred/nf-wincred-credreadw)；用户登录凭据集、返回 TRUE/FALSE，本机受保护接口并不证明独立故障域或跨进程确认丢失语义；非当前 POSIX 环境。|REJECT/Windows NOT VERIFIED。|

## 3. 不可区分的最终确认边界
在严格合同下允许调用成功后正常无人值守重启、同时任意最终确认未获知（调用返回 Indeterminate）之后重启必须拒绝自动选旧/新。

A：独立权威持久 COMMITTED(g)、客户端收到成功确认后退出；重启见合法主材料和 COMMITTED(g)。  
B：权威同样持久 COMMITTED(g)，响应未到调用者（超时/传输断开/进程被终止），客户端只知 Indeterminate，随后退出；重启见完全相同主材料和 COMMITTED(g)。  
在没有新独立证据证明 A 已向调用者完成确认的情况下，任何仅从重启持久状态决策的算法输入相同，无法既批准 A 又拒绝 B。再加一次 ACK 仍有“ACK 已持久而最终确认丢失”的边界。后续查询证明权威提交状态，不证明原调用返回成功。独立 TPM 或追加 receipt 可以改善存储故障隔离，却不能单凭其存在解决确认丢失不可区分性。当前严格合同+无人值守目标不能同时资格化；没有现实候选，依原 T1 退出门提前停止，不重复 M1 或虚造真实实验。

## 4. 下一轮产品/技术边界裁决（待 Human，**非实施**）
推荐独立明确**权威提交结果 vs 调用者知情结果**。这一改动有意识地替换原硬约束：“原调用 Indeterminate 时任何新进程不得接受新代”，改成：“原调用仍 Unknown，不得冒称成功；通过明确事务 ID 查询重新获得已验证的权威状态，新进程仅在精确完整持久提交证据和实际主材料一致时允许认证；缺失、不可达、矛盾、无权限、未决、非法数据全部拒启。”不是把读回或临时文件当提交证明，不自动猜测旧/新；无真实持久故障资格的机制仍不准接公共 API。
- 合同层：调用结果与事务状态分离。每次操作有唯一 transaction ID / scope / generation / 受保护身份；Unknown 不自动重试写或降级，查询只返回不含秘密的权威状态（Committed/Aborted/Prepared/Unverifiable）。仅新的确认可报告查询结果，原调用日志永远 Unknown。显式维护者可走完整恢复事务，禁止直接清 pending。具体 API 签名、存储后端、跨平台和安全模型另需正式技术设计。
- 无人值守：主材料与权威 committed 完整一致后可启动，不因一次已经提交的响应丢失而长期锁死；若证据破损则停止，需要维护者介入，禁止 None。
- 风险：调用者未知时，下一次启动可能使用已经权威提交的新密码；产品必须明示，不能偷偷把失败定义成成功。额外凭据代次/日志/后端和恢复流程有实现及部署成本。共因故障、完全回滚、无真实完整提交证据仍不可承诺。普通同介质可恢复 transaction record 仅为候选，需明确支持故障模型及实际验证，不能自动等同已选技术。
- 计划验收（不执行于 T1）：真实正式认证构建中，权威明确 commit 后正常 restart；明确 abort/未提交只允许既有经证安全状态或拒启；在 commit 后故障注入调用 ACK 丢失，原操作 Unknown、事务查询可报告 Committed、独立进程只使用真实匹配新代；在主材料坏/错序/权威不可达或状态失配/未决时拒启、无 None；测试完整身份/权限和陌生 scope、旧代回滚、重复 ID/查询幂等、真实旧新认证；独立受保护环境区分测试注入与实介质故障。技术审签必须先规定可证明的存储和 fault model，Windows 和四入口均另资格化。
- 备选 A：保持原严格合同，每次新进程均需明确授权维护者重新供应/核验凭据才启动；保守但破坏无操作员设备、服务升级及断电自动恢复，需另审产品需求。
- 备选 B：继续 HOLD，暂缓 SR139 托管密码新入口；现有合法旧配置、其它已审研发不受影响。若用户不接受改合同又需无人值守，停止该实施，不继续申请无期限 T1。
- 取舍：推荐先评审权威/知情结果分离的边界及真实 AC，再另审技术实现；若原严格合同不可改则 B 或明确授权备选 A。当前无批准的代码实施、公共接口调整、M2/M3 选型、PR合入或发布。原需求不得私自更改。
