# ZT#22 V2 受控冷重启资格证据工具（私有测试，未执行重启）

**不进入产品源码/构建、不是生产文件系统资格、不是认证或版本发行。** 精确待资格私有基线 PR1287 head 4559698aa497a6c8428a6819e4fbcedaf712c4bb/tree 9f0f81de8c6732c8d32b39651be472da4d310b6e；保持原PR1286/PR1287、production gate 禁用、公共Runtime/API不变。本目录是另行独立资格证据候选。用户已批准 V2 私有段及续作，尚未批准实际资源、重新启动或产品准入。

## 资源前置及执行边界
- 由 hyremote-local 在既有授权的专属Linux研发机或独立可重启VM内只读确认可用性，不占用当前Local #73 Windows任务的1.5h。不能使用生产/用户现场/共享云主机，不安装虚拟化、不修改设备、块设备缓存、挂载配置、不要人为改 boot_id。
- 独立资源责任人须确认可安全重启、持久的同一 ext4 卷、设备及供电/虚拟化故障域；真实挂载 UUID、rw、明确 data=ordered、无禁用 barrier 参数，且设备不隐瞒故障。程序拒绝缺失UUID或未明确显示所需模式；不要为通过资格而改运行环境。
- 真实控制记录（测试窗口、资源归属、操作者、重启前后时间和环境采集、启动记录）须在禅道关联，不能只信JSON；boot_id变化只是一次不同Linux启动，不证明物理掉电、突然崩溃、虚拟化缓存诚实或真实介质故障。正常重启可以flush缓存，绝不能将结果表述为突然断电资格。实际真正故障/冷重启/支持边界及正式认证由后续独立评审认定。
- 仅合成无业务秘密的实例与密码，持有与既有测试一致的真实QLockFile，绝不写生产目录；程序不调用reboot/shutdown，不负责重启或启动任何服务。只接受自有绝对规范0700路径及现有精确私有源码、Qt6.8.3测试构建；生产目标不得定义私有测试宏。

## 实际编译（仅证据工具）
在精确PR1287源码树 checkout 下以正式同源Qt6.8.3编译，证据目录从本候选取出；构建记录、编译器/Kit、输入源树与产物SHA及动态库SHA须保存。工具内钉住参与编译的5个源/头/既有测试 SHA256 和 V2精确head/tree，既有test-only wrapper直接复用，未改变产品CMake、公开接口或原现有测试入口。以下命令为本次实际形态；将 QT 与输出目录替换为专属资源实际路径：

```sh
D=docs/evidence/zt22-v2-cold-qualification
g++ -std=c++17 -fPIC -O1 -DHYREMOTE_MANAGED_V2_PRIVATE_TEST \
  -I "$QT/include" -I "$QT/include/QtCore" -I src/runtime/src -I src/runtime/tests \
  src/runtime/src/detail/hymanagedcredentialstore.cpp src/runtime/src/detail/hysecuritydescriptor.cpp \
  "$D/hycoldqualification.cpp" -L "$QT/lib" -Wl,-rpath,"$QT/lib" -Wl,-rpath-link,"$QT" \
  -lQt6Core -Wl,--wrap=renameat -Wl,--wrap=fsync -Wl,--wrap=write -o "$BIN"
```

同一产物、同一源码树、同一动态库、同一受控持久卷须跨启动保留，使用Python driver，不直接运行低层测试程序。所有输出条件性；除了源和程序/动态库SHA，证据保存 before/after 两次实际 boot_id、实际 mount UUID/options、独立控制记录和原始故障结果。原调用 Unknown 永远不追认成功。

```sh
python "$D/hycoldqualification.py" probe --root "$OWNED_0700"
python "$D/hycoldqualification.py" prepare --root "$OWNED_0700" --source-root "$PWD" --binary "$BIN"
# 在操作者独立授权和专属资源控制下，另行安排受控冷重启；
# 本工具从不执行、安排或代替该步骤。保留返回 run 路径与 before SHA 到禅道。
python "$D/hycoldqualification.py" verify --root "$RUN" --source-root "$PWD" --binary "$BIN" --before-sha "$BEFORE_SHA"
```

- prepare 仅创建专用新独立目录，保留四个实际首片：正常提交；末次权威rename后第3次注入EIO（原Unknown）；已发布PREPARED后第2次注入EIO（原Unknown）；完整提交夹杂本次故意创建持久未知stage。真实权限、scope marker、lock、write/fsync/rename与原wrapper追踪；未知stage不自动删除。注入只是定向系统调用返回错误，不是真设备故障。保存真实 before.json 的 SHA 至独立禅道记录；不得上传合成秘密文件、authority文件或其密码派生摘要。
- verify 同boot、错误独立记录摘要、dry-run receipt、异源/OE/动态库、不同卷或缺少合格mount 一律在私有查询/加载前拒绝。仅实际有新 boot_id 与核对后追加一次 attempt 记录，防止重复验证覆盖或自动重跑；失败后保留证据，不自行清理或再资格化。
- 新boot一次新完整持久重写轨迹：confirmed 必须 exact 新 token 与完整材料、所有新 barrier 后才接受；旧Unknown仅新真实 exact intent 可以新查询Committed，或拒绝（若未恢复确切可证明intent）；不能自动选旧/新或将原调用改写成功；PREPARED、未知stage/失配必须拒绝。测试证据中不输出密码。
- 所有 after 结果仅私有受控重启证据待独立审查；生产FS gate仍不启用，不能声称物理掉电/SDK跨平台/实际RFB认证通过。

## 本轮实测（2026-12-29）
官方Qt6.8.3/GCC14.2编译成功，private ELF SHA256 `552efe8ea07d4a539cd45fb03f6b69df9a6475412f865d5ea2e3fb53386bdbd3`，真实去敏日志原件 digest `fcf68c803d60ef53e92f955921e69335a69d0c3a560070d02143b3125053277a`。本人创建真实mode0700 ext4 rw隔离目录，卷UUID为空、data=ordered不明确、未证可安全重启，故实际资格prepare拒绝rc2。单次 **PROCESS_ONLY dry-run** 四种真实合成prepare均按预期返回（confirmed Confirmed；unknown-commit Unknown；prepared Unknown；unknown-stage Confirmed且写入未知stage）；只用于实证编排入口，不等同跨系统结果。实际同boot verify rc2，错误before SHA rc2，全部合成fixture文件逐文件摘要前后相等，未进入私有query/load、未生成after/attempt、不执行重启；不伪造第二个boot_id。真正跨系统验证状态 **NOT VERIFIED**。

## 独立源审查差额修订（同日）
- 保护fd一次bounded读取 before 原始字节、用实际读回的同一bytes计算 SHA 并解析JSON；超过65536字节、长度变化、错误外部摘要均拒绝，不另次按路径重新hash。
- 每个新boot实际私有执行case结果用独立O_EXCL 0600去敏receipt及时保留，非零退出/超时/执行错误都有显式状态和原因；仅全部正式case通过才追加 after 资格候选。任何已有attempt不重跑，未通过不得生成合格after。既有日志不覆盖。
- C++直接入口非root、本人owner0700真实规范目录方可操作，case专用路径，精确credential ID与scope/完整token等值，不使用模糊contains；Python驱动同样拒绝root。
- 修订版 ELF SHA256 `1d210b8af363e5a85cc1e07b39f517f6af7e0cd2278fefc25069a446c61aea45`；原日志 SHA256 `4cb9504a5e269947523824b8002beb2f756cc092718cd64413db3f856c6af307`。实际同boot及错误SHA拒绝无文件变化、直接宽权限0755 root拒绝无文件、同fd摘要核对PASS；真实 `/bin/false` 非零rc1 与独立短命令真实超时，各保留去敏独立failure receipt，无after；65537字节拒绝。一次辅助负例命令拼写错误已如实保留日志，此后仅复测其未执行部分（未重复全套）。后两种是证据协议函数实际负例，不是系统冷重启故障结果。真实冷重启、产品FS gate、认证及公开API仍 **NOT VERIFIED/HOLD**。
