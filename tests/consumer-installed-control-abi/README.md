# Installed control ABI consumer / 安装 SDK 控制接口消费示例

The default project remains the independent, Qt-free P01a C declaration
consumer. Enable the separate P02c linked-provider configuration only with
a normal (tests OFF) installed C++ SDK and the approved Linux x86-64 GCC
toolchain used to build it.

默认工程仍只验证 P01a 的安装 C 声明，不依赖 Qt。P02c 为单独
启用的 Linux x86-64 GCC 受控资格示例，采用正常无测试宏安装的 C++ SDK。

```sh
cmake -S . -B /path/to/independent-build \
  -DCMAKE_PREFIX_PATH="/absolute/installed/HyRemote;/absolute/Qt" \
  -DHYREMOTE_CONTROL_ABI_INCLUDE=/absolute/installed/HyRemote/include \
  -DHYREMOTE_LINKED_CONTROL_CONSUMER=ON
cmake --build /path/to/independent-build --target hyremote-linked-control-consumer
QT_QPA_PLATFORM=offscreen /path/to/independent-build/hyremote-linked-control-consumer
```

The installed host also clears the extension and completes an actual
LocalHost-only standard RFB handshake using an offscreen QWidget (not
a native display or UI qualification).

The C11 static provider is compiled from `hycontrolprovider.c` using the
installed C ABI alone. The host uses `find_package(HyRemote CONFIG REQUIRED)`,
`HyRemote::RemoteAccess` and the optional `RemoteAccessControlV1.h`.
Its actual C compiler tag and table object size are passed by the explicitly
linked application. Consumer and SDK compiler/Qt version must match; this
is not proof against malicious code in the same process.

C11 提供方只包含安装的 C ABI，使用真实静态链接及同 C/C++ 编译器。
宿主经安装包查找，从显式链接的 C 单元取得真实编译 ABI 标记及表
对象长度。应用代码为信任授权边界，不是进程内恶意代码沙箱。

1. `registerLinkedProvider` OK means the explicit registration parameters
   passed; it does **not** mean provider capabilities were accepted or started.
2. `begin` queries and validates the actual provider, creating only a
   non-listening CONTROL run. Ordinary `RemoteAccess::start()` rejects this
   selection, never falls back implicitly.
3. `requestStop` then `pollStop` are owner-thread operations. A timeout is
   quarantine, not settlement. Retry an explicit independent observation
   until OK; `clear` must reject while any Run remains unconfirmed. A
   broken create returning a nonzero Run before prepare cannot prove an
   issued epoch and stays quarantined even on an all-zero epoch-0 report.
4. `clear` after settlement explicitly restores eligibility for ordinary
   default RFB. Facade destruction only detaches an unresolved linked
   Run without invoking provider code; retired runs can be revisited only
   by the original owner thread. Quarantine never permits force unload.

注册成功仅代表显式注册参数准入，实际表及能力由 begin 查询；CONTROL
仅为非监听控制运行，普通 start 不回落 RFB。由同一宿主线程请求停止并
检查结清，超时隔离不得强销毁；明确结清后 clear 才可回到默认 RFB。

This is restricted development qualification, not supported third-party
deployment, dynamic loading, commercial protocol, data/input/lease plane,
module unload, Windows end-user qualification, or a release claim.
