# 宿主远程服务：接入、认证、状态与水印

> 语言 / Language：**中文** ｜ [English](../en/guide/hyhost-service-usage.md)

本指南针对已有 Qt 应用的开发者和部署人员，使用 V0.3.6.0 已有公开 SDK 能力。四种接入方式共用一个 Runtime；宿主开启服务，独立 Viewer 发起连接，两者的连接状态不是同一个概念。本指南不承诺新接口或新的平台资格。

## 1. 选择接入方式并核对 SDK

| 应用 | 接入方式与可运行示例 |
| --- | --- |
| Widgets 或 Quick，可修改 C++ 源码 | [Widgets C++](../../examples/learning/01-widgets-cpp/)，[Quick C++](../../examples/learning/02-quick-cpp/) |
| Quick，使用声明式 API | [QML](../../examples/learning/04-qml/) |
| 无需修改业务源码，保持原 Qt 平台 | [Generic Plugin](../../examples/learning/03-generic/) |
| 需要专用平台入口且满足精确 Qt private ABI | [QPA](../../examples/learning/05-qpa/) |

按[兼容矩阵](../compatibility.md)选择已支持的 Qt、编译器、架构和入口，再按[安装](install.md)及[接入](integrate-your-project.md)完成构建、链接和部署。QPA 要求精确 Qt 版本及 Kit；不要把同一大版本等同于 private ABI 兼容。下面的认证示例需要安装时启用相应前端与传输安全（OpenSSL Crypto），如 Windows：

```powershell
.\build.cmd install --security
```

Qt6/CMake 用户从实际安装根目录的 `HYREMOTE-MANIFEST.txt` 核对 Kit、所选入口及 `TRANSPORT_SECURITY_CAPABILITY`。Qt5.15 Windows C++/Widgets 用户按 [qmake 源码构建与应用接入](install.md#qt-515qmake-源码构建与应用接入) 使用原生 qmake（不是上面的 build.cmd），在同一 MSVC Kit 构建前设 `HYREMOTE_WITH_TRANSPORT_SECURITY=1` 和匹配的 OpenSSL Crypto 开发/运行库路径 `OPENSSL_ROOT`；安装前缀没有 Manifest，按安装指南核对头文件、导入库、DLL 和 `hyremote.pri`，部署匹配的 Crypto DLL。两条路线都须核对实际运行报告。构建启用安全能力**不等于**启动时已启用认证。下述以已部署程序、独立 VNC Viewer、同机回环 `127.0.0.1:5921`、只读观看开始。不要使用默认的全 IPv4 监听地址在不可信网络试验。

## 2. 首次配置连接密码

在版本库和应用分发目录之外，为每个宿主实例创建自己的受保护目录，如 Windows 的 `C:\Users\<用户>\HyRemoteHost\app1`；仅运行宿主的账户和经授权的维护人员可以读写，避免继承不必要的共享权限。POSIX 可使用 `umask 077`、目录权限 0700、文件权限 0600。

在此目录写入非秘密的 `security.conf`：

```ini
version=1
credentialId=maintenance
passwordFile=password.txt
```

用受保护的本地编辑器另外创建 `password.txt`，以 UTF-8 无 BOM 保存自行选择的 **8 个 ASCII 字符**，一行，无其他字段。不要把密码放到命令行、环境变量、描述文件、版本库或日志。现有认证为传统 RFB/VNC 认证，相应文件读取要求是非空、最多 8 字节、单行（可有 LF 或 CRLF 行尾），密码文件开头的 UTF-8 BOM、内嵌或末尾的 NUL 字节均会被拒绝；其他既有合法字节及 LF/CRLF 行尾规则不变。非法输入不会被静默截断，认证启动会安全拒绝而不会回退到未认证。请在受保护目录中用安全编辑器恢复合法的密码文件，错误提示不会回显密码内容。文件内是原始密码；文件保护由部署方负责。文件路径相对于描述文件目录解析。

此版本没有公开的密码读取、直接设置、在线改密或安全存储 API。`HYREMOTE_SECRET_FILE` 只是路径选择与诊断，不是密码提供者。认证并不加密画面或输入；`AuthenticatedEncrypted` 尚不可用且失败关闭，不能降级为未认证。默认未认证、未加密安全模式只适用于隔离可信环境，**禁止直接暴露至互联网**。[安全说明](../security.md)。

## 3. 四种入口：选择其一运行

**C++**：在已创建、有效的顶层 `QWidget` 或 `QQuickWindow` 的应用中，使用持久存在的对象（例如由窗口的拥有者持有）配置并启动；`configPath` 为上节实际描述文件的绝对路径。在停止态配置所有属性：

```cpp
#include <HyRemote/RemoteAccess.h>
// 在现有窗口及 configPath 已初始化的作用域中：
HyRemote::RemoteAccess remote(&window);
const bool configured =
    remote.setListenAddress(QHostAddress(QStringLiteral("127.0.0.1"))) &&
    remote.setPort(5921) &&
    remote.setSecurityProfile(HyRemote::RemoteSecurityProfile::Authenticated) &&
    remote.setSecurityConfigFile(configPath) &&
    remote.setRemoteInputEnabled(false);
HyRemote::RemoteWatermark mark;
mark.text = QStringLiteral("内部资料");
if (!configured || !remote.setWatermark(mark) || !remote.start()) {
    // 读取 remote.lastError()，不要忽略失败；
    // 在用户触发重试前修正配置。
}
```

确保对象在事件循环期间存活，退出时 `remote.stop()`。V0.3.6.0 调用方仍使用 `remote.state()`、`remote.connectedClientCount()` 与 `remote.lastError()` 查询；该正式版不包含下面的订阅接口。

**V0.3.7.0 研发展开（develop 新 SDK，未正式发行）**：可使用同一个 `RemoteAccess` 读取类型化状态并订阅，而不解析诊断文本或使用轮询。将以下示例放在上面的 `remote.start()` 之前、创建 `remote` 的同一应用线程；订阅句柄应与应用 UI 保持一致的生命周期。

```cpp
#include <QLabel>
// 已构造 remote；状态标签由接入应用持有。
QLabel statusLabel;
auto subscription = remote.subscribeStatusChanged(
    [&statusLabel](const HyRemote::RemoteAccessStatus &status) {
        const QString endpoint = status.effectiveListenAddress && status.effectivePort
            ? QStringLiteral("%1:%2")
                  .arg(status.effectiveListenAddress->toString()).arg(*status.effectivePort)
            : QStringLiteral("未监听");
        const bool running = status.state == HyRemote::RemoteAccessState::Running;
        statusLabel.setText(QStringLiteral("%1 | 绑定：%2 | 已连接：%3%4")
            .arg(running ? QStringLiteral("运行中") : QStringLiteral("未运行"))
            .arg(endpoint).arg(static_cast<qulonglong>(status.connectedClientCount))
            .arg(status.lastError ? QStringLiteral(" | 有错误") : QString{}));
    });
if (!subscription.isValid()) {
    // 未建立订阅（如无应用线程事件调度器或观察者容量已满）。
    // 可读取 remote.status()，并在具备事件循环时重新注册。
}
// ... remote.start()；退出或释放 UI 前：
subscription.reset();
```

`status()` 和订阅返回同源 Runtime 状态、实际绑定地址/端口、聚合连接数及产品级错误。只在 Running 且确有监听时提供有效端点；`0.0.0.0` 是绑定通配符，不是客户端应连接的地址，更不表示公网可达。回调在宿主应用线程的 Qt 事件循环中投递初始及去重后的状态；句柄移动转移所有权，销毁或 `reset()` 会撤销已排队回调，`RemoteAccess` 销毁同样撤销。它是有界当前状态观察，不是逐客户端事件审计流，事件循环堆积时可能舍弃较旧快照。Running 不等于有连接；连接数量不表示身份或授权。旧查询方法保持不变。不把此研发展开视为新平台资格。

**V0.3.7.0 develop 匿名会话观察（尚未正式发行）**：使用与状态相同的宿主线程、实际 RFB 接纳/断开事实。每次接纳产生新的临时随机标识；重连不是原会话，拒绝认证不产生标识。以下代码在已有 `remote` 对象启动前注册：

```cpp
QStringList activeSessions;
auto sessions = remote.subscribeClientSessionsChanged(
    [&activeSessions](const HyRemote::RemoteAccess::ClientSessions &value) {
        // resync=true：初次订阅或中间成员变化未被完整观察；幂等替换集合。
        // resync=false：相邻 revision，可对比前后集合获知匿名接纳/断开。
        activeSessions = value.ids;
    });
if (!sessions.isValid())
    activeSessions = remote.clientSessions().ids;
// 退出或释放 UI 前，停止观察：
sessions.reset();
```

它是当前成员观察而不是身份/授权记录或可靠审计流；队列最多保留64个快照，拥塞后的 revision 跳变显式标记 resync。停止/重绑/新运行撤销未投递的旧代成员快照，新代初次观察标记 resync，不得将标识关联真实用户。旧查询和订阅 ABI 保持不变。

宿主可通过 `remote.requestDisconnectClient(id)` 请求结束当前匿名 RFB 会话；应由用户在本应用中明确选择并确认当前列表中的会话。返回 true 表示请求已受理（工作线程异步处理），不是已经断开；应观察该 ID 从 `clientSessions()` 或订阅集合中移除后再显示完成。无效、已受理、已退役、其他实例或监听停止的 ID 返回 false。只影响选中会话；不是封禁该用户或永久阻止重连。重连将得到新 ID。调用必须在宿主线程，不等同认证、跨模块授权或 Control-only 撤销。

**只撤销控制、保留观看（develop）**：宿主确认所选当前匿名会话后调用 `remote.requestRevokeClientControl(id)`（QML 同名方法）。返回 true 仅为受理；宿主可在等待期间通过 `clientControlState(id)` 查询 `pending`，只有 `revoked` 才表示工作线程已阻止该会话新输入并提交其已有按键/按钮释放。它仍在成员列表中并可接收画面；其他会话不受影响。查询状态还包括 `allowed`（原宿主输入配置允许）、`view-only`（原配置不允许输入）、`unavailable`（无当前有效会话/断开中/停止）。通常只有 `allowed` 可提交撤销，显式单控制者模式也允许取消 `grant-pending`；重复或旧 ID 返回 false。该 API 不增加控制权限，同一连接不可重新授予；重连产生新 ID 并遵循原宿主配置。不能撤回已提交给下游的输入，`revoked` 不代表目标应用或设备已确认释放；它不是身份认证、独占控制或完整 T1/T2 资格。

**宿主显式单控制者模式（develop，限当前标准 RFB Runtime 实例）**：停止服务后由受信本地宿主设置 `remote.setExclusiveClientControlEnabled(true)`（QML `exclusiveClientControlEnabled: true`），并显式启用 `remoteInputEnabled`。原默认多控制者策略不变；输入关闭始终拒绝授予。新接入一律 `view-only`；宿主向当前匿名 ID 调用 `requestGrantClientControl(id)`，返回 true 仅表示排队，`grant-pending` 不是授权，只有工作线程实际确认的 `allowed` 可输入。工作线程须等待已接收的完整或半包消息按旧权限消费完毕才确认授予；不保证网络在途字节的发送时间。一时仅有一个授予/控制者；先向 A 请求撤销，等待其 `revoked`（真实工作线程隔离、已持输入释放提交），再明确授予另一个未撤销的 B。若 A 断开，列表移除不等于释放完成；在工作线程实际完成前 B 的请求返回 false，之后由宿主重新明确请求。撤销或断开后的旧 ID 不重授；重连新 ID 仍仅观看。授权只适合受信宿主控制面，**不得把授权动作放入远程可操作的被采集界面**。这不是认证用户身份、跨实例 Scope、Lease、设备执行确认或物理释放证明。


**QML（develop SDK）**：在现有窗口内加入以下对象，`configPath` 是应用提供的实际路径。完成配置后再通过应用的启用操作设置 `access.enabled = true`；停止设置为 false。

```qml
import HyRemote

RemoteAccess {
    id: access
    target: mainWindow
    enabled: false
    listenAddress: "127.0.0.1"
    port: 5921
    securityProfile: RemoteAccess.Authenticated
    securityConfigFile: configPath
    remoteInputEnabled: false
    watermarkText: "内部资料"
    onStateChanged: console.log("Remote state:", state)
    onConnectedClientCountChanged: console.log("Clients:", connectedClientCount)
    // 以下为 develop 新SDK：替换匿名集合，revision 跳变时需重新同步。
    property var anonymousCurrent: []
    onClientSessionsChanged: anonymousCurrent = clientSessionIds
    // 确认选定当前 ID 后，调用 access.requestDisconnectClient(selectedId)；
    // true 只是受理，收到下面的成员变化再显示完成。
    onErrorChanged: console.log("Remote error code:", errorCode)
}
```

V0.3.6.0 应省略 anonymousCurrent 属性与 onClientSessionsChanged 处理器。develop QML 路径同样最多保留64个成员快照，revision 跳变设置 clientSessionsResync。状态与连接数量可直接绑定到应用标签，错误可显示 `errorString`；不要把完整报告或文件内容输出到公开日志。

**Generic / QPA**：在宿主启动进程的 PowerShell 环境中设置描述文件的实际绝对路径与实例专用状态目录（目录父级须存在、可写），使用下面两条命令之一。将 `MyApp.exe` 替换为实际已部署应用路径：

```powershell
$env:HYREMOTE_CONFIG_FILE = 'C:\ProtectedHost\app1\security.conf'
$env:HYREMOTE_STATE_DIR = 'C:\ProtectedHost\app1\state'
.\MyApp.exe -plugin "hyremote:address=127.0.0.1;port=5921;input=false;security=authenticated;watermark=INTERNAL"
```

QPA 使用同样环境，改用：

```powershell
.\MyApp.exe -platform "hyremote:hyremote-address=127.0.0.1:hyremote-port=5921:hyremote-input=false:hyremote-security=authenticated:hyremote-watermark=INTERNAL"
```

推荐使用环境变量传递描述文件路径，避免 Windows 盘符与 QPA 分隔符冲突。互斥运行四个入口，避免占用同一端口。Generic 保留原 Qt 平台，QPA 则需要专用部署载荷。零代码路线通过实际应用进程诊断获知启动状态，而不是调用不存在的管理 API。

### 3.1 实际运行的状态学习示例（develop SDK）

现有 01 Widgets/C++ 与 04 QML 学习示例使用同一公共 Runtime 状态 API。C++ 用 `status()` 读取初始快照，保留 `subscribeStatusChanged()` 的撤销句柄到窗口生命周期结束；QML 直接绑定 `state`、`connectedClientCount`、`hasEffectiveEndpoint`、`effectiveListenAddress`、`effectivePort` 和 `errorCode`。不轮询、不解析日志。窗口显示实际状态、有效绑定端点、当前已连接查看器数（不是身份或授权数）、远程输入请求及去敏错误类别。绑定 `0.0.0.0` 只表示监听所有适用 IPv4 地址，连接时须使用实际宿主地址；没有有效端点时显示“未监听”。错误提示不显示描述文件、秘密或本机敏感路径。

在与当前应用一致、适用 Qt6 Kit 的已安装 SDK 中启用示例并从安装树 `bin` 运行。以下两条命令使用不同端口，仅本机回环、默认仅查看，不启用认证或加密（不是上面的认证验收）。在项目源码根目录执行实际安装（Kit 路径为示例，替换为本机值）。

**Windows PowerShell**

```powershell
$qtPrefix = 'C:/Qt/6.8.3/msvc2022_64'
& .\build.cmd install --integrations=cpp,qml --examples "--qt-prefix=$qtPrefix" --build-dir=status-sdk --no-prompt
& .\status-sdk\install\bin\hyremote-learning-01-widgets.exe --loopback --port 5921 --language zh-CN
& .\status-sdk\install\bin\hyremote-qml-basic.exe --loopback --port 5922 --language zh-CN
```

**POSIX (Linux)**

```bash
qtPrefix='/opt/Qt/6.8.3/gcc_64'
sh ./build.cmd install --integrations=cpp,qml --examples --qt-prefix="$qtPrefix" --build-dir=status-sdk --no-prompt
./status-sdk/install/bin/hyremote-learning-01-widgets --loopback --port 5921 --language zh-CN
./status-sdk/install/bin/hyremote-qml-basic --loopback --port 5922 --language zh-CN
```

示例逐个运行（上一进程关闭后再执行下一条）。使用兼容标准 RFB 的本机 Viewer，输入对应 `127.0.0.1` 与端口。连接前为“运行中/已连接查看器 0”，连接后为 1，断开后为 0；若监听被占用，示例不宣称 Running，保留窗口可见错误，实际监听为“未监听”。使用 `--language en` 查看英文。Qt5 C++ 接入保持既有 qmake/适用 Kit 合同，QML 示例不属于 Qt5。本节为实际 API 学习示例，不代表所有平台、安装和安全联合验收均已通过。

## 4. 连接状态、正确与错误认证

1. 从宿主确认 `STATE=Running`、`LISTENER_EFFECTIVE`、`SECURITY_PROFILE` 和 `SECURITY_ENABLED`，并核对远程输入未启用。仅运行状态并不意味着客户端已连接。
2. 使用独立支持传统 VNC 密码认证的 Viewer，输入回环地址和 5921 端口（不同 Viewer 地址格式可能不同），用正确密码连接并确认实际窗口首帧以及静态水印。公共的 HyRemoteTool 不应作为此认证步骤的证明。
3. C++ 查询或 QML 绑定的 `connectedClientCount` 在连接后反映聚合数量，断开后回落到 0；这个数字不是账户、客户端 IP 或授权记录，V0.3.7.0 develop 新增匿名当前会话集合和单会话断开请求，不提供真实客户端身份。零代码入口记录实际日志并观察 Viewer 成功或失败。
4. 断开后使用错误密码重连，预期不接纳连接、不显示画面；再用正确密码接回。禁止用未认证模式掩盖认证失败。

`Unavailable` 表示运行中的命名网卡失去有效 IPv4 地址、监听暂不可用；网卡恢复后可自动重新建立。它不是 `Stopped`。修改配置前必须停止。初次启动失败可返回 Stopped 并保留错误；不可恢复的运行故障可为 Faulted，应停止再修复。

## 5. 修改密码及远程输入授权

1. 经授权维护人员执行停服务：C++ `stop()`、QML `enabled = false` 并检查 Stopped；在 Generic/QPA 正常退出宿主应用后再操作。所有连接应已断开。
2. 在保护目录中用安全本地编辑器替换 `password.txt`，遵循首次配置格式。保留描述文件路径和防护权限。
3. 按原入口重新启动且验证认证仍启用；旧密码应失败、新密码应成功，实际画面及状态应恢复。错误、缺失、不可读的文件或不支持的安全 profile 必须不建立弱安全监听，检查错误并修复后重试。
4. 如经授权需要控制，停止后将 C++ `setRemoteInputEnabled(true)`、QML `remoteInputEnabled: true`、Generic `input=true` 或 QPA `hyremote-input=true` 配置为启用，再启动并在非生产应用验证。撤销同样先停止再关闭，确认连接已断开、下一次连接只能观看。不能把客户端请求控制等同于宿主授权。

## 6. 水印配置、关闭及重启

水印只影响远端画面，不改变本地 UI。默认关闭；显式文本打开，默认右下角/0.35/16pt/白色。可设置位置、透明度、字号、颜色；见[完整参数](integrate-your-project.md)。在第 3 节的 C++ `mark` 中修改 `position`、`opacity`、`fontPointSize`、`colorRgb`；在 QML 对象相应设置 `watermarkPosition`、`watermarkOpacity`、`watermarkFontPointSize`、`watermarkColor`。全部属性在停止态配置。Generic/QPA 以对应完整启动参数配置。仅改位置等而未提供文字的零代码启动参数不受支持。

停止后明确关闭：C++ `clearWatermark()`；QML `watermarkText = ""`；Generic 将原水印参数替换为 `watermark-state=off`；QPA 替换为 `hyremote-watermark-state=off`。再启动以执行持久化清除，检查远端画面不再显示水印。

显式策略在启动时持久化到 `<状态目录>/watermark.policy`，不是调用 setter 时。下次启动未显式指定时恢复；显式配置或关闭优先。不同进程分别设置独立的 `HYREMOTE_STATE_DIR`。同一进程中的旧 QML 对象可继续使用不同描述文件目录派生状态目录（不要设置会覆盖这些目录的进程级 `HYREMOTE_STATE_DIR`）；develop SDK 的 C++ 和 QML 命名实例均可使用 `setInstanceScope(id, stateDirectory)` 显式选择独立目录。若要验证重启恢复，下一次运行去掉显式水印配置，而非每次重新覆盖。文件损坏或策略无效会拒绝远端输出，本地应用仍可运行；停止并提供有效完整策略或明确关闭后再启动，不应删除或忽略错误以掩盖问题。未实现图片、动态变量和模板水印。

**QML 命名实例（develop SDK）**：应用先为每个实例准备专用、绝对、已存在且可写的状态目录；ID 为 1–64 位小写 ASCII 字母/数字，首位为字母或数字，其余允许下划线和连字符。若使用安全描述文件，文件必须属于该实例的同一目录。不要在对象初始属性中先写入水印，先选择作用域：

```qml
RemoteAccess {
    id: namedAccess
    target: mainWindow
    enabled: false
    listenAddress: "127.0.0.1"
    remoteInputEnabled: false
    function configureNamed(id, stateDir, configPath) {
        if (!setInstanceScope(id, stateDir)) {
            console.warn(errorCode, errorString)
            return false
        }
        securityConfigFile = configPath
        securityProfile = RemoteAccess.Authenticated
        watermarkText = "内部资料"
        return true
    }
}
```

调用 `configureNamed` 成功后再启动；若恢复持久策略，省略水印赋值。停止后以同一 ID 和解析到同一规范目录的路径再次选择是幂等的，不会清除配置。ID 或目录冲突、不同作用域、无效目录均拒绝启动，不能退回旧目录；修正后在停止态重新选择预期作用域。首次选择若已经尝试过启动或提交水印，则必须创建新对象按上述顺序初始化；错误不会被普通属性更新或 `clearError()` 消除。运行中错误调用不会更改实际运行的服务，停止后必须重新确认作用域才能再次启动。旧代码不调用此方法时行为不变。

QML 提供只读 `resolvedWatermark` 映射及 `resolvedWatermarkChanged` 通知。原五个可写属性仍表示请求；没有显式请求时，可能从所选状态目录恢复不同的策略。映射包含 `valid` 与 `effectiveKnown`；仅策略有效时才有 `configuredEnabled`、`text`、`position`、`opacity`、`fontPointSize`、`color`。仅有效且 Running 时 `effectiveKnown` 才为 true，并给出 `effectiveEnabled`，表示当前运行服务已安装该策略，并非已观测每帧实际水印。`valid` 仅指水印策略有效，并不表示其他安全配置或监听均通过。无效不等于关闭，停止或不可用不等于已生效。该映射面向宿主进程内界面，包含水印文字，不应作为外发日志。通知由对象线程在配置及生命周期边界发出，不轮询外部文件；按正常停机、设置、启动流程操作，并以远端实际画面验收。

## 7. 失败诊断与独立验收

C++ 与 QML 调用 `diagnosticReport()`；Generic/QPA 从实际宿主进程日志读取启动报告，插件未加载不会有 Runtime 报告。核对安装身份、`STATE`、`CONNECTED_CLIENTS`、监听、安全、远程输入和 `WATERMARK_POLICY_ERROR` 等；按[排错指南](troubleshooting.md)处理。水印报告只提供文字长度，不包含文字；发送记录前仍应删除本机路径、端点等不必要的环境信息，绝不上传密码或描述文件内容。

对实际交付的 Qt/Kit 与入口，至少保留首帧、连接成功/失败、停改启的旧新密码、状态恢复、开启/关闭/重启水印和非法配置无弱安全监听的独立用户操作结果。记录源版本、安装身份、入口和实际环境。以上是验收步骤，不是已经完成所有四条路线实机验证的声明。
