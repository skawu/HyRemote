# 安装、构建与接入准备

> 语言 / Language：**中文** ｜ [English](../en/guide/install.md)

本文说明如何构建 HyRemote、生成可安装 SDK，以及如何从应用工程中消费 HyRemote。内容按当前产品形态编写，不包含内部验收过程或开发历史。

## 选择与你的应用一致的构建入口

- Qt 5.15 LTS：现有 Windows x86_64 MSVC C++/Widgets 应用使用 qmake；参见下方 [Qt 5.15：qmake 源码构建与应用接入](#qt-515qmake-源码构建与应用接入)。已验证参考 Kit 为 Qt 5.15.2 `msvc2019_64`，兼容级别仍为 Limited。
- Qt 6：使用应用现有 Kit 和 CMake；下文其余构建、安装与四入口示例适用于此路线。当前参考 Kit 为 Qt 6.8.3，QPA 必须匹配精确私有 ABI。

无需为 HyRemote 单独选择一个不同的 Qt 版本或编译器；不得混用两个 Kit 的二进制产物。Qt5/CMake 与 Qt6/qmake 不作为用户主流接入路线。

## 当前产品环境

当前参考环境：

| 维度 | 当前产品状态 |
| --- | --- |
| 操作系统 | Windows x86_64 为已认证参考平台；Linux x86_64 待用户验证 |
| Qt | Qt 6.8.3 reference |
| C++ API | 并列路线 |
| Generic Plugin | 并列路线 |
| QML API | peer route |
| QPA | **Limited，仅已认证的 Qt 6.8.3 精确私有 ABI 组合** |
| 嵌入式 Linux / ARM64 / EGLFS / Wayland | User-validation pending（待用户验证）；不构成已认证支持声明 |
| Qt 5.15 LTS | Windows x86_64 MSVC C++/Widgets：Limited，使用 qmake；其他接入与平台以兼容性表为准 |

精确状态见 [`../compatibility.md`](../compatibility.md)。

## 前置工具

推荐准备：

- CMake 3.21+；
- Ninja；
- Qt 6.8.3 开发套件；
- Windows：MSVC x64；
- Linux：GCC/Clang x86_64。

QPA 额外需要与 Qt 6.8.3 **完全匹配**的 Qt private Gui 开发目标。

## 从源码构建 HyRemote

Qt6/CMake 路线的仓库构建入口是 `build.cmd`。它在 Windows 和 POSIX shell 上都可运行，并从 `build.yml` 读取配置。`build.cmd build` 配置并编译，`build.cmd install` 把产品/SDK 树生成到 `build/install/`，`build.cmd test` 构建并运行测试，`build.cmd clean` 删除构建树，`build.cmd rebuild` 等价于 clean 加 build。`build/` 下的内容是开发中间产物，`build/install/` 下的内容才是用户与 SDK 消费者真正使用的东西。

先查看最终配置：

```text
PowerShell:  .\build.cmd build --show-config
POSIX:       sh ./build.cmd build --show-config
```

常规构建：

```text
PowerShell:  .\build.cmd build --integrations=cpp,generic --qt-prefix=<path>/Qt/6.8.3/<kit>
POSIX:       sh ./build.cmd build --integrations=cpp,generic --qt-prefix=<path>/Qt/6.8.3/<kit>
```

开发时需要完整四 frontend：

```text
PowerShell:  .\build.cmd install --integrations=cpp,qml,generic,qpa --qt-prefix=<path>/Qt/6.8.3/<kit>
POSIX:       sh ./build.cmd install --integrations=cpp,qml,generic,qpa --qt-prefix=<path>/Qt/6.8.3/<kit>
```

需要示例或测试时显式加入：

```text
PowerShell:  .\build.cmd test --integrations=cpp,generic --examples
POSIX:       sh ./build.cmd test --integrations=cpp,generic --examples
```

命令行参数覆盖 `build.yml` 中的对应配置。四个 integration 是独立选择项；选择 Generic、QML 或 QPA 不会把 C++ frontend 当作父实现隐式打开。

### 安全续装、失败恢复与卸载（develop SDK）

`build.cmd install` 会在专属构建目录内先安装到新的同卷临时树，并核对生成的清单、实际安装文件和所选入口；通过才替换 `<build-dir>/install`。同一构建身份重复安装时，旧 SDK 必须由本入口创建且未被额外修改；旧版本没有所有权记录的安装、目录内含用户文件、身份不同或链接指向不明确时拒绝自动替换，保留旧目录，改用新的独立 `--build-dir`。例如，在新源码工作区使用同一应用 Kit（将示例变量值替换为本机实际 Qt Kit 路径）：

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

升级前停止使用该 SDK 的进程，勿同时运行其他构建、清理或写入程序；项目配置切换至新 `sdk-new/install` 后重新配置独立应用构建目录，实际验证连接。保留上一个独立构建目录，可以在失败时恢复该 CMake 前缀并重新构建/部署应用，避免混用旧新库。不同 Kit/构建身份始终使用不同目录。 回退依赖预先保留的独立前缀，不是成功续装后的自动版本回滚。

安装或校验失败时旧安装未被删除。若提示 `INSTALL_RECOVERY_REQUIRED` 或存在 `.hyremote-install-transaction-*`，停止所有写入，按诊断给出的 `install`、事务内 `old` 和 `new` 路径检查实际文件及清单；不得直接清理或再次执行安装。若 `install` 缺失、`old` 明确为完整旧 SDK，人工在同一卷恢复旧名；状态不明时保留全部文件并寻求维护支持，必要时使用独立新目录。只有确认有效安装及所保留数据后，才处置已确认不再需要的事务目录。该机制仅针对自有、合作式独占目录的普通安装失败，不保证断电恢复或阻止不遵守锁的外部写者。构建、安装、测试和清理会使用同一稳定的同级锁；锁文件在命令结束后保留，请勿手动删除正在使用的锁。

卸载是用户主动选择的操作。先在应用中移除/切换 SDK 引用，退出相关进程；确认独立构建目录无须保留且无恢复事务后，主动执行 PowerShell 的 `.\build.cmd clean --build-dir=sdk-new` 或 POSIX 的 `sh ./build.cmd clean --build-dir=sdk-new`，删除该构建树及其中安装产物。宿主配置、密码与状态目录必须独立备份，不应放在可清理的开发构建树内。本操作不卸载已部署到独立应用目录的程序或系统 Qt，不删除它们。

### 多个 Qt 版本 / Kit 怎样选择

**指定完整 Kit 路径就是一次性选择**，不需要再次确认。比如编辑 `build.yml`：

```yaml
qt:
  prefix: "C:/Qt/6.8.3/msvc2022_64"
```

或者临时覆盖：`build.cmd build --qt-prefix=C:/Qt/6.8.3/msvc2022_64`。两者同时指定时，**命令行优先**。Qt 版本号（例如 `6.8.3`）不足以确定 Kit，因为同版本可同时安装 MSVC/MinGW、不同架构。

若 `qt.prefix` 留空，构建工具先尊重 `QTDIR/CMAKE_PREFIX_PATH`，再检测常规安装目录；仅有一个符合当前构建要求的 Kit 可直接使用。**多个可用 Kit 时，交互终端显示编号与版本、编译器 Kit、完整路径；必须输入编号，不预选最新或第一个，也不修改仓库中的 `build.yml`。** `--show-config` 只报告，不提示。

CI、脚本或无交互终端请设置固定的 `qt.prefix` / `--qt-prefix`，可添加 `--no-prompt` 禁用询问；若存在歧义会在配置前失败并列出候选项，绝不阻塞等待输入。取消或输入无效也不会替你做选择。

Qt 5.15 用户使用下节的 qmake 入口，不使用本节 Qt6/CMake 配置；普通 QPA 仍要求精确 Qt **6.8.3 private ABI**；Qt 6.12.1 的 A0/A1 仅限定研发资格，必须使用对应已安装资格 SDK 与实际同 Kit 指纹，不代表发行支持，见 [QPA 接入资格专用路径](../getting-started/qpa-proxy.md#qt-6121-研发资格专用-sdk非正式发行支持)。选择 Kit 不等于声明该版本已被产品认证。

## Qt 5.15：qmake 源码构建与应用接入

本路线仅面向 Windows x64 MSVC C++/Widgets 应用。HyRemote 与应用使用同一个 Kit；构建 Runtime 时需要该 Kit 的 Qt Gui private 开发头，消费应用不需要私有头。

1. 在 Qt Creator 中使用应用已有的 Qt 5.15 MSVC Kit 打开仓库根目录 `hyremote.pro`，使用独立构建目录与 Release 配置。也可在已配置该 Kit 的 x64 MSVC 命令提示符中执行以下命令（将路径替换为实际路径；构建目录应已创建）：

   ```bat
   set "HYREMOTE_PREFIX=C:\sdk\HyRemote-qt5"
   cd /d "<HYREMOTE_QMAKE_BUILD>"
   qmake "<HYREMOTE_REPO>\hyremote.pro" CONFIG+=release CONFIG-=debug
   nmake
   nmake install
   ```

   Qt Creator 路线同样设置构建环境的 `HYREMOTE_PREFIX`，构建后执行 install 目标。命令行使用当前 Kit 的 qmake 与 nmake，不从其他 Qt 安装目录获取工具。

2. 安装后确认以下四个文件存在：

   - `%HYREMOTE_PREFIX%\include\HyRemote\RemoteAccess.h`
   - `%HYREMOTE_PREFIX%\include\HyRemote\RemoteAccessExport.h`
   - `%HYREMOTE_PREFIX%\lib\HyRemoteRemoteAccess.lib` 与同目录 `HyRemoteRemoteAccess.dll`
   - `%HYREMOTE_PREFIX%\lib\cmake\HyRemote\hyremote.pri`

   这是 qmake 安装前缀，不包含 CMake package 或 `HYREMOTE-MANIFEST.txt`；不能用 Qt6/CMake 安装树的静态检查判据代替此路线的验证。

3. 在现有应用的 `.pro` 中增加：

   ```qmake
   QT += widgets
   HYREMOTE_PREFIX = $$(HYREMOTE_PREFIX)
   isEmpty(HYREMOTE_PREFIX): error("HYREMOTE_PREFIX must point at the installed HyRemote prefix")
   include($$HYREMOTE_PREFIX/lib/cmake/HyRemote/hyremote.pri)
   ```

   使用同一 Kit 配置、构建应用；C++ 中仍使用 `#include <HyRemote/RemoteAccess.h>` 和 `HyRemote::RemoteAccess`，参照 [C++ 接入示例](integrate-your-project.md#step-4--一个完整可复制的-c-项目)。

4. 部署时将 `HyRemoteRemoteAccess.dll` 放在应用可执行文件旁，并按应用已有的 Qt Widgets 部署流程部署匹配 Kit 的 Qt 运行库和平台插件。应用目录应可独立运行，不依赖开发机 SDK 路径。启动应用、确认 RemoteAccess 启动成功，并使用兼容查看器连接；不要把仅编译或仅找到 DLL 当作连接成功。

Qt5 的 Quick/QML/Generic/QPA 不属于本用户接入路线；完整限定状态见 [兼容性](../compatibility.md)。

## 直接使用 CMake

如果你把 HyRemote 当作普通 CMake 工程构建，也可以直接配置：

```bash
cmake -S . -B build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.3/<kit> \
  -DHYREMOTE_BUILD_CPP_API=ON \
  -DHYREMOTE_WITH_GENERIC_PLUGIN=ON
cmake --build build --parallel
```

可选 frontend：

```text
-DHYREMOTE_BUILD_QML_API=ON
-DHYREMOTE_WITH_GENERIC_PLUGIN=ON
-DHYREMOTE_WITH_QPA_PROXY=ON
```

QPA 需要 Qt 6.8.3 exact + `Qt6::GuiPrivate`。

## 生成 installed SDK

设置安装前缀并执行标准 CMake install：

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

如果需要 QML/QPA payload，在生成 SDK 时按需开启对应 frontend。

安装后的应用通过：

```cmake
find_package(HyRemote CONFIG REQUIRED)
```

消费产品，不需要知道 HyRemote 内部目录结构。

## 已安装 SDK：C++ API

Qt Widgets：

```cmake
find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets)
find_package(HyRemote CONFIG REQUIRED)

target_link_libraries(MyApp PRIVATE
    Qt6::Widgets
    HyRemote::RemoteAccess
)
```

Qt Quick：

```cmake
find_package(Qt6 6.8 REQUIRED COMPONENTS Quick)
find_package(HyRemote CONFIG REQUIRED)

target_link_libraries(MyApp PRIVATE
    Qt6::Quick
    HyRemote::RemoteAccess
)
```

Widgets 与 Quick 使用同一个 `HyRemote::RemoteAccess`。

详见 [`../getting-started/cpp.md`](../getting-started/cpp.md)。

## 已安装 SDK：Generic Plugin

Generic 应用保持 Qt-only，不链接任何 HyRemote target：

```cmake
find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets)
find_package(HyRemote CONFIG REQUIRED)

target_link_libraries(MyExistingApp PRIVATE Qt6::Widgets)

install(TARGETS MyExistingApp RUNTIME DESTINATION bin)
hyremote_deploy(TARGET MyExistingApp GENERIC)
```

运行时通过 Qt generic-plugin 机制激活：

```text
MyExistingApp -plugin hyremote
```

详见 [`../getting-started/generic.md`](../getting-started/generic.md)。

## 已安装 SDK：QML API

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

部署：

```cmake
hyremote_deploy(TARGET MyQmlApp QML)
```

完整接入示例及部署要求见 [QML API 接入](../getting-started/qml.md)。

## 已安装 SDK：QPA

应用保持 Qt-only：

```cmake
find_package(Qt6 6.8.3 EXACT REQUIRED COMPONENTS Widgets)
find_package(HyRemote CONFIG REQUIRED)

target_link_libraries(MyExistingApp PRIVATE Qt6::Widgets)

install(TARGETS MyExistingApp RUNTIME DESTINATION bin)
hyremote_deploy(TARGET MyExistingApp QPA)
```

启动：

```text
MyExistingApp -platform hyremote
```

QPA 只对明确声明的 exact Qt/private-ABI 组合成立。当前参考是 Qt 6.8.3。

## 源码接入

也可以把 HyRemote 作为源码子项目：

```cmake
find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets)

set(HYREMOTE_BUILD_CPP_API ON CACHE BOOL "" FORCE)
set(HYREMOTE_WITH_GENERIC_PLUGIN ON CACHE BOOL "" FORCE)
add_subdirectory(third_party/HyRemote EXCLUDE_FROM_ALL)

add_executable(MyApp main.cpp)
target_link_libraries(MyApp PRIVATE Qt6::Widgets HyRemote::RemoteAccess)
```

源码接入与 installed SDK 使用同一个产品 API 和部署模型。

同一次 CMake configure 中不要混用：

```text
find_package(HyRemote)
+
add_subdirectory(HyRemote)
```

选择一种 acquisition source 即可。

## 部署

HyRemote 的统一部署入口是：

```cmake
hyremote_deploy(TARGET MyCppApp)
hyremote_deploy(TARGET MyQmlApp QML)
hyremote_deploy(TARGET ExistingQtApp GENERIC)
hyremote_deploy(TARGET ExistingQtApp QPA)
```

正常部署应从应用自己的部署目录运行，不需要把 `QT_PLUGIN_PATH`、`LD_LIBRARY_PATH` 等变量指回 HyRemote/Qt SDK 或构建树。

详见 [`deployment.md`](deployment.md)。

## 安全默认值

当前产品默认：

- `0.0.0.0:5921`；
- 远程输入关闭；
- `Insecure` 未认证、未加密，在绑定范围内可达，仅用于可信局域网；
- `Authenticated` 只有在 HyRemote 构建包含 transport-security capability 且配置了有效 security descriptor 时才可用；当前提供 VNC authentication，但流量不加密；
- 默认 build/profile 不代表 authenticated transport 已编译进产品；
- `AuthenticatedEncrypted` 尚未实现，始终在监听器创建前 fail-closed，且不会降级到较弱 profile。

不要把当前产品直接暴露到公网。详见 [`../security.md`](../security.md)。

## 下一步

- C++ API：[`../getting-started/cpp.md`](../getting-started/cpp.md)
- Generic Plugin：[`../getting-started/generic.md`](../getting-started/generic.md)
- QML API：[`../getting-started/qml.md`](../getting-started/qml.md)
- QPA：[`../getting-started/qpa-proxy.md`](../getting-started/qpa-proxy.md)
- 部署：[`deployment.md`](deployment.md)
- 兼容性：[`../compatibility.md`](../compatibility.md)
- 已知限制：[`../known-limitations.md`](../known-limitations.md)