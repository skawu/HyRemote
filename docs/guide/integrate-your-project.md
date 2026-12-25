# 将 HyRemote 集成到你的 Qt 项目

这是 HyRemote 的默认用户接入指南。沿用应用现有 Qt Kit，先确定构建路线，再完成接入与连接。

- **Qt 5.15 / qmake**：Windows x64 MSVC C++/Widgets 应用直接按 [qmake 源码构建与应用接入](install.md#qt-515qmake-源码构建与应用接入) 执行；使用同一个 Kit，不需要 CMake package、manifest 或 `hyremote_deploy()`。C++ API 示例仍适用，但不要照搬本文 Qt6 的构建及部署命令。
- **Qt 6 / CMake**：继续阅读本文。下文保留早期 Qt 6.8.3 MinGW 安装树的命令和文件名示例，实际构建应使用应用已有 Kit 的真实路径与产物；它们不构成当前版本 MinGW 或其他平台的资格声明。当前兼容边界见 [兼容性](../compatibility.md)。

---

## 本文使用的名称（全文只使用这五个）

| 名称 | 含义 |
| --- | --- |
| `<HYREMOTE_REPO>` | HyRemote **源码仓库**根目录（只在你从源码构建时存在） |
| `<HYREMOTE_SDK_ROOT>` | **已安装 SDK / runtime tree**。你唯一消费的东西 |
| `<MY_APP_SOURCE>` | 你自己项目的源码目录 |
| `<MY_APP_BUILD>` | 你自己项目的构建目录 |
| `<MY_APP_DEPLOY>` | 你自己项目的部署目录（可运行的树） |

**源码安装时恒等式（本文始终成立）**：

```text
<HYREMOTE_SDK_ROOT> == <HYREMOTE_REPO>/build/install
```

后文不会把它换成别的路径。要放到别处，就把 `<HYREMOTE_SDK_ROOT>` 重新定义一次，命令继续用这个名字。例如 Windows 上想放 `D:\sdk\HyRemote`：

```powershell
$env:HYREMOTE_SDK_ROOT = "D:\sdk\HyRemote"
```

同理，`HyRemote_DIR` 永远写作 `<HYREMOTE_SDK_ROOT>/lib/cmake/HyRemote`，可运行程序永远是 `<MY_APP_DEPLOY>/bin/MyApp.exe`。

---

## 0. 你需要准备什么

| 项目 | 要求 |
| --- | --- |
| Qt | **6.8.3**（参考版本；HyRemote 与你的应用必须使用同一个 Qt kit） |
| CMake | 3.21 或更高 |
| C++ | C++17 |
| 平台 | Windows x86_64、Linux x86_64 |
| 网络 | HyRemote 默认是**未认证、未加密**的，只适用于**可信局域网**，不适合暴露到 Internet |

---

## STEP 1 — 获得 HyRemote

你只需要一样东西：一个**已安装的 SDK 目录** `<HYREMOTE_SDK_ROOT>`。

### 方案 A：下载官方 Release 制品——先认清哪个资产才是 SDK

Release 页面上的资产**不是等价的**，必须选对：

| 资产 | 是什么 | 能作为 `<HYREMOTE_SDK_ROOT>` 吗 |
| --- | --- | --- |
| `*-source.tar.gz` / `*-source.zip` | **源码**归档（`git archive` 的 tag 快照） | **不能**。它没有构建产物，没有 CMake package，没有运行库 |
| `*-trial-windows-x86_64-<sha>.zip` 等 **binary / runtime / SDK 归档** | **真实 install tree**（`include/`、`lib/`、`bin/`、`plugins/`、`qml/`） | **能**，解压后就是 `<HYREMOTE_SDK_ROOT>` |
| `SHA256SUMS` | 上面各资产的校验和清单 | 不是制品 |

这套判断依据是 **binary SDK/runtime artifact contract**：**只有包含真实 install tree 的二进制资产**才能直接定义为 `<HYREMOTE_SDK_ROOT>`。资产将来改名不影响这条判断——看内容，不看名字。

下载 binary SDK 归档并解压后，先确认你拿到的是 install tree：

```powershell
# Windows PowerShell（<extracted> 是你解压出来的目录）
Get-ChildItem <extracted>
```

应该看到这些顶层条目（真实安装树）：

```text
bin/  include/  lib/  plugins/  qml/  share/  translations/  HYREMOTE-MANIFEST.txt
```

**立刻验证它真的是 SDK**（这一步不通过就不要往下走）：

```powershell
Test-Path <extracted>/lib/cmake/HyRemote/HyRemoteConfig.cmake
```

```sh
# POSIX
test -f <extracted>/lib/cmake/HyRemote/HyRemoteConfig.cmake && echo "SDK ok"
```

然后定义：

```powershell
$env:HYREMOTE_SDK_ROOT = "<extracted>"
```

### 方案 B：从源码构建

```powershell
# Windows PowerShell
git clone https://github.com/skawu/HyRemote.git <HYREMOTE_REPO>
cd <HYREMOTE_REPO>
.\build.cmd install
```

```sh
# POSIX shell
git clone https://github.com/skawu/HyRemote.git <HYREMOTE_REPO>
cd <HYREMOTE_REPO>
sh ./build.cmd install
```

完成后，按本文开头的恒等式：

| 目录 | 含义 |
| --- | --- |
| `<HYREMOTE_REPO>/build/` | **构建中间目录**。CMake 的工作区，不是给应用消费的 |
| `<HYREMOTE_SDK_ROOT>` = `<HYREMOTE_REPO>/build/install/` | **真正的 SDK / runtime tree**。你的应用只消费这个 |

**不要消费**：`src/` 源码树、`build/` 里的内部 target、`examples/` 的构建树。它们都不是稳定契约。你的应用只应该依赖 `<HYREMOTE_SDK_ROOT>`。

> 想把它装到别处，就在 `install` 时传 install prefix，然后把这个新目录定义为 `<HYREMOTE_SDK_ROOT>`。参数细节见 `docs/guide/install.md`。

**两种方案到这里合流**：之后所有步骤只用 `<HYREMOTE_SDK_ROOT>`，不再区分来源。

---

## STEP 2 — 库到底在哪里

先看真实目录。**不要背文档，随时可以自己列**：

```powershell
# Windows PowerShell
Get-ChildItem -Recurse -Depth 2 <HYREMOTE_SDK_ROOT> | Select-Object FullName
```

```sh
# POSIX
find <HYREMOTE_SDK_ROOT> -maxdepth 3 | sort
```

真实的安装树长这样（Windows 实测）：

```text
<HYREMOTE_SDK_ROOT>/
  HYREMOTE-MANIFEST.txt          # 这份 SDK 的身份与配置事实
  include/
    HyRemote/
      RemoteAccess.h             # 唯一的公开头文件
      RemoteAccessExport.h
  lib/
    libHyRemoteRemoteAccess.dll.a             # 链接用的 import library
    cmake/HyRemote/
      HyRemoteConfig.cmake                    # find_package 的入口
      HyRemoteConfigVersion.cmake
      HyRemoteTargets.cmake
      HyRemoteTargets-release.cmake
      HyRemoteDeploy.cmake                    # hyremote_deploy() 的实现
    HyRemote/plugins/generic/libqhyremote.dll
    HyRemote/plugins/platforms/libqhyremote.dll
    HyRemote/qml/HyRemote/hyremote-qmlplugin.dll
  bin/
    libHyRemoteRemoteAccess.dll               # 运行时共享库
    ...Qt 运行库与 qt.conf...
  plugins/
    generic/libqhyremote.dll                  # Generic 插件
    platforms/libqhyremote.dll                # QPA 插件
    platforms/qwindows.dll                    # 原生平台插件
  qml/HyRemote/qmldir                         # QML 模块定义
  share/  translations/
```

### 六个最常见的问题，直接回答

| 问题 | 答案（Windows 实测） | POSIX 对应 |
| --- | --- | --- |
| HyRemote 的头文件在哪里？ | `<HYREMOTE_SDK_ROOT>/include/HyRemote/RemoteAccess.h` | 同名 |
| CMake package 在哪里？ | `<HYREMOTE_SDK_ROOT>/lib/cmake/HyRemote/HyRemoteConfig.cmake` | 同名 |
| DLL / .so 在哪里？ | 运行时 `<HYREMOTE_SDK_ROOT>/bin/libHyRemoteRemoteAccess.dll`；链接用 `<HYREMOTE_SDK_ROOT>/lib/libHyRemoteRemoteAccess.dll.a` | `<HYREMOTE_SDK_ROOT>/lib/libHyRemoteRemoteAccess.so`（同目录即是链接与运行时库） |
| Generic plugin 在哪里？ | `<HYREMOTE_SDK_ROOT>/plugins/generic/libqhyremote.dll` | `<HYREMOTE_SDK_ROOT>/plugins/generic/libqhyremote.so` |
| QPA plugin 在哪里？ | `<HYREMOTE_SDK_ROOT>/plugins/platforms/libqhyremote.dll` | `<HYREMOTE_SDK_ROOT>/plugins/platforms/libqhyremote.so` |
| QML module 在哪里？ | `<HYREMOTE_SDK_ROOT>/qml/HyRemote/`（`qmldir` + `hyremote-qmlplugin.dll`） | `<HYREMOTE_SDK_ROOT>/qml/HyRemote/` |

> POSIX 侧沿用同一命名契约（`lib` + 名字 + 平台后缀）。**任何平台上唯一权威的说法是你自己列出来的那棵树**——用上面两条命令即可。

---

## STEP 3 — 让你的 CMake 找到 HyRemote

HyRemote 是一个标准 CMake package：一个 `HyRemoteConfig.cmake`，导出目标 `HyRemote::RemoteAccess`。有两种合法方法，任选其一。

### 方法 1：给 SDK 根（推荐，最省事）

```powershell
# Windows PowerShell
cmake -S <MY_APP_SOURCE> -B <MY_APP_BUILD> -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_INSTALL_PREFIX="<MY_APP_DEPLOY>" `
  -DCMAKE_PREFIX_PATH="C:/Qt/6.8.3/mingw_64;$env:HYREMOTE_SDK_ROOT"
```

```sh
# POSIX
cmake -S <MY_APP_SOURCE> -B <MY_APP_BUILD> -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="<MY_APP_DEPLOY>" \
  -DCMAKE_PREFIX_PATH="/opt/Qt/6.8.3/gcc_64:$HYREMOTE_SDK_ROOT"
```

`CMAKE_PREFIX_PATH` 是**一串目录**：Qt 的 kit 目录 + `<HYREMOTE_SDK_ROOT>`。分号分隔（Windows PowerShell 里用引号包住整串）。CMake 会在每个目录下按标准布局（`lib/cmake/<name>/`）找到 package。

### 方法 2：直接指定 package 目录

```powershell
cmake -S <MY_APP_SOURCE> -B <MY_APP_BUILD> -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_INSTALL_PREFIX="<MY_APP_DEPLOY>" `
  -DCMAKE_PREFIX_PATH="C:/Qt/6.8.3/mingw_64" `
  -DHyRemote_DIR="$env:HYREMOTE_SDK_ROOT/lib/cmake/HyRemote"
```

```sh
# POSIX
cmake -S <MY_APP_SOURCE> -B <MY_APP_BUILD> -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="<MY_APP_DEPLOY>" \
  -DCMAKE_PREFIX_PATH="/opt/Qt/6.8.3/gcc_64" \
  -DHyRemote_DIR="$HYREMOTE_SDK_ROOT/lib/cmake/HyRemote"
```

### 两者的区别（不要猜）

| 变量 | 指向 |
| --- | --- |
| `CMAKE_PREFIX_PATH` | **`<HYREMOTE_SDK_ROOT>`**。CMake 自己在里面找 `lib/cmake/HyRemote/HyRemoteConfig.cmake` |
| `HyRemote_DIR` | **`<HYREMOTE_SDK_ROOT>/lib/cmake/HyRemote`**，即 `HyRemoteConfig.cmake` 所在的那个目录本身 |

### 立刻验证它成功

在你的 `CMakeLists.txt` 里：

```cmake
find_package(HyRemote CONFIG REQUIRED)
message(STATUS "HyRemote found: ${HyRemote_DIR}")
message(STATUS "HyRemote version: ${HyRemote_VERSION}")
```

配置阶段应当打印出真实路径与版本（实测输出：`HyRemote found: <HYREMOTE_SDK_ROOT>/lib/cmake/HyRemote`，`HyRemote version: 0.2.0.0`）。若失败，见 STEP 8 第一条。

---

## STEP 4 — 一个完整可复制的 C++ 项目

不要用片段。下面这个项目可以直接整个复制走。

```text
<MY_APP_SOURCE>/
  CMakeLists.txt
  main.cpp
```

`CMakeLists.txt`：

```cmake
cmake_minimum_required(VERSION 3.21)
project(MyApp LANGUAGES CXX)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Widgets)
find_package(HyRemote CONFIG REQUIRED)

add_executable(MyApp main.cpp)
target_compile_features(MyApp PRIVATE cxx_std_17)
target_link_libraries(MyApp PRIVATE
    Qt6::Widgets
    HyRemote::RemoteAccess
)

install(TARGETS MyApp RUNTIME DESTINATION bin)

# 把共享运行库、Qt 运行时闭包和 HyRemote 插件载荷一起部署到可运行目录。
hyremote_deploy(TARGET MyApp)
```

`main.cpp`：

```cpp
#include <QApplication>
#include <QMainWindow>

#include <HyRemote/RemoteAccess.h>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);

    QMainWindow window;
    window.setWindowTitle(QStringLiteral("MyApp"));
    window.resize(900, 600);
    window.show();

    // 绑定到顶层窗口。构造是惰性的：此时不会打开任何监听。
    HyRemote::RemoteAccess remote(&window);

    // 需要远程控制时才打开（默认是关闭的）。
    remote.setRemoteInputEnabled(true);

    if (!remote.start()) {
        // 启动失败是产品级诊断，不会静默降级。
        qWarning("HyRemote failed to start");
    }

    const int code = app.exec();
    remote.stop();   // 运行期结束再停
    return code;
}
```

必须理解的四点：

1. `HyRemote::RemoteAccess` 是你要链接的 **CMake target**，名字就是 `HyRemote::RemoteAccess`。
2. **不要链接 Core**。Core/Session/Transport 都是私有实现，不构成公开契约。
3. **不要手动指定 `.lib` / `.dll` / `.so`，也不要复制任何内部库**。链接靠上面的 target，部署靠 `hyremote_deploy()`。
4. `remote` 对象的生命周期必须**覆盖整个运行期**（它是窗口的远程访问宿主）；把它建在 `main` 的栈上、在 `app.exec()` 之后才析构，是最简单正确的写法。

---

## STEP 5 — 构建你自己的项目

### Windows PowerShell

```powershell
cmake -S <MY_APP_SOURCE> -B <MY_APP_BUILD> -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_INSTALL_PREFIX="<MY_APP_DEPLOY>" `
  -DCMAKE_PREFIX_PATH="C:/Qt/6.8.3/mingw_64;$env:HYREMOTE_SDK_ROOT"
cmake --build <MY_APP_BUILD>
cmake --install <MY_APP_BUILD>
```

### POSIX

```sh
cmake -S <MY_APP_SOURCE> -B <MY_APP_BUILD> -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="<MY_APP_DEPLOY>" \
  -DCMAKE_PREFIX_PATH="/opt/Qt/6.8.3/gcc_64:$HYREMOTE_SDK_ROOT"
cmake --build <MY_APP_BUILD>
cmake --install <MY_APP_BUILD>
```

> **`<MY_APP_DEPLOY>` 必须是绝对路径。** `cmake --install <MY_APP_BUILD> --prefix deploy`（相对路径）在 Qt 6.8 上会失败：
> `CMake Error at .../Qt6CoreDeploySupport.cmake:38 (message): Given qt.conf path is not an absolute path`。
> 把前缀放在 **configure 阶段**用 `-DCMAKE_INSTALL_PREFIX=<绝对路径>` 给出，然后直接 `cmake --install <MY_APP_BUILD>`。
> 这一步在我们的 clean consumer 上实测通过（exit 0）；相对前缀稳定失败。

### 现在到底该运行哪个 exe

`hyremote_deploy()` 把可运行的东西放到 `<MY_APP_DEPLOY>`，不是构建目录里：

```text
<MY_APP_DEPLOY>/
  bin/MyApp.exe                     <-- 这就是你要运行的那个
  bin/libHyRemoteRemoteAccess.dll   <-- 以及共享运行库
  bin/Qt6*.dll  plugins/  qml/ ...  <-- Qt 运行时闭包与 HyRemote 载荷
```

```powershell
<MY_APP_DEPLOY>\bin\MyApp.exe
```

```sh
<MY_APP_DEPLOY>/bin/MyApp
```

`<MY_APP_BUILD>` 里也有一个 exe，但那个**依赖 SDK 在搜索路径上**才能启动。要给真人、给另一台机器用，就运行 `<MY_APP_DEPLOY>/bin/...` 里的那个——它是自洽的。

---

## STEP 6 — 运行与连接

### 默认实际事实（V0.2+，如实写在这里）

| 事实 | 默认值 |
| --- | --- |
| 监听 | `0.0.0.0:5921`（本机所有 IPv4 接口，**不只是 loopback**） |
| 认证 | **关闭**（`none`） |
| 传输加密 | **关闭**（`none`） |
| 远程输入 | **默认关闭**（需要时用 `setRemoteInputEnabled(true)` 打开） |
| 适用范围 | **仅可信局域网**，**不适合暴露到 Internet** |

### 一步一步连上去

1. **找到 Host 的局域网 IPv4**

   ```powershell
   # Windows PowerShell：列出 IPv4 及接口状态
   Get-NetIPAddress -AddressFamily IPv4 |
     Where-Object { $_.IPAddress -notlike "127.*" -and $_.IPAddress -notlike "169.254.*" } |
     Format-Table InterfaceAlias, IPAddress, PrefixLength
   ```

   ```sh
   # POSIX
   ip -4 addr show scope global
   ```

   排除 `127.*`（loopback）与 `169.254.*`（APIPA）。虚拟机网卡只有在确实用它时才选。

2. **确认端口在监听**（在 Host 上）

   ```powershell
   Get-NetTCPConnection -LocalPort 5921 -State Listen
   ```

   ```sh
   ss -ltnp | grep 5921
   ```

   看不到监听就是应用没起来或启动失败——见 STEP 8。

3. **在另一台同一局域网的机器上打开一个仍在维护的 VNC viewer**
   （TigerVNC、RealVNC VNC Viewer 等任意标准 RFB viewer 均可。）

4. **连接**

   ```text
   <HOST_LAN_IP>:5921
   ```

5. 应当看到 Host 上应用的窗口画面。
6. 若启用了远程输入：鼠标移动/按键、滚轮、键盘输入与文本都应生效。
7. 断开 viewer。
8. 重新连接——应用仍在运行，应当能再次连上。
9. 停止远程访问：`remote.stop()`（或直接退出应用）；确认 `:5921` 不再监听。

> HyRemote 不提供自己的 viewer。任何标准 RFB viewer 都可以；实际用哪个由你决定，本文不假定某一家。

---

## STEP 7 — 四条 integration route（四条对等路线）

四条路线**没有主次**，都走同一套流程：**获得 `<HYREMOTE_SDK_ROOT>` → CMake 找 SDK → 构建 → 部署到 `<MY_APP_DEPLOY>` → 运行 → viewer 连接**。区别只在于"应用需要改多少"。

| 路线 | 应用要改什么 | 部署 | 运行 |
| --- | --- | --- | --- |
| **C++ API** | 链接 `HyRemote::RemoteAccess`，调用 API | `hyremote_deploy(TARGET MyApp)` | 正常启动 |
| **QML API** | `import HyRemote` | `hyremote_deploy(TARGET MyApp QML)` | 正常启动 |
| **Generic Plugin** | **零代码**（应用不链接 HyRemote） | `hyremote_deploy(TARGET MyApp GENERIC)`，或用 SDK payload 直接部署（见下） | `MyApp -plugin hyremote` |
| **QPA（Transparent）** | **零代码**（应用只链 Qt） | `hyremote_deploy(TARGET MyApp QPA)` | `MyApp -platform hyremote` |

### C++ API

STEP 4 就是它：`find_package(HyRemote CONFIG REQUIRED)` → 链接 `HyRemote::RemoteAccess` → `remote.start()` / `remote.stop()`。

### QML API

```cmake
find_package(HyRemote CONFIG REQUIRED)
target_link_libraries(MyApp PRIVATE Qt6::Quick HyRemote::RemoteAccess)
hyremote_deploy(TARGET MyApp QML)
```

```qml
import QtQuick
import HyRemote

Item {
    RemoteAccess {
        target: window
        enabled: true          // 显式启动；仅构造不会打开监听
        remoteInputEnabled: true
    }
}
```

### Generic Plugin（零代码）

应用**完全不链接 HyRemote**、不包含 HyRemote 头文件、不调用任何 HyRemote API。

**你自己的项目**用部署语句：

```cmake
find_package(HyRemote CONFIG REQUIRED)   # 只为拿到 hyremote_deploy()
hyremote_deploy(TARGET MyApp GENERIC)
```

**无法修改的第三方应用**用 SDK payload 直接部署，不改上游一个字节：

```powershell
# Windows PowerShell：把 Generic 载荷指向 SDK，运行上游自己的可执行文件
$env:QT_PLUGIN_PATH = "$env:HYREMOTE_SDK_ROOT/plugins"      # generic/libqhyremote.dll 在这里
$env:PATH           = "$env:HYREMOTE_SDK_ROOT/bin;$env:PATH" # libHyRemoteRemoteAccess.dll 在这里
<UpstreamApp>.exe -plugin hyremote
```

```sh
# POSIX
export QT_PLUGIN_PATH="$HYREMOTE_SDK_ROOT/plugins"
export LD_LIBRARY_PATH="$HYREMOTE_SDK_ROOT/bin:$LD_LIBRARY_PATH"
<UpstreamApp> -plugin hyremote
```

实测（pristine Qt 6.8.3 应用，零 HyRemote 代码）：进程正常存活并监听 `0.0.0.0:5921`。应用会输出与其他路线相同的 Shared Runtime 有界诊断报告。健康的 Generic 运行请看稳定字段：`INTEGRATION_ROUTE=generic`、`STATE=Running`、`LISTENER_EFFECTIVE=0.0.0.0:5921`；失败时看 `LAST_ERROR_CODE` / `LAST_ERROR_MESSAGE`，不要再匹配某一句启动文案。不传 `-plugin hyremote` 时，同一个二进制就是普通应用（原生平台仍是 `windows`/`xcb`）。

Qt 6.8.3 Quick 应用使用 OpenGL RHI 时，可通过合格构建的显式选项 `HYREMOTE_EXPERIMENTAL_QUICK_GL_PBO=ON` 选择原生 PBO/Fence 产品路径；Windows 上 Qt 6.8.3 Direct3D11 RHI 可通过 `HYREMOTE_EXPERIMENTAL_QUICK_D3D11_STAGING=ON` 选择 D3D11 staging 产品路径。两者都不是默认：未显式启用、能力准入不通过或不匹配的 RHI 时均使用公共 `grabToImage` 回退。运行时 `HYREMOTE_QUICK_CAPTURE_BACKEND=public` 或 `HYREMOTE_QUICK_DISABLE_NATIVE_CAPTURE=1` 关闭全部原生路径；`HYREMOTE_QUICK_DISABLE_GL_PBO=1` 只关闭 GL PBO，`HYREMOTE_QUICK_DISABLE_D3D11=1` 只关闭 D3D11，二者互不影响。宿主日志 `HYREMOTE_QUICK_CAPTURE=GL_PBO` / `=D3D11_STAGING` / `=PUBLIC_QT` 在采集源实际启动后输出有效 route，不做芯片组绑定，不扩大 Qt 支持范围，不改变像素质量契约。

### QPA（Transparent QPA Proxy，零代码）

这是**额外路线**，只有在 Qt 与 Qualifying 参考**精确一致**时才用：

```cmake
hyremote_deploy(TARGET MyApp QPA)
```

```powershell
<MY_APP_DEPLOY>\bin\MyApp.exe -platform hyremote
```

**QPA 的硬约束**：它与 **Qt 的私有 ABI 精确绑定**。部署时用的 Qt 必须与你的应用**完全同一个版本与同一个 kit**（本参考为 Qt 6.8.3 MinGW/x86_64）。版本或 kit 不一致就是不可用，不存在"差不多能用"。

---

## 可选：显式选择宿主路径（#591）

安全描述文件、可写状态目录和秘密引用由 Shared Runtime 的**同一套路径合同**解析。四条路线只把这个选择传进来，不各写一套规则，所以同一次部署在 C++/QML/Generic/QPA 上的答案一致。

解析优先级（每个路径独立）：

| 路径 | 优先级 |
| --- | --- |
| 安全描述文件 | 应用/启动显式选择 > `HYREMOTE_CONFIG_FILE` >（无） |
| 状态目录 | 显式选择 > `HYREMOTE_STATE_DIR` > `<描述文件所在目录>/state` > Qt 平台用户数据目录 |
| 秘密引用 | 显式选择 > `HYREMOTE_SECRET_FILE` >（无） |

没有任何 `CWD` 或 home 兜底；相对路径规范化为绝对路径；由配置文件派生的状态目录以**配置文件所在目录**为锚点，不依赖启动目录。

四条路线上的显式选择入口：

- **C++**：`remote.setSecurityConfigFile(path)`（仅在 `Stopped` 时可改）；
- **QML**：`RemoteAccess { securityConfigFile: "..." }`；
- **Generic**：`-plugin hyremote:security-config=<path>`；
- **QPA**：`-platform hyremote:hyremote-security-config=<path>`。

显式或环境给出但不可用（文件不存在/不可读，或状态目录的父目录不存在）时，**只有依赖该路径的功能**失败关闭并给出可操作错误，不会改用其他可写位置：一个不可用的状态目录不会阻止一个可用描述文件启动。

当前公开的显式选择器只有描述文件；状态目录与秘密引用目前只能通过 `HYREMOTE_STATE_DIR` / `HYREMOTE_SECRET_FILE` 选择。运行时使用状态目录持久化水印策略；秘密引用仅解析、校验和报告，不代表凭据管理功能。认证密码实际来自描述文件的 `passwordFile`。参见[宿主远程服务使用指南](hyhost-service-usage.md)。

报告字段：`HOST_CONFIG_FILE` / `HOST_STATE_DIR` / `HOST_SECRET_FILE` 与各自 `_ORIGIN`（`explicit`、`environment`、`config-relative`、`platform-default`、`none`），失败时看 `HOST_PATHS_ERROR`。含义见 [排错](troubleshooting.md)。

---

## 可选：服务端静态文字水印（#589）

水印画在**远端输出**上（Raw/TRLE 与增量刷新都带水印），**不改宿主应用自己的本地画面**，也不需要 Viewer 配合。

默认策略（Owner 裁决，四条路线共用一份实现）：

| 项 | 默认 |
| --- | --- |
| 启用 | **关闭**；只有设置了非空文字才启用 |
| 位置 | 未指定时=**右下角单条**；`tiled` 全屏平铺必须显式选择 |
| 不透明度 | **0.35** |
| 字号 | 16 点（按目标 DPR 换算设备像素，跨屏缩放不变形） |
| 颜色 | `#FFFFFF` |

四条路线上的写法：

- **C++**：`HyRemote::RemoteWatermark w; w.text = "内部资料"; remote.setWatermark(w);`（`clearWatermark()` 关闭）；
- **QML**：`RemoteAccess { watermarkText: "内部资料"; watermarkPosition: "tiled"; watermarkOpacity: 0.5 }`；
- **Generic**：`-plugin hyremote:watermark=内部资料;watermark-position=tiled;watermark-opacity=0.5;watermark-font-size=24;watermark-color=#00FF00`；
- **QPA**：`-platform hyremote:hyremote-watermark=内部资料:hyremote-watermark-position=bottom-left`。

有界且**拒绝而不夹取**：文字 ≤128 码元且必须单行可见（控制字符、零宽字符、bidi 覆盖一律拒绝），不透明度 0.05–1.0，字号 8–96 点，颜色 `#RRGGBB`。任一值非法时：C++/QML 的 setter 返回失败或置 `errorCode=InvalidConfiguration`，诊断报告出现非 `none` 的 `WATERMARK_POLICY_ERROR`，`start()` 直接失败——**绝不会静默输出没有水印的画面**；宿主 Qt 应用本身继续运行。文字放不进画面时同样拒绝，不裁剪、不省略、不缩字。水印不支持、也不接受用户名/IP/时间/设备标识模板；图片 Logo 属于 V1 GA 之后的 #593。

**重启后仍然生效（#591）**：显式配置的水印策略会写入已解析的状态目录（`<状态目录>/watermark.policy`，只含文字/位置/不透明度/字号/颜色，绝不含凭据或描述文件内容）；下次进程启动时若本次没有显式选择，就按该文件恢复。优先级为**本次显式选择 > 已持久化策略 > 共享默认**；显式关闭会删除该文件，因此重启后不会"水印又回来了"。文件被手工改坏或越界时，重新校验失败将**拒绝远端输出**，而非退回无水印画面；宿主应用仍可继续运行。停止后配置完整有效策略或显式关闭，再启动修复。操作者不应把状态目录当成手写配置入口。

**关闭与"只改属性"的明确语义（#761）**：关闭已存水印要用显式开关——Generic 用 `watermark-state=off`，QPA 用 `hyremote-watermark-state=off`；只有它才会清除存储文件。若只给位置/不透明度/字号/颜色而**不给文字**（例如只想临时改一下位置），启动会被**明确拒绝**并给出可操作错误，而不是静默清除一个正在生效的水印——部分水印配置不受支持，请一次把文字和属性写全，或用上面的开关显式关闭。

诊断字段：`WATERMARK_ENABLED`、`WATERMARK_POSITION`、`WATERMARK_OPACITY`、`WATERMARK_FONT_SIZE`、`WATERMARK_COLOR`、`WATERMARK_TEXT_CODE_UNITS`、`WATERMARK_POLICY_ERROR`。报告**只报文字长度，不报文字内容**。

---

## STEP 8 — 最常见的错误

| 症状 | 原因 | 处理 |
| --- | --- | --- |
| `Could not find a package configuration file provided by "HyRemote"` | CMake 没看到 SDK | 给 `CMAKE_PREFIX_PATH` 加 `<HYREMOTE_SDK_ROOT>`，或用 `-DHyRemote_DIR=<HYREMOTE_SDK_ROOT>/lib/cmake/HyRemote` |
| 链接或运行期报 Qt 版本/kit 不匹配 | 应用与 SDK 用了不同的 Qt kit（MSVC vs MinGW，或不同版本） | 两边用同一个 Qt 6.8.3 kit；QPA 路线尤其严格 |
| 部署阶段报 `Given qt.conf path is not an absolute path` | `<MY_APP_DEPLOY>` 是相对路径 | 在 configure 阶段用 `-DCMAKE_INSTALL_PREFIX=<绝对路径>`，再 `cmake --install <MY_APP_BUILD>` |
| Windows 启动报找不到 DLL | 运行了 `<MY_APP_BUILD>` 里的 exe，而不是部署后的 | 运行 `<MY_APP_DEPLOY>/bin/MyApp.exe` |
| `This application failed to start because no Qt platform plugin could be initialized` | 部署目录里缺 `plugins/platforms/` | 用 `hyremote_deploy()` 部署，不要手工只拷 exe |
| QML 报 `module "HyRemote" is not installed` | 没有部署 QML 模块，或没有用 `QML` 关键字 | `hyremote_deploy(TARGET MyApp QML)`，并确认 `<MY_APP_DEPLOY>/qml/HyRemote/qmldir` 存在 |
| 加了 `-plugin hyremote` 却毫无变化 | Generic 载荷没被 Qt 找到 | 确认 `QT_PLUGIN_PATH` 指向 `<HYREMOTE_SDK_ROOT>/plugins`，且 `<HYREMOTE_SDK_ROOT>/plugins/generic/` 里有 `libqhyremote.dll` |
| `-platform hyremote` 报不可用 | SDK 里没有 QPA 载荷，或 Qt 不精确匹配 | QPA 要求构建 HyRemote 时启用 QPA proxy，且 Qt **精确**一致 |
| `:5921` 没有监听 | 应用没起来、`start()` 失败、或状态是 `Unavailable` | 看应用日志与 `remote.lastError()`；`Unavailable` 表示配置的接口当前没有可用 IPv4，接口恢复后监听会自动回来 |
| `:5921` 被占用 | 别的进程已在监听 | 换端口：`remote.setPort(...)`（仅在 `Stopped` 时可改），或先停掉占用者 |
| viewer 连不上，但本机能连 | 选了 loopback，或连错 IP | 用 `<HOST_LAN_IP>`；确认 `0.0.0.0:5921` 在监听 |
| 另一台机器彻底连不上 | Windows Firewall 拦截，或不在同一 LAN | 仅在可信网络和授权来源范围内允许该应用的入站连接（或 TCP 5921）；确认两台机器在同一子网，不向公网开放 |
| 能看画面，但鼠标键盘无效 | 远程输入默认是关的 | `remote.setRemoteInputEnabled(true)`（QML 下 `enabled: true` + `remoteInputEnabled: true`） |
| 本机切到别的应用后再回来，远程端对焦行为异常 | application-scoped focus 限制 | 这是已知限制：焦点语义按应用作用域工作，不承诺跨应用的 OS 级焦点跟随 |

---

## 更新、停用与回滚

| 目标 | 做法 |
| --- | --- |
| 升级 SDK | 用新的 `<HYREMOTE_SDK_ROOT>` 重新 configure/构建/部署 |
| 只升级运行时 | 用新 SDK 的部署输出覆盖 `<MY_APP_DEPLOY>` 里的运行库与插件载荷（不改应用代码） |
| 停用远程访问 | 不调用 `start()`；或在运行期 `stop()` |
| 完全移除 | 去掉 `hyremote_deploy()`、去掉 `HyRemote::RemoteAccess` 链接与头文件引用，重新构建部署 |

全程不需要假设源码树在哪里——你的项目只依赖 **`<HYREMOTE_SDK_ROOT>`** 这一个外部输入。

---

## 下一步

- 四条路线的背景与差异：`docs/getting-started/cpp.md`、`qml.md`、`generic.md`、`qpa-proxy.md`
- 部署细节：`docs/guide/deployment.md`
- 排查手册：`docs/guide/troubleshooting.md`
- 真实开源项目接入案例（pristine 上游 + Generic payload）：`examples/real-world/`
- 架构与输入模型（参考资料，不是入口）：`docs/architecture.md`、`docs/input-model.md`

### 同进程宿主实例（C++）

在配置水印前调用 `access.setInstanceScope("line-a", existingStateDir)`；实例 ID 使用 1–64 位小写 ASCII 字母、数字、下划线和连字符，首位须为字母或数字。目录必须是独立、已存在且可写的绝对路径；同一进程中的 ID 不得重复，目录不能由其他实例或旧有未归属水印策略占用。实例退出后用同一 ID 和目录恢复；保留目录内作用域标记，不手工复制到其他实例。若使用认证描述文件，显式选择该实例目录内自己的描述文件及同一目录内的密码文件（不要依赖进程级环境）；密码事务及四入口统一实例配置另行实现。本切片只支持 C++ 明确配置，其余既有单实例入口保持不变。调用返回 false 时不得启动，诊断报告拒绝异常作用域，不回退到其他状态目录。 命名 ID 在同一进程内唯一；不同进程不得共享同一状态目录（持久标记和文件锁）。目录内容必须由可信部署者管理，这不是对能够任意修改同用户文件系统、硬链接或替换目录的攻击者的安全沙箱。
