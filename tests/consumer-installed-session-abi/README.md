# P03a 会话 ABI 独立开发资格 / Independent development qualification

P03a's fixed v1.0 header is `HyRemote/hysessionabi_v1.h`; it extends neither
CONTROL table nor the ordinary `RemoteAccess` ABI. Normal
`RemoteAccessControlV1::begin` still rejects non-CONTROL declarations before
create. Only the explicit development `preflightSession` interrogates a
linked static Session table. An absent actual target is refused before
create. A coherent table is not a verified channel, and missing P04/P05 or
Host verification always prevents prepare/start, Ref/Grant issuance, input
and listening. A pre-prepare nonzero Run has no delivered epoch; do not
claim its zero counters establish cleanup. Four independent probe slots
are bounded and may remain quarantined until the dedicated process exits;
ordinary CONTROL has its unchanged separate capacity. This is not a
production session API, repeatable service probe, support or release.

P03a 固定 v1.0 会话表独立追加，不改变 CONTROL 表和普通接口。仅显式
`preflightSession` 开发资格可以查询、绑定受信静态表；普通 `begin`
在 create 前拒绝非 CONTROL。无实际目标、可信通道验证及必要后续数据表
不能 prepare/start 或发放 Ref/Grant，不启监听、不降级 RFB。预先创建但
未收到 prepare epoch 的 Run 不可因零计数假清理，四个独立预检槽饱和
明确拒绝；专用进程结束前保留隔离，原 CONTROL 容量不占用。
本测试不证明真实 PENDING/ACTIVE、认证、数据流或撤权完成。

Use a normal installed SDK (tests OFF), the same actual Qt6 Kit/compiler,
and two fresh processes with complementary cases. Replace both example
paths with the actual installation/Kit. Linux software desktop is only a
protocol/API check; Windows first target separately requires MSVC x64
C11 and Qt6.8.3. No external network is used.

```sh
sdkPrefix="$PWD/build-p03a/install"
qtPrefix="$HOME/Qt/6.12.1/gcc_64"
cmake -S tests/consumer-installed-session-abi -B build/p03a-consumer -G Ninja \
  -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$qtPrefix;$sdkPrefix" \
  "-DHYREMOTE_SESSION_ABI_INCLUDE=$sdkPrefix/include"
cmake --build build/p03a-consumer
QT_QPA_PLATFORM=offscreen build/p03a-consumer/hyremote-p03a-consumer --first
QT_QPA_PLATFORM=offscreen build/p03a-consumer/hyremote-p03a-consumer --second
```

Expected: table/ABI rejection, zero ordinary SESSION creates, zero SESSION
prepare/start/destroy, no listening or clients; four quarantine slots, a
fifth refusal, old CONTROL settled independently and a separate default
RemoteAccess responds with real LocalHost RFB.
