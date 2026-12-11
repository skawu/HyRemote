# HyRemote ARM64 联合验收执行说明（#1008）

本目录是既有诊断分支的独立现场取证工具，不是产品构件，也不改变正式发行冻结。本说明取代此前要求 Human 额外传递 ZIP 的安排。A、B 按 #1008 最新统一合同持续执行，Human 只转发角色指令、使用原渠道传递一次构件并协调不可替代的授权操作。A 的研发环境不能访问 GitHub，从已同步私有 GitLab 读取本目录和两份产品源码。

## 1. 唯一源码身份及取证工具

同步 feature/release-field-diagnostics。工具所在提交与产品构建提交分离；保留 Git 对象和祖先链，不能直接构建分支 tip，也不能用 HEAD^ 推断参考。

| 对象 | 精确提交 | 源码树 |
|---|---|---|
| A 参考 | 81beb5e3bf8cbfa0133b899b9ded5635421ae95a | 4236aa20ea3267ae9bb3c214e48bd6f4d6804301 |
| B 优化 | 59276615127b9cef3d162f70768f85d30e33937b | 78b5081286c12bb13826b16dfd06ecbbe42a33f4 |

正式 release/v0.3.6.0=ae0c026102fdaa8af96feb2b8bc21969f703ad47 不变。A/B 均使用同一实际 ARM64 / Buildroot / Qt6.8.3 / EGLFS / Generic、业务程序、非HyRemote依赖、工具链、渲染策略、安全配置及独立构建目录，Release。共同配置 HYREMOTE_ENABLE_CPU_PROBE=ON、HYREMOTE_EXPERIMENTAL_QUICK_GL_PBO=ON、HYREMOTE_EXPERIMENTAL_QUICK_ACTIVITY_WAKE=ON。为 A1、B、A2 分别设置独立可写 HYREMOTE_CPU_PROBE_FILE；不设置逐帧 trace。探针每进程上限1800秒，从实际探针启动计算，提前确认覆盖全部有效阶段及转换、预热。

工具源文件和验证记录与研发实际验证原件字节相同，SHA256见本目录 SHA256SUMS.txt。A 从工具提交提取此目录，不把工具提交当产品构建输入。不得自行修改产品、探针、采集器或分析器；不重复已通过的云端测试，不另建流程。

## 2. 开发 CodeBuddy A：一次构建、一次交付

校验 SHA256SUMS.txt（现有 sha256sum 或等价工具）。按已有用户工程/交叉编译配置分别构建两份 SDK/Generic 完整部署构件。在相同实际目标工具链和 sysroot 下编译本目录 hyfieldcollect.cpp（C++17）：实际已配置的 C++ 编译器命令加 -std=c++17 -O2 -Wall -Wextra hyfieldcollect.cpp -o hyfieldcollect，继承实际ABI/工具链参数；核对 ELF AArch64、依赖、执行权限、部署路径。目标不安装Python、sudo、新工具。不把 x86 编译器当交叉编译器；有现成非生产执行环境时只执行 --version 和一次获准 check，无则如实NOT_RUN，由B在原许可预检确认。禁止提前启动生产程序或扩大权限。

一次完整交付 P01–P06：
- P01 原生运行方案：同一业务程序/依赖，不加载HyRemote，明确实际合法启动及恢复方法。
- P02 A/B各完整可部署构件及当前生产原部署完整回滚构件；不得只交一个缺依赖的so。
- P03 实际启动/切换/恢复说明、实际诊断路径/监听端口、采样及1800秒覆盖、原部署安全约束。
- P04 本目录完整说明和采集器 AArch64 二进制（随正常构件传递）、离线复核器及字段定义、实际执行路径和合法权限、check操作说明。
- P05 GitLab实际两SHA/tree、工具目录提交及SHA256、实际Kit/工具链/ABI/编译选项、所有部署文件/采集器尺寸和SHA256、真实依赖及加载路径。
- P06 构建结果、ELF/ABI/依赖预检和非生产预检或NOT_RUN、回退准备情况。

自审P01–P06完整性后通过Human既有专用工具一次传递全部构件和说明给B；不需要Human另行下载、传递本目录ZIP。缺项一次列全及影响，A无需访问GitHub，不改GitLab镜像规则，不操控生产设备。

## 3. 测试 CodeBuddy B：条件式准入和完整执行

收到P01–P06后立即核对全部文件哈希、合法操作/回退、采样和完整脱敏证据回填能力。使用实际用户Viewer，同一设备、业务负荷、分辨率、启动入口/容器、渲染、安全配置及RFB端口，单实例EGLFS/DRM。R0实际无HyRemote Runtime/plugin/监听；A1/B/A2分别独立PID，臂内不重启。按 /proc/<pid>/maps 核对实际映射的Runtime、Generic插件并与P05核验SHA256；采集器只确认映射模式，不能代替实际哈希。实际许可、构件、回退、证据回传、业务可比性及采样预检齐备后，在原授权范围内一次确认即执行；无需额外等待Cloud重复技术授权。正式切换/恢复仅有权人员按既有流程操作，禁止临时容器、停守护、降低认证、擅自重启或安装工具。任一关键条件缺失则不开窗，一次回报全部缺项。

采集器须位于与被测进程合法共享 /proc、TCP 命名空间和单调时钟域的环境，不提权。获准切换后核对首个有效schema2探针样本，实际运行身份、剩余1800秒覆盖；此为同一次现场试验的预检，不另外开展一次测试。命令形式（由P03提供实际路径、PID、端口；不要照搬虚构路径）：

    ./hyfieldcollect --version
    ./hyfieldcollect --clock
    ./hyfieldcollect check "$PID" "$PORT" R0_FIXED "$EVIDENCE"
    ./hyfieldcollect stage "$PID" "$PORT" R0_FIXED "$EVIDENCE"

check 只读单条快照，stage 自动按阶段60/120秒采样，输出BEGIN/每15秒PROGRESS/PASS；独立硬超时，失败保留.partial.jsonl，不覆盖或重试。四臂共享新建证据目录，每臂替换真实PID。R0使用与后续一致的计划监听端口用于验证未监听。保存实际命令日志和退出码；不能用管道掩盖非零返回。--clock 输出单调ns和UTC epoch ns，用于实际启动、首帧、连接、断开、导航、异常、恢复事件；真实采样首末时间作为稳定窗口界限，不混入转换或预热。

| 臂 | 阶段 | Viewer | 秒 | 操作 |
|---|---|---:|---:|---|
| R0 | R0_FIXED | 0 | 60 | 原生固定页 |
| R0 | R0_NAV | 0 | 60 | 本机获准导航 |
| R0 | R0_RETURN | 0 | 60 | 返回固定页 |
| A1 | A1_IDLE | 0 | 60 | 参考固定页 |
| A1 | A1_FIXED1 | 1 | 120 | 首帧正确后保持固定页 |
| A1 | A1_POST1 | 0 | 60 | 完全断连 |
| A1 | A1_NAV | 1 | 60 | 重连后获准导航 |
| A1 | A1_RETURN | 1 | 60 | 保持连接返回固定页 |
| A1 | A1_NAVPOST | 0 | 60 | 完全断连 |
| B | B_IDLE | 0 | 60 | 优化固定页 |
| B | B_FIXED1 | 1 | 120 | 首帧正确后固定页 |
| B | B_POST1 | 0 | 60 | 完全断连 |
| B | B_FIXED2 | 1 | 120 | 重连固定页 |
| B | B_POST2 | 0 | 60 | 完全断连 |
| B | B_FIXED3 | 1 | 120 | 重连固定页 |
| B | B_POST3 | 0 | 60 | 完全断连 |
| B | B_NAV | 1 | 60 | 独立重连，获准导航 |
| B | B_RETURN | 1 | 60 | 保持连接返回固定页 |
| B | B_NAVPOST | 0 | 60 | 完全断连 |
| A2 | A2_IDLE | 0 | 60 | 同一参考固定页 |
| A2 | A2_FIXED1 | 1 | 120 | 首帧后保持固定页 |
| A2 | A2_POST1 | 0 | 60 | 完全断连 |

22阶段共1620秒有效采样：R0 3min、A1 7min、B 13min、A2 4min。B臂有效780秒；1800秒探针上限需覆盖转换和预热。总维护窗口由运维批准并留恢复余量（建议不超过45分钟）。每阶段稳定后开始；导航期间执行各臂同样获准操作。断连归零尽快开始60秒采样；保持同一进程，三轮静态与导航分开。发现非零退出、时间超限、连接异常、进程变化、错版、黑屏、业务异常、资源压力、安全风险、回退条件不成立，停止，保留证据并按原流程恢复；不现场减项、重试、改程序或扩大权限。

## 4. 证据一次回填 #1008

保留22个阶段原始JSONL（包括所有失败/partial文件），各诊断臂完整未经截断的原始日志（分别命名 A1-probe.jsonl、B-probe.jsonl、A2-probe.jsonl）；同一证据目录保存阶段事件、哈希、实际环境、脱敏日志及恢复记录。外部数据含真实PID/start ticks、CPU累计utime/stime及CLK_TCK、系统CPU ticks、单调/UTC/boottime、采样耗时、RSS/PSS/RssAnon/PrivateDirty、线程、实际进程所属TCP连接、Send-Q；内部完整49项stage的calls/cpu_ns/wall_ns/bytes/cpu_samples_missing及GL资源计数，不删行、不伪造缺项。

在现有离线分析电脑（非HMI）可运行：

    python hyfieldaudit.py "证据目录" --output "证据目录之外的新audit.json"

离线脚本仅标准库，返回0表示结构通过而非产品达标，返回2保留原始缺项，不触发现场重测；无现成Python直接提交原件由Cloud复算，不安装新软件。

E01环境及身份：实际A/B SHA/tree、P01–P06与构件实际加载哈希、工具链/OS/Qt/GPU/后端/Viewer/业务匿名身份/安全及实际可比性、时钟映射、探针1800秒覆盖。
E02过程：22阶段全部实际边界、时长、连接/样本数、操作和转换、异常和恢复、未执行项。
E03统计：各阶段CPU均值/P50/P95、内存起末峰、线程/连接/Send-Q、可比性及漂移；无离线分析能力则提交原始数据由Cloud复算。
E04完整外部JSONL，E05完整内部JSONL及实际后端日志，E06真实Viewer首帧/画面/刷新/安全导航/重连/业务响应/异常及恢复，E07文件索引、行数、大小、SHA256、缺项、传递/回读结果。通过既有获准证据渠道一次直接回填 https://github.com/skawu/HyRemote/issues/1008 。提前验证Cloud可回读；不能公开的原件受控保留，只回传获准脱敏内容，不泄露凭据、真实网络地址、私有源码、客户及业务画面；关键证据无法合法回传则开窗前阻塞。B不让Human拆分原始数据或写技术报告。

## 5. 目标及证据范围

CPU 100%=一核：0V相对有效R0≤3pp，1V固定相对0V均值≤10pp/P95增量≤20pp，断开稳定窗相对连接前≤3pp。PSS：0V相对R0≤32MiB，1V稳态≤32MiB，正常导航峰值≤64MiB，断连60秒残留≤8MiB；RSS残留≤16MiB；三轮末较首轮断连PSS≤4MiB且无持续增长；0V SDK活跃像素/PBO/合成及编码缓存为零。正常画面、输入、有效刷新和业务响应不退化，不靠降帧换性能。参考A1/A2漂移、环境/负荷不等价则INCONCLUSIVE，Cloud独立复算及最终判定。

ARM64原生run48704967853 6/6，run48705948979 完整1080p软件GL对照，静态断连PSS约31.77→8.20MiB（仍超过8目标）；CPU总改善小于参考漂移。非实际RK3588/Mali资格。取证工具已实际Linux x86_64编译、真实61秒采样、socket正负例、超时、中止、原始证据保护、旧ARM64 probe数据离线复算，详见verification.txt；目标ARM64工具自身编译/ABI/权限及22阶段实际验收仍未执行。不得宣称已现场通过。本目录仅诊断分支，正式产品及发行ref不变，不为工具入库重复CI。
