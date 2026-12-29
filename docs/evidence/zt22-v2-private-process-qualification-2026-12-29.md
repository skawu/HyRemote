# ZT#22 V2 私有组件定向资格证据（2026-12-29）

仅 Human 08:18:12 已批准 f03af90e 的 Linux/C++ 私有组件实施；原生 08:19:26 继续。历史 PR1286 head 66a34b3bcc16bb23e1d8bd1ae1038a365678f766 / tree 21886a0e37192ba248d27a12de2c015fca355fb2 不改，现分支从该精确私有基线衔接，develop 基线 5cc77b5d23ed01dba3233be9c58e13f430b63a0f。无 public setter/start、无生产合入或发行。

## 实际编译与环境

- Qt 官网上 QtBase 6.8.3 Linux RHEL8 GCC x86_64 包，SHA1 ce7335772903412dc1f70a9d77e9b39d55e6e353 与官方值一致，SHA256 d8fe882cae71284a7ca906b70b42840376882fe96f22fce1ba5a7a70ceeec799；同版本官方 ICU companion SHA1 8c52041c897e4de0bc663821afe2efb39f259aa7 与官方值一致，SHA256 a2543496e1280c6fa348e0791def5026d5bde9e5749d9fc2244866ab0bee8aed。只解压到独立临时目录，不安装宿主组件。
- GCC14.2/Linux x86_64、实际工作路径是本人创建的独立 0700 UID1000 ext4 rw 目录，无块设备操作/故障注入到系统、无真掉电/系统冷重启。
- 使用现有 hytestsecuritydescriptor.cpp 源码入口和 hymanagedcredentialstore.cpp / hysecuritydescriptor.cpp，独立 direct g++（没有宣称完整 CMake/CTest、SDK消费或全量CI）。实际命令形态：

```text
g++ -std=c++17 -fPIC -O1 -DHYREMOTE_MANAGED_V2_PRIVATE_TEST -I "$QT/include" -I "$QT/include/QtCore" -I src/runtime/src src/runtime/src/detail/hymanagedcredentialstore.cpp src/runtime/src/detail/hysecuritydescriptor.cpp src/runtime/tests/hytestsecuritydescriptor.cpp -L "$QT/lib" -Wl,-rpath,"$QT/lib" -Wl,-rpath-link,"$QT" -lQt6Core -Wl,--wrap=renameat -Wl,--wrap=fsync -Wl,--wrap=write -o private-test
```

无宏生产门禁编译采用完全相同源、去掉 TEST 宏及 wrap；生产库不定义 TEST 宏，仅既有 CMake 私有测试 target 对 Linux/GNU|Clang 使用 PRIVATE macro/link options，平台资格仍明确 disabled，任何宿主输入不能启用。Direct test 工作目录是真实自有 ext4 目录（无设备操作）。

## 实际输出与 SHA256

```text
/dev/vdb ext4 rw,nosuid,nodev,relatime
700 1000 .
V2_SECOND_EIO_FRESH_PROCESS=REFUSED; fresh complete write + file sync + dir sync + rename + final dir attempt traced
V2_NEW_DURABLE_BARRIERS_FRESH_PROCESS=QUALIFIED_EXACT_INTENT; fresh write/barriers traced; original Unknown unchanged
MANAGED_V2_PRIVATE_TEST=PASS process-level fault injection only; physical cold restart NOT VERIFIED
MANAGED_CREDENTIAL_STORE=PASS
private_exit=0
MANAGED_V2_PRODUCTION_GATE=PASS
production_exit=0
```

private ELF a2f2b3eeb6a3517b9907eed85c77dc670fa849ac03a1560dfc6f87984c23ed0f；production-gate ELF c6a00c05d96b67ea90c5cb467248018e1f9d4c171183394f77e3e54c0ce43107；raw log f8c2141bfbe842f430d2e950a0509dcc0c49df457347636b73e182a9ee31ed1b。保留原始 synthetic test 源。仅测试 executable wrapper 在真实 rename 成功后注入下一目录 fsync EIO，且记录每次同次新 inode 的完整实际 write 数、正常 file sync、stage目录正常sync、实际rename、末次目录sync尝试；立即比对每次替换前/后 inode，避免跨两次替换后因 inode 合法重用产生错误断言。独立子进程重新获取真实实例锁后的两次故障均拒绝，下一独立子进程完成新的全部正常 barrier 才认同一精确 intent，不把原 Unknown 追认。不是实际物理介质故障。

另外同一次定向入口通过：旧 v1 legacy 安全描述符测试保留；scope/token/过期重复/无效第二输入零写、旧代 requalification 写故障 Unknown、已证本次失败非权威 stage 清理、未知 stage 保留、实际末次 scope 变化拒绝、PREPARED拒启及显式新 token 恢复、宽权限/硬链接/坏 checksum/旧managed-v1不认领。无宏生产构件明确拒绝且无 owner 写；不声称真实 Runtime/认证、正式 SDK 安装、Qt5/Windows、系统冷重启及生产持久 ext4 资格。全盘/共同故障、恶意同 UID、底层谎报仍非支持边界。

**HOLD**：私有证明有价值，真实受支持 ext4 文件系统与完整冷重启、生命周期 guard/认证/legacy bypass接合资格尚未闭合。无生产成功链，禁止以测试宏作为产品后端或以本次局部通过关闭 SR139/#22。
