# Host remote service: integration, authentication, status and watermark

> Language / 语言: **English** | [中文](../../guide/hyhost-service-usage.md)

This guide is for the developers and operators of existing Qt applications. It uses the public SDK capabilities available in V0.3.6.0. All four integration paths share one Runtime. The host opens the service and an independent Viewer connects; their connection states are distinct. This guide makes no promise of new APIs or platform qualification.

## 1. Select a route and identify the SDK

| Application | Integration and runnable example |
| --- | --- |
| Editable Widgets or Quick C++ application | [Widgets C++](../../../examples/learning/01-widgets-cpp/), [Quick C++](../../../examples/learning/02-quick-cpp/) |
| Quick with declarative configuration | [QML](../../../examples/learning/04-qml/) |
| No application source changes, native Qt platform retained | [Generic Plugin](../../../examples/learning/03-generic/) |
| Specialized platform entry, exact Qt private ABI | [QPA](../../../examples/learning/05-qpa/) |

Choose a supported Qt/compiler/architecture/route using the [compatibility matrix](../compatibility.md), then [install](install.md), [integrate and deploy](integrate-your-project.md). QPA requires an exact Qt version and kit, not merely the same major version. The authenticated examples below need the relevant frontend and transport security (OpenSSL Crypto) enabled in the SDK build. On Windows:

```powershell
.\build.cmd install --security
```

For Qt6/CMake, check the actual installation's `HYREMOTE-MANIFEST.txt` for kit, frontend and `TRANSPORT_SECURITY_CAPABILITY`. Qt5.15 Windows C++/Widgets users follow [qmake source build and integration](install.md#qt-515-qmake-source-build-and-application-integration) using native qmake, not build.cmd above. Before building in the same MSVC Kit, set `HYREMOTE_WITH_TRANSPORT_SECURITY=1` and `OPENSSL_ROOT` to the matching OpenSSL Crypto development/runtime package; the qmake installation has no manifest. Check installed headers, import library, DLL and `hyremote.pri`, and deploy the matching Crypto DLL. Verify the actual running report on both routes. Build capability does **not** activate authentication by itself. Start below with a deployed application, independent VNC Viewer, loopback `127.0.0.1:5921` and view-only access. Do not experiment with the default all-IPv4 listener on an untrusted network.

## 2. Set the first connection password

Create a separate protected directory for each host instance outside the repository and distributed application, for example `C:\Users\<user>\HyRemoteHost\app1`. Allow access only to the host account and authorized operators; avoid unnecessary inherited sharing permissions. On POSIX use `umask 077`, mode 0700 for the directory and 0600 for the files.

Create the non-secret descriptor `security.conf` there:

```ini
version=1
credentialId=maintenance
passwordFile=password.txt
```

Using a protected local editor, separately create `password.txt`, containing eight ASCII characters of your choice, one line, UTF-8 without BOM and no extra fields. Never put the password in commands, environment variables, the descriptor, the repository or logs. The legacy RFB/VNC authentication reader requires a non-empty single line of at most eight bytes (optional LF or CRLF terminator). A leading UTF-8 BOM or any embedded or trailing NUL byte is rejected. Other previously valid bytes and the existing LF/CRLF rules remain unchanged. Invalid input is not silently truncated: authenticated startup refuses it instead of falling back to unauthenticated access. Restore a valid password file with a protected local editor; error messages never echo the password. This is a raw password file; the deployment operator must protect it. The file path is resolved relative to the descriptor directory.

There is no public password getter, direct setter, live rotation or secure-storage API in this version. `HYREMOTE_SECRET_FILE` is a path selector reported diagnostically, not a password provider. Authentication does not encrypt pictures or input; `AuthenticatedEncrypted` is unavailable and fails closed, never weakening to unauthenticated access. The default unauthenticated, unencrypted mode is for isolated trusted environments only. **Do not expose it directly to the Internet.** See [Security](../security.md).

## 3. Run one of the four routes

**C++**: With a valid existing top-level `QWidget` or `QQuickWindow`, configure a long-lived object owned by the application. Here `configPath` contains the actual absolute descriptor path. Set all properties while stopped:

```cpp
#include <HyRemote/RemoteAccess.h>
// In the scope where window and configPath are already initialized:
HyRemote::RemoteAccess remote(&window);
const bool configured =
    remote.setListenAddress(QHostAddress(QStringLiteral("127.0.0.1"))) &&
    remote.setPort(5921) &&
    remote.setSecurityProfile(HyRemote::RemoteSecurityProfile::Authenticated) &&
    remote.setSecurityConfigFile(configPath) &&
    remote.setRemoteInputEnabled(false);
HyRemote::RemoteWatermark mark;
mark.text = QStringLiteral("INTERNAL");
if (!configured || !remote.setWatermark(mark) || !remote.start()) {
    // Inspect remote.lastError(); correct the configuration before retrying.
}
```

Keep the object alive during the event loop and call `remote.stop()` on exit. V0.3.6.0 still uses `remote.state()`, `remote.connectedClientCount()` and `remote.lastError()`; the released version does not have the following subscription API.

**V0.3.7.0 development (new SDK on develop, not a formal release)**: read a typed status and subscribe on the same `RemoteAccess` instead of parsing a report or polling. Place this example before `remote.start()` above, on the application thread which constructed `remote`; retain the subscription alongside the UI.

```cpp
#include <QLabel>
// remote has already been constructed; the application owns this status label.
QLabel statusLabel;
auto subscription = remote.subscribeStatusChanged(
    [&statusLabel](const HyRemote::RemoteAccessStatus &status) {
        const QString endpoint = status.effectiveListenAddress && status.effectivePort
            ? QStringLiteral("%1:%2")
                  .arg(status.effectiveListenAddress->toString()).arg(*status.effectivePort)
            : QStringLiteral("Not listening");
        const bool running = status.state == HyRemote::RemoteAccessState::Running;
        statusLabel.setText(QStringLiteral("%1 | Bind: %2 | Connected: %3%4")
            .arg(running ? QStringLiteral("Running") : QStringLiteral("Not running"))
            .arg(endpoint).arg(static_cast<qulonglong>(status.connectedClientCount))
            .arg(status.lastError ? QStringLiteral(" | Error") : QString{}));
    });
if (!subscription.isValid()) {
    // No subscription (for example, no application-thread dispatcher or observer capacity).
    // Read remote.status() and subscribe again once an event loop is available.
}
// ... remote.start(); on exit or before releasing the UI:
subscription.reset();
```

`status()` and notifications expose the same Runtime status, actual bound address and port, aggregate count and product error. The effective endpoint is present only for a running listener; `0.0.0.0` is a wildcard bind address, not a client destination or evidence of Internet reachability. The callback receives the initial status and distinct later snapshots on the application thread's Qt event loop. Moving the handle transfers ownership; destroying or resetting it revokes queued callbacks, and destroying `RemoteAccess` invalidates its handles. This is bounded current-status observation, not an individual-client event audit log: older snapshots may be discarded if the event loop falls behind. Running does not imply a client is connected, and the count is not identity or authorization. The old query methods are unchanged. This development addition does not qualify additional platforms.

**V0.3.7.0 develop anonymous session observation (not formally released)**: observe actual RFB admission/disconnection on the same runtime. Each admission has a new ephemeral random identifier; a reconnect is a new session, and rejected authentication creates no identifier. Register before starting your existing `remote`:

```cpp
QStringList activeSessions;
auto sessions = remote.subscribeClientSessionsChanged(
    [&activeSessions](const HyRemote::RemoteAccess::ClientSessions &value) {
        // resync=true: initial sample or missed membership transition; replace the set.
        // resync=false: adjacent revision; compare the previous and new sets for admission/removal.
        activeSessions = value.ids;
    });
if (!sessions.isValid())
    activeSessions = remote.clientSessions().ids;
// On exit or before releasing the UI, revoke the observer:
sessions.reset();
```

This is current membership observation, not identity, authorization or a reliable audit trail. The queue retains at most 64 snapshots; a revision gap explicitly marks resync. Stop/rebind/restart revokes queued membership samples from the retired run and the next current sample marks resync. Do not link the identifier to a real user. Existing status queries and subscription ABI stay unchanged.

The host may call `remote.requestDisconnectClient(id)` after the operator explicitly selects and confirms an ID from the current membership list. A true return means the request is queued for asynchronous worker processing, not that the peer has already disconnected. Display completion only after observing the ID removed from `clientSessions()` or the subscription. Unknown, already requested, retired, foreign-instance or unavailable listener IDs return false. Only that session is affected; this is not a permanent ban or a user identity. Reconnection gets a new ID. Call on the host owner thread; this is not authentication, cross-module authorization or Control-only revocation.

**Revoke control while retaining view (develop)**: after confirming the selected current anonymous session, call `remote.requestRevokeClientControl(id)` (same QML method). True only means queued. Use `clientControlState(id)` while waiting: `pending` is not completion; `revoked` means the worker fenced new input and submitted the existing key/button releases. The peer stays in the membership list and can receive frames; other peers remain unaffected. Other states are `allowed` (the host input configuration permits input), `view-only` (the existing configuration does not allow input), and `unavailable` (no current session, disconnect pending or listener stopped). Normally only `allowed` accepts revocation; explicit single-controller mode also permits cancellation of `grant-pending`; duplicate or stale IDs return false. This API never grants control. The same connection cannot regain control; reconnect creates a new ID subject to the original host configuration. Previously submitted downstream input cannot be withdrawn. `revoked` does not confirm target application/device execution; it is not authentication, exclusive ownership or complete T1/T2 qualification.

**Explicit host single-controller mode (develop, scoped to the current standard RFB Runtime instance):** while stopped, the trusted local host sets `remote.setExclusiveClientControlEnabled(true)` (QML `exclusiveClientControlEnabled: true`) and explicitly enables `remoteInputEnabled`. The default multi-controller policy is unchanged; disabled input always rejects grants. Every new admission starts `view-only`. The host calls `requestGrantClientControl(id)` for a current anonymous admission. True means queued; `grant-pending` is not authorization; only worker-confirmed `allowed` permits input. The worker consumes already buffered complete or partial messages under the prior policy before confirming the grant; this is not a claim about transmission timestamps of packets in flight. Only one pending/active controller exists. Revoke A and wait for `revoked` (worker fence and held-input release submission), then explicitly grant another non-revoked B. On disconnect, disappearance from the list is not release completion; requests for B fail until the worker finishes, then the host explicitly retries. Revoked/retired IDs cannot be granted again; a reconnect starts view-only with a new ID. Use this only in the trusted host control plane, **never place grant actions in the remotely operable captured UI**. This does not establish authenticated user identity, cross-instance Scope, Lease, target execution acknowledgment or physical input release.


**QML (develop SDK)**: Add the following object within an existing window; `configPath` is the actual path supplied by your application. After configuration, set `access.enabled = true` using your application's enable action; set it to false to stop.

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
    watermarkText: "INTERNAL"
    onStateChanged: console.log("Remote state:", state)
    onConnectedClientCountChanged: console.log("Clients:", connectedClientCount)
    // New develop SDK: replace the anonymous set; resync indicates a skipped revision.
    property var anonymousCurrent: []
    onClientSessionsChanged: anonymousCurrent = clientSessionIds
    // After confirming a current ID, call access.requestDisconnectClient(selectedId).
    // true means queued; observe the membership change before displaying completion.
    onErrorChanged: console.log("Remote error code:", errorCode)
}
```

On V0.3.6.0 omit the anonymousCurrent property and onClientSessionsChanged handler. The develop QML route also retains up to 64 membership snapshots; a revision gap sets clientSessionsResync. Bind state and client count directly to application labels and use `errorString` for the error display. Do not write the full report or local file contents to public logs.

**Generic / QPA**: Set the absolute descriptor path and a separate per-instance state directory (existing writable parent) in the host process's PowerShell environment. In the commands below replace the paths and `MyApp.exe` with the actual deployed application and configuration paths:

```powershell
$env:HYREMOTE_CONFIG_FILE = 'C:\ProtectedHost\app1\security.conf'
$env:HYREMOTE_STATE_DIR = 'C:\ProtectedHost\app1\state'
.\MyApp.exe -plugin "hyremote:address=127.0.0.1;port=5921;input=false;security=authenticated;watermark=INTERNAL"
```

For QPA use the same environment and instead launch:

```powershell
.\MyApp.exe -platform "hyremote:hyremote-address=127.0.0.1:hyremote-port=5921:hyremote-input=false:hyremote-security=authenticated:hyremote-watermark=INTERNAL"
```

Prefer the environment path selector to avoid collision between a Windows drive-letter colon and QPA delimiters. Run only one route at a time to avoid port conflicts. Generic preserves the native platform; QPA requires its own deployed payload. Observe the actual host log for zero-code startup status; there is no separate management API.

### 3.1 Runnable host status learning examples (develop SDK)

The existing 01 Widgets/C++ and 04 QML learning examples use the same public Runtime status API. C++ reads the initial `status()` snapshot and retains the revocable `subscribeStatusChanged()` handle for the window's lifetime. QML binds `state`, `connectedClientCount`, `hasEffectiveEndpoint`, `effectiveListenAddress`, `effectivePort` and `errorCode` directly. Neither polls nor parses logs. The windows show the actual service state, effective bind endpoint, number of connected viewers (not identity or authorization), remote input request, and redacted error category. `0.0.0.0` is only a wildcard bind; a client connects to a real host address. With no effective endpoint the window shows Not listening. Error display does not reveal descriptor paths, secrets or sensitive local paths.

Enable examples in the installed SDK with an applicable Qt6 Kit matching the application, then run the examples from the install tree's `bin`. Use the following distinct ports with LocalHost only, view-only defaults, and no authentication or encryption (not the preceding authentication acceptance). Run the actual install from the source root, replacing the example Kit paths with your own.

**Windows PowerShell**

```powershell
$qtPrefix = 'C:/Qt/6.8.3/msvc2022_64'
& .\build.cmd install --integrations=cpp,qml --examples "--qt-prefix=$qtPrefix" --build-dir=status-sdk --no-prompt
& .\status-sdk\install\bin\hyremote-learning-01-widgets.exe --loopback --port 5921 --language en
& .\status-sdk\install\bin\hyremote-qml-basic.exe --loopback --port 5922 --language en
```

**POSIX (Linux)**

```bash
qtPrefix='/opt/Qt/6.8.3/gcc_64'
sh ./build.cmd install --integrations=cpp,qml --examples --qt-prefix="$qtPrefix" --build-dir=status-sdk --no-prompt
./status-sdk/install/bin/hyremote-learning-01-widgets --loopback --port 5921 --language en
./status-sdk/install/bin/hyremote-qml-basic --loopback --port 5922 --language en
```

Run one example at a time (close the preceding process before running the next). In a compatible local standard RFB viewer, enter the corresponding `127.0.0.1` address and port. The panel shows Running with zero viewers before connection, one during connection, and zero after disconnect. If the port is occupied, the example does not claim Running, retains a visible local error and shows Not listening. Use `--language zh-CN` for Chinese. The existing Qt5 C++ integration retains its qmake/applicable Kit contract; QML is not a Qt5 route. These are actual API learning examples, not a claim that all platform, installation and joint security qualifications have passed.

## 4. Check connection status and positive/negative authentication

1. On the host inspect `STATE=Running`, `LISTENER_EFFECTIVE`, `SECURITY_PROFILE` and `SECURITY_ENABLED`; ensure remote input is disabled. Running means a service is listening, not that a client has connected.
2. Use an independent Viewer supporting classic VNC password authentication. Enter the loopback host and port 5921 (address syntax varies by Viewer), connect with the correct password, and check the actual first frame and static watermark. Do not use the public HyRemoteTool as evidence of this authentication step.
3. Query the C++ or QML aggregate `connectedClientCount` after connection, then expect zero after disconnect. This is not user identity, client IP or an authorization record. V0.3.7.0 develop exposes anonymous current membership and a single-session disconnect request, not real client identity. For zero-code entry paths retain the actual host report and observe Viewer connection success/failure.
4. Disconnect, retry with an incorrect password, and expect rejection without a displayed picture, then connect with the correct password. Do not switch to unauthenticated mode to mask a failed authentication.

`Unavailable` means an active named interface lost its usable IPv4 address and the listener is temporarily unavailable; it may recover automatically when the interface returns. It is not `Stopped`. Stop before configuration changes. Initial start failure may return to Stopped with an error; a non-recoverable runtime failure may be Faulted and needs stop before repair.

## 5. Change the password and authorize remote input

1. The authorized operator stops the service: C++ `stop()`, QML `enabled = false` with Stopped confirmed, or normally exit the host application for Generic/QPA. Connections must be disconnected.
2. Replace `password.txt` using a protected local editor in the protected directory, preserving the format, descriptor path and access permissions.
3. Restart using the same route and verify authentication remains enabled. The old password must fail, the new password succeed, and the actual picture and state recover. A missing, invalid, unreadable file or an unsupported security profile must not open a weaker listener. Inspect the error and repair before retrying.
4. If control has been authorized, stop and enable C++ `setRemoteInputEnabled(true)`, QML `remoteInputEnabled: true`, Generic `input=true` or QPA `hyremote-input=true`, then restart and verify on a non-production application. Revoke by stopping and disabling it; confirm disconnection and view-only operation on the next connection. A client control request is not a host authorization.

## 6. Configure, disable and restore the watermark

A watermark affects only the remote picture, not the local UI. Off by default; explicit text enables it with bottom-right placement, 0.35 opacity, 16pt and white by default. See [all parameters](integrate-your-project.md). Modify `position`, `opacity`, `fontPointSize` and `colorRgb` on the C++ `mark` in section 3; use QML's `watermarkPosition`, `watermarkOpacity`, `watermarkFontPointSize` and `watermarkColor`. Set all properties while stopped. Generic/QPA use their corresponding complete launch parameters. A partial zero-code specification with only attributes and no text is unsupported.

To explicitly disable, stop and call C++ `clearWatermark()`; set QML `watermarkText = ""`; replace all watermark parameters on Generic with `watermark-state=off` or on QPA with `hyremote-watermark-state=off`. Start again to execute persistence removal and verify the remote image is unmarked.

An explicit policy is persisted at service start (not at setter invocation) to `<state directory>/watermark.policy`; a later start without an explicit choice restores it. Explicit configuration or disable takes precedence. For separate processes, select a different `HYREMOTE_STATE_DIR` for each. Legacy QML objects in the same process can continue using distinct descriptor directories to derive separate state directories (do not override those with a process-wide `HYREMOTE_STATE_DIR`); named C++ and QML instances in the develop SDK can explicitly select an independent directory with `setInstanceScope(id, stateDirectory)`. To verify restoration, remove the explicit selection on the next run, rather than overwriting it each time. A damaged file or invalid policy refuses remote output while the local application remains usable. Stop, supply a complete valid policy or explicitly disable, then restart; do not ignore the error. Images, dynamic variables and template watermarks are not implemented.

**QML named instance (develop SDK)**: prepare an existing, writable, absolute, dedicated state directory for each instance. The ID is 1–64 lower-case ASCII letters/digits, starting with a letter or digit; hyphens and underscores may follow. If a security descriptor is used, it must belong to that same directory. Do not set watermark properties during initial object construction; choose the scope first:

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
        watermarkText = "Internal material"
        return true
    }
}
```

Start only after `configureNamed` succeeds. Omit the watermark assignment when restoring a persisted policy. While stopped, selecting the same ID and path resolving to the same canonical directory is idempotent and preserves settings. Conflicting IDs/directories, different scopes and invalid paths refuse startup with no legacy fallback. Correct the issue, then select the intended scope again while stopped. If the first selection follows a start attempt or a submitted watermark, create a new object and initialize it in the correct order. Ordinary property changes and `clearError()` cannot clear scope admission errors. Rejected selection during a live run does not change that run; stop and reselect the intended scope before another start. Existing code that does not call this API behaves as before.

QML provides the read-only `resolvedWatermark` map and `resolvedWatermarkChanged` notification. The existing five writable properties describe the request; an omitted request may restore a different policy from the selected state directory. The map has `valid` and `effectiveKnown`. Only when valid are `configuredEnabled`, `text`, `position`, `opacity`, `fontPointSize` and `color` present. Only when valid and Running is `effectiveKnown` true and `effectiveEnabled` present; it means the running service installed that policy, not that every frame has been observed. `valid` describes the watermark policy only, not the remaining security configuration or listener. An invalid state is not OFF; a stopped or unavailable service is not effective. The map is for the in-process host UI and contains the watermark text, so do not include it in shared diagnostic logs. Changes are reported on the object thread at configuration and lifecycle boundaries, not by polling external files; use normal stop–configure–start and observe the remote image for delivery acceptance.

## 7. Diagnose failures and independently accept the result

Use C++ and QML `diagnosticReport()`, or obtain the startup report from the actual host log for Generic/QPA. If the plugin never loaded there will be no Runtime report. Correlate installation identity and `STATE`, `CONNECTED_CLIENTS`, listener, security, remote input and `WATERMARK_POLICY_ERROR`; follow [Troubleshooting](troubleshooting.md). The watermark diagnostic includes text length only. Before sharing reports, remove unnecessary local paths and endpoints, and never share passwords or descriptor contents.

For each actually delivered Qt/kit/route record independent user outcomes for first frame, connection success/failure, old/new password after stop–change–start, restored state, watermark set/clear/restore and refusal of a weaker listener with invalid configuration. Preserve source version, installation identity, route and real environment. These are acceptance steps, not a claim that every route has already been tested on every target.
