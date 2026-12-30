# Install, build, and integration setup

> Language / 语言: **English** | [中文](../../guide/install.md)

This guide explains how to build HyRemote, create an installed SDK, and consume HyRemote from an application project. It describes the current product shape rather than internal acceptance history.

## Use the build entry that matches your application

- Qt 5.15 LTS: existing Windows x86_64 MSVC C++/Widgets applications use qmake; see [Qt 5.15: qmake source build and application integration](#qt-515-qmake-source-build-and-application-integration). The verified reference kit is Qt 5.15.2 `msvc2019_64`, with Limited compatibility.
- Qt 6: use the application's existing kit and CMake. The remaining build, installation and four-route examples apply to this route. The reference is Qt 6.8.3; QPA requires the exact private ABI.

Do not select a different Qt/compiler kit just for HyRemote or mix binary outputs from different kits. Qt5/CMake and Qt6/qmake are not the mainstream user integration routes.

## Current product environment

The current reference environment is:

| Dimension | Current product status |
| --- | --- |
| Operating systems | Windows x86_64 is the qualified reference platform; Linux x86_64 is user-validation pending |
| Qt | Qt 6.8.3 reference |
| C++ API | peer route |
| Generic Plugin | peer route |
| QML API | peer route |
| QPA | **Limited to qualified exact Qt 6.8.3 private-ABI combinations** |
| Embedded Linux / ARM64 / EGLFS / Wayland | User-validation pending; not a qualified support claim |
| Qt 5.15 LTS | Windows x86_64 MSVC C++/Widgets: Limited, using qmake; see compatibility matrix for other routes and platforms |

See [`../../compatibility.md`](../../compatibility.md) for the exact compatibility statement.

## Prerequisites

Recommended tools:

- CMake 3.21+;
- Ninja;
- Qt 6.8.3 development kit;
- Windows: MSVC x64;
- Linux: GCC/Clang x86_64.

QPA additionally requires the Qt private Gui development target from the **same exact Qt 6.8.3 SDK**.

## Build HyRemote from source

The repository entry point for the Qt6/CMake route is `build.cmd`. It works on Windows and POSIX shells and reads project defaults from `build.yml`. `build.cmd build` configures and compiles, `build.cmd install` materializes the product/SDK tree into `build/install/`, `build.cmd test` builds and runs the tests, `build.cmd clean` removes the build tree and `build.cmd rebuild` is clean plus build. Everything under `build/` is developer intermediate output; everything under `build/install/` is what users and SDK consumers actually use.

Inspect the resolved configuration first:

```text
PowerShell:  .\build.cmd build --show-config
POSIX:       sh ./build.cmd build --show-config
```

Build the C++ and Generic integrations:

```text
PowerShell:  .\build.cmd build --integrations=cpp,generic --qt-prefix=<path>/Qt/6.8.3/<kit>
POSIX:       sh ./build.cmd build --integrations=cpp,generic --qt-prefix=<path>/Qt/6.8.3/<kit>
```

Build all four frontends for development:

```text
PowerShell:  .\build.cmd install --integrations=cpp,qml,generic,qpa --qt-prefix=<path>/Qt/6.8.3/<kit>
POSIX:       sh ./build.cmd install --integrations=cpp,qml,generic,qpa --qt-prefix=<path>/Qt/6.8.3/<kit>
```

Enable examples/tests explicitly when needed:

```text
PowerShell:  .\build.cmd test --integrations=cpp,generic --examples
POSIX:       sh ./build.cmd test --integrations=cpp,generic --examples
```

Command-line options override the corresponding `build.yml` fields. The four integrations are independent selections; enabling Generic, QML, or QPA does not make the C++ frontend their implementation parent.

### Safe reinstall, failure recovery and removal (develop SDK)

`build.cmd install` first installs into a fresh staging tree on the same volume inside the dedicated build directory. It checks the generated manifest, installed files and selected routes before replacing `<build-dir>/install`. Reinstalling with the same build identity requires an SDK created by this entry point and not subsequently modified. Older prefixes without an ownership record, installations containing additional user files, different identities and unsafe links are not replaced: keep them and use another dedicated `--build-dir`. For example, use the application's own Kit from the new source checkout (replace the example variable value with the actual local Qt Kit path):

**Windows PowerShell**

```powershell
$qtPrefix = 'C:/Qt/6.8.3/msvc2022_64'
& .\build.cmd install --integrations=cpp,qml,generic "--qt-prefix=$qtPrefix" --build-dir=sdk-new --no-prompt
```

**POSIX (Linux)**

```bash
qtPrefix='/opt/Qt/6.8.3/gcc_64'
sh ./build.cmd install --integrations=cpp,qml,generic --qt-prefix="$qtPrefix" --build-dir=sdk-new --no-prompt
```

Stop processes using the SDK before upgrading, and do not run concurrent build, clean or external writer processes. Point the application to the new `sdk-new/install`, reconfigure its separate build directory, and verify actual connection. Keep the previous independent prefix so rollback can select it and rebuild/redeploy the application without mixing libraries. Use separate directories for different Kits or build identities. Rollback depends on preserving the previous independent prefix in advance; it is not an automatic version rollback after a successful reinstall.

An installation or validation failure does not delete the old installation. If `INSTALL_RECOVERY_REQUIRED` appears or a `.hyremote-install-transaction-*` directory remains, stop all writers and inspect the reported `install` and transaction `old` and `new` paths, including their manifests. Do not clean or rerun install yet. If `install` is absent and `old` is confirmed to be the complete previous SDK, restore its name on the same volume. If uncertain, preserve every tree and seek maintenance assistance; use a separate new directory if needed. Dispose of retained transaction files only once the valid installation and contents are confirmed. This mechanism covers ordinary install failure in a dedicated, cooperatively exclusive build directory, not power-loss durability or writers ignoring its lock. Build, install, test and clean share the same stable sibling lock file; it remains after the command exits. Never manually remove an active lock.

Removal is an explicit user choice. Remove or change the application reference and stop related processes. Only after confirming that the dedicated build tree is no longer needed and no recovery transaction remains, explicitly run `.\build.cmd clean --build-dir=sdk-new` in PowerShell or `sh ./build.cmd clean --build-dir=sdk-new` on POSIX to remove that tree and its install payload. Keep host configuration, credentials and state separately backed up outside disposable build trees. This does not uninstall independently deployed applications or system Qt.

### Qt Kit selection (Windows and command-line builds)

An explicit `qt.prefix` in `build.yml` is a full Qt **version + compiler/architecture Kit** selection, not a hint:

```yaml
qt:
  prefix: "C:/Qt/6.8.3/msvc2022_64"
```

`--qt-prefix=C:/Qt/6.8.3/msvc2022_64` overrides this field and never asks twice. Version `6.8.3` alone is ambiguous if MSVC and MinGW Kits both exist.

With no configured prefix, the build first respects `QTDIR/CMAKE_PREFIX_PATH`, then finds Qt installations. A unique usable Kit can be reported and used; **multiple usable Kits require a numbered choice at an interactive console**. There is no latest/first default and no automatic modification of the tracked profile. `--show-config` reports without asking. CI, redirected/headless or `--no-prompt` runs fail early on ambiguity and should supply the full prefix.

Qt 5.15 users follow the qmake entry below rather than this Qt6/CMake configuration; Normal QPA remains limited to the **exact Qt 6.8.3 private ABI**. Qt 6.12.1 A0/A1 are limited development qualification only, requiring the corresponding installed qualification SDK and actual same-Kit fingerprint, not release support; see [the qualification-only QPA path](../getting-started/qpa-proxy.md#qt-6121-qualification-only-sdk-not-release-support). Finding a Kit is not an official compatibility claim.

## Qt 5.15: qmake source build and application integration

This route is limited to Windows x64 MSVC C++/Widgets applications. Build HyRemote with the application's existing kit. Building the Runtime requires that kit's Qt Gui private development headers; consuming applications do not need private headers.

1. Open the repository-root `hyremote.pro` in Qt Creator using the application's existing Qt 5.15 MSVC kit, a separate build directory and Release configuration. Alternatively, use an x64 MSVC command prompt configured for that kit (substitute actual paths; create the build directory first):

   ```bat
   set "HYREMOTE_PREFIX=C:\sdk\HyRemote-qt5"
   cd /d "<HYREMOTE_QMAKE_BUILD>"
   qmake "<HYREMOTE_REPO>\hyremote.pro" CONFIG+=release CONFIG-=debug
   nmake
   nmake install
   ```

   In Qt Creator, set the same `HYREMOTE_PREFIX` build environment variable, build and run the install target. Use qmake and nmake from the configured kit; do not pick tools from another Qt installation.

2. Confirm the installed files exist:

   - `%HYREMOTE_PREFIX%\include\HyRemote\RemoteAccess.h`
   - `%HYREMOTE_PREFIX%\include\HyRemote\RemoteAccessExport.h`
   - `%HYREMOTE_PREFIX%\lib\HyRemoteRemoteAccess.lib` and `HyRemoteRemoteAccess.dll` in the same directory
   - `%HYREMOTE_PREFIX%\lib\cmake\HyRemote\hyremote.pri`

   This qmake prefix does not contain a CMake package or `HYREMOTE-MANIFEST.txt`. The Qt6/CMake static installation checks cannot qualify this route.

3. Add the following to your existing application's `.pro`:

   ```qmake
   QT += widgets
   HYREMOTE_PREFIX = $$(HYREMOTE_PREFIX)
   isEmpty(HYREMOTE_PREFIX): error("HYREMOTE_PREFIX must point at the installed HyRemote prefix")
   include($$HYREMOTE_PREFIX/lib/cmake/HyRemote/hyremote.pri)
   ```

   Configure and build with the same kit. C++ still uses `#include <HyRemote/RemoteAccess.h>` and `HyRemote::RemoteAccess`, as in the [C++ integration example](integrate-your-project.md#step-4---one-complete-copy-pasteable-c-project).

4. Deploy `HyRemoteRemoteAccess.dll` beside the application executable, and deploy the matching kit's Qt runtime and platform plugins using the application's existing Qt Widgets deployment process. The deployed application should run without developer SDK search paths. Start the application, confirm RemoteAccess starts successfully and connect a compatible viewer. Compilation or finding the DLL alone does not prove a working connection.

Qt5 Quick/QML/Generic/QPA are outside this user integration route; see [compatibility](../../compatibility.md) for the precise limits.

## Direct CMake build

HyRemote can also be configured as a normal CMake project:

```bash
cmake -S . -B build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.3/<kit> \
  -DHYREMOTE_BUILD_CPP_API=ON \
  -DHYREMOTE_WITH_GENERIC_PLUGIN=ON
cmake --build build --parallel
```

Optional frontends:

```text
-DHYREMOTE_BUILD_QML_API=ON
-DHYREMOTE_WITH_GENERIC_PLUGIN=ON
-DHYREMOTE_WITH_QPA_PROXY=ON
```

QPA requires Qt 6.8.3 exact + `Qt6::GuiPrivate`.

## Create an installed SDK

Choose an install prefix and run the standard CMake install step:

```bash
cmake -S . -B build-sdk -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.3/<kit> \
  -DCMAKE_INSTALL_PREFIX=/path/to/hyremote-sdk \
  -DHYREMOTE_BUILD_CPP_API=ON \
  -DHYREMOTE_WITH_GENERIC_PLUGIN=ON

cmake --build build-sdk --parallel
cmake --install build-sdk
```

Enable QML/QPA while creating the SDK only when those payloads are required.

Applications consume the installed product through:

```cmake
find_package(HyRemote CONFIG REQUIRED)
```

They do not need to know HyRemote's internal source layout.

## Installed SDK: C++ API

Qt Widgets:

```cmake
find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets)
find_package(HyRemote CONFIG REQUIRED)

target_link_libraries(MyApp PRIVATE
    Qt6::Widgets
    HyRemote::RemoteAccess
)
```

Qt Quick:

```cmake
find_package(Qt6 6.8 REQUIRED COMPONENTS Quick)
find_package(HyRemote CONFIG REQUIRED)

target_link_libraries(MyApp PRIVATE
    Qt6::Quick
    HyRemote::RemoteAccess
)
```

Widgets and Quick use the same `HyRemote::RemoteAccess` target.

See [`../getting-started/cpp.md`](../getting-started/cpp.md).

## Installed SDK: Generic Plugin

A Generic application remains Qt-only and links no HyRemote target:

```cmake
find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets)
find_package(HyRemote CONFIG REQUIRED)

target_link_libraries(MyExistingApp PRIVATE Qt6::Widgets)

install(TARGETS MyExistingApp RUNTIME DESTINATION bin)
hyremote_deploy(TARGET MyExistingApp GENERIC)
```

Activate it with Qt's generic-plugin mechanism:

```text
MyExistingApp -plugin hyremote
```

See [`../getting-started/generic.md`](../getting-started/generic.md).

## Installed SDK: QML API 

```cmake
find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Qml Quick)
find_package(HyRemote CONFIG REQUIRED)
```

```qml
import HyRemote

RemoteAccess {
    target: mainWindow
    enabled: true
}
```

Deployment:

```cmake
hyremote_deploy(TARGET MyQmlApp QML)
```

See [QML API integration](../getting-started/qml.md) for the complete integration example and deployment requirements.

## Installed SDK: QPA 

The application remains Qt-only:

```cmake
find_package(Qt6 6.8.3 EXACT REQUIRED COMPONENTS Widgets)
find_package(HyRemote CONFIG REQUIRED)

target_link_libraries(MyExistingApp PRIVATE Qt6::Widgets)

install(TARGETS MyExistingApp RUNTIME DESTINATION bin)
hyremote_deploy(TARGET MyExistingApp QPA)
```

Run with:

```text
MyExistingApp -platform hyremote
```

QPA support applies only to explicitly declared exact Qt/private-ABI combinations. The current reference is Qt 6.8.3.

## Source consumption

HyRemote can also be included as a source subproject:

```cmake
find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets)

set(HYREMOTE_BUILD_CPP_API ON CACHE BOOL "" FORCE)
set(HYREMOTE_WITH_GENERIC_PLUGIN ON CACHE BOOL "" FORCE)
add_subdirectory(third_party/HyRemote EXCLUDE_FROM_ALL)

add_executable(MyApp main.cpp)
target_link_libraries(MyApp PRIVATE Qt6::Widgets HyRemote::RemoteAccess)
```

Source consumption and installed-SDK consumption use the same product API and deployment model.

Do not mix these acquisition methods in one CMake configure:

```text
find_package(HyRemote)
+
add_subdirectory(HyRemote)
```

Choose one HyRemote acquisition source.

## Deployment

The single product deployment entry point is:

```cmake
hyremote_deploy(TARGET MyCppApp)
hyremote_deploy(TARGET MyQmlApp QML)
hyremote_deploy(TARGET ExistingQtApp GENERIC)
hyremote_deploy(TARGET ExistingQtApp QPA)
```

A normal deployment should run from the application's own deployed tree without pointing `QT_PLUGIN_PATH`, `LD_LIBRARY_PATH`, or similar variables back to the HyRemote/Qt SDK or build tree.

See [`deployment.md`](deployment.md).

## Security defaults

Current product defaults:

- `0.0.0.0:5921` (reachable on the host's IPv4 interfaces);
- remote input disabled;
- `Insecure` is unauthenticated and unencrypted: the listener is for a **trusted LAN only** and is **not Internet-safe**;
- `Authenticated` is available only when HyRemote was built with the transport-security capability and a valid security descriptor is configured; it currently provides VNC authentication without stream encryption;
- the default build/profile does not imply authenticated transport is compiled in;
- `AuthenticatedEncrypted` is not implemented and always fails closed before listener creation, without falling back to a weaker profile.

Do not expose the current product directly to the public Internet. See [`../security.md`](../security.md).

## Next steps

- C++ API: [`../getting-started/cpp.md`](../getting-started/cpp.md)
- Generic Plugin: [`../getting-started/generic.md`](../getting-started/generic.md)
- QML API: [`../getting-started/qml.md`](../getting-started/qml.md)
- QPA: [`../getting-started/qpa-proxy.md`](../getting-started/qpa-proxy.md)
- deployment: [`deployment.md`](deployment.md)
- compatibility: [`../../compatibility.md`](../../compatibility.md)
- known limitations: [`../../known-limitations.md`](../../known-limitations.md)