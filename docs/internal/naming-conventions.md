# 命名规范

> 语言 / Language：**中文** ｜ [English](../en/internal/naming-conventions.md)

本文记录 HyRemote 的现行命名约定，目的是让贡献者有明确依据，不必从目录结构反推。V0.3.7.0 按 #969 的已批准边界分组迁移自研内部文件；公开 API 冻结面见 [`v1-api-stability.md`](../v1-api-stability.md)。

新对象放在哪个目录、未来扩展点如何组织，见 [`repository-layout.md`](repository-layout.md)。

## 产品身份与四种拼写

`HyRemote` 是产品身份和公开命名空间。它周围有四种刻意保留的拼写，每种**只**在对应语境中正确：

| 拼写 | 适用范围 |
| --- | --- |
| `HyRemote` | 产品名、`HyRemote::` C++ 命名空间别名、安装头目录 `HyRemote/`、QML 模块与 URI `HyRemote`、产物名 `HyRemoteRemoteAccess` |
| `hyremote` | C++ 命名空间 `hyremote`、内部源文件名，以及不会离开库的小写标识符 |
| `HYREMOTE_` | CMake 选项和预处理宏 |
| `hyremote-` | CMake target、库和测试 target 名 |
| `qhyremote` | Transparent QPA 平台模块，遵循 Qt 自己的平台插件命名约定 |

新增的全局 C 风格符号或宏使用 `HYREMOTE_` 前缀。`HyRemote::` 内的公开 C++ 类型保持正常 PascalCase，不再额外加前缀，避免出现 `HYRemoteAccess` 这类重复。内部类型留在自己的命名空间或类作用域内。

## 新建自研文件（现行要求）

新增自研源码（含头文件和测试源码）及项目技术文档的文件名以小写 `hy` 开头，例如 `hyframebuffer_p.h`、`hyframebuffer.cpp`、`hycapture-design.md`。源码命名参照 Qt（主类型或模块名连续小写，私有库头 `.h`、`_p.h`），保留现有命名空间。既有固定入口（如 `AGENTS.md`、`CMakeLists.txt`）、标准构建/配置/发行路径、第三方文件及已发布 API/ABI、安装路径的兼容性要求例外。既有内部文件按 #969 的兼容与真实引用审计分组迁移；不做无差别批量重命名，不借文件命名改变类型名、公开符号或协议。#969 的 P0 盘点仅为研究记录，未批准的类名迁移不生效。

## C++

- 命名空间：实现使用 `hyremote`，公开别名命名空间使用 `HyRemote::`。
- 类型、类和结构体：`PascalCase`（`RemoteAccess`、`RemoteFrame`、`SessionStats`）。
- 枚举：`enum class`，枚举值使用 `PascalCase`。
- 函数和方法：`camelCase`。
- 私有数据成员：`m_` 加 camelCase；使用 pimpl 的实现通常把数据放在 `struct Impl` 中，因此公开头文件很少出现成员命名。
- 已有公开头文件路径如 `src/integrations/cpp/include/HyRemote/RemoteAccess.h` 属于兼容契约，保留原名。
- 新增或按 #969 迁移的自研库实现文件参照 Qt 使用连续小写主类型/模块名，例如 `hyframebuffer.cpp`；非公开私有库头采用 `hyframebuffer_p.h` 与传统 include guard。实际平台特化可使用 Qt 惯用的 `_win`、`_unix` 等后缀。
- 工具、示例和测试源码遵守 `hy` 前缀及适用的 Qt 命名惯例，固定入口和实际兼容要求例外；其头文件可使用 `#pragma once`。

### 两种公开头文件形式是刻意保留的

两种形式同时存在，不是漂移：

- `src/core/include/hyremote/core/*.hpp`：小写目录和扩展名，对应内部 STATIC target 的内部命名空间，不是安装型应用 SDK；
- `src/integrations/cpp/include/HyRemote/RemoteAccess.h`：PascalCase 目录和 `.h`，对应安装后的公开头目录名和公开类型。

保留这些已存在的接口路径；新增或迁移私有实现头按上面的 Qt 风格规则处理，不以历史 `.hpp` 扩展名作为新文件先例。

### 现有文件名例外

以下现有 V1 QML 前端文件按既有注册与兼容边界保留原名：

- `src/integrations/qml/QmlRemoteAccess.cpp`
- `src/integrations/qml/QmlRemoteAccess.h`
- `src/integrations/qml/QmlRemoteAccessDiagnostics.cpp`

此外，保留既有 Core 接口头的九个路径、公开 SDK 头及 Qt 应用固定 `main.cpp` / `Main.qml` 入口；QML 自有类型文件使用 Qt 的大写类型名（如 `HyToolWorkbench.qml`）。上述例外不是新文件的命名先例。新增或迁移内部文件遵守上述 Qt 命名惯例与 `hy` 前缀；不另设强制 snake_case 规则。

仓库以 `.github/scripts/check_source_naming.py` 做命名审计；当前工作流为 advisory，不是 required status。审计检查全仓适用 C++ 源码路径和私有库头的 include guard，包括既有及 Git rename 文件；平台特化后缀与实际类型对应关系仍需人工审查。审计只报告，不重命名、不格式化；自动检查覆盖的项目不等于 Qt 风格或全仓迁移已全部验收。

## CMake

- 选项和预处理宏：`HYREMOTE_`（`HYREMOTE_BUILD_TESTS`、`HYREMOTE_WITH_QPA_PROXY`）。
- target、库和测试 target：`hyremote-`（`hyremote-core`、`hyremote-remoteaccess`、`hyremote-qpa-native-semantics`）。
- 导出包和别名 target：`HyRemote::<Component>`。
- 平台模块沿用 Qt 约定：`qhyremote`。

## QML

- 模块和 URI：`HyRemote`，使用 `import HyRemote`。
- 模块目录必须等于 URI，因此 payload 位于 `src/qml`，不是扁平目录；这是 QML 的要求，不是风格选择。
- 元素使用 `QML_NAMED_ELEMENT(RemoteAccess)`，没有前缀，因为 QML import 形成单一全局命名空间。这是命名面唯一真实的冲突风险，**1.x 接受该风险**；改变它会破坏公开 API。

## V1 不做什么

- 不为了统一拼写而无差别批量重命名；保留已发布兼容面，按 #969 分组实施内部文件规范化。
- 不改变 C++ 前端的公开安装路径、其 target、`HyRemote::RemoteAccess`、其 `EXPORT_NAME` 或安装包契约；布局、构建和包预期已经冻结（见 `repository-layout.md` 和 `v1-api-stability.md`）。
- 不为 QML 元素增加前缀或别名，也不对 V1.1 做预先承诺。
- 不因为语言或注释改动而修改标识符、日志 token 或 CMake target 名。
