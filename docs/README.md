# HyRemote 文档

> 语言 / Language：**中文** ｜ [English](en/README.md)

HyRemote 是面向现有 Qt 应用的远程访问框架。产品提供**一个共享 Runtime**，以及四种并列的接入方式：C++ API、QML API、Generic Plugin 和 QPA。Qt Widgets 与 Qt Quick 是 Runtime 的目标类型，不是两套产品。

这里集中提供产品接入、部署、安全、兼容性和能力边界说明。

## 从这里开始

按以下步骤完成首次接入。

1. **安装 / 构建 HyRemote** → [`guide/install.md`](guide/install.md) ｜ [English](en/guide/install.md)
2. **接入你的 Qt 项目** → [`guide/integrate-your-project.md`](guide/integrate-your-project.md)
   ｜ [English](en/guide/integrate-your-project.md)
3. **运行并连接 viewer** → [`guide/viewer-connection.md`](guide/viewer-connection.md)

真实开源项目接入案例 → [`../examples/real-world/`](../examples/real-world/)

| 你的场景 | 该读哪条路线 |
| --- | --- |
| 新增少量 C++ 代码，显式控制远程访问生命周期 | [`getting-started/cpp.md`](getting-started/cpp.md) |
| 不修改应用业务代码，保持原生 Qt platform | [`getting-started/generic.md`](getting-started/generic.md) |
| Qt Quick 应用偏好声明式配置 | [`getting-started/qml.md`](getting-started/qml.md) |
| 需要 `-platform hyremote` 的专用零代码入口 | [`getting-started/qpa-proxy.md`](getting-started/qpa-proxy.md) |
| 安装、构建和 SDK 接入 | [`guide/install.md`](guide/install.md) ｜ [English](en/guide/install.md) |
| 打包与部署 | [`guide/deployment.md`](guide/deployment.md) ｜ [English](en/guide/deployment.md) |
| 宿主认证、状态、水印及操作验证 | [宿主远程服务使用指南](guide/hyhost-service-usage.md) ｜ [English](en/guide/hyhost-service-usage.md) |
| 连接查看器、远程控制、重连 | [`guide/viewer-connection.md`](guide/viewer-connection.md) |
| 安全模型与部署边界 | [`security.md`](security.md) ｜ [English](en/security.md) |
| 排错 | [`guide/troubleshooting.md`](guide/troubleshooting.md) |

## 产品概览

到[产品概览](product-overview.md)了解各接入方式的适用场景。接入前查阅[兼容性矩阵](compatibility.md)，确认所用 Qt 版本、平台和接入方式。部署前查阅[安全说明](security.md)。

## 产品参考

| 文档 | 说明 |
| --- | --- |
| [`product-overview.md`](product-overview.md) ｜ [English](en/product-overview.md) | 产品定位、集成方式、能力边界 |
| [`architecture.md`](architecture.md) ｜ [English](en/architecture.md) | Core、Shared Runtime、四个 integration frontend 的产品架构 |
| [`compatibility.md`](compatibility.md) ｜ [English](en/compatibility.md) | 当前平台、Qt、接入方式兼容矩阵 |
| [`security.md`](security.md) ｜ [English](en/security.md) | 当前安全行为、默认值和不支持的安全能力 |
| [`security-model.md`](security-model.md) ｜ [English](en/security-model.md) | 信任边界、威胁模型与后续安全要求 |
| [`known-limitations.md`](known-limitations.md) ｜ [English](en/known-limitations.md) | 已知限制 |
| [`versioning.md`](versioning.md) ｜ [English](en/versioning.md) | 产品版本号的含义 |
| [`v1-api-stability.md`](v1-api-stability.md) ｜ [English](en/v1-api-stability.md) | 公开 API 稳定性边界 |
| [`widgets-capture.md`](widgets-capture.md) ｜ [English](en/widgets-capture.md) | Widgets 采集模型 |
| [`quick-capture.md`](quick-capture.md) ｜ [English](en/quick-capture.md) | Qt Quick 采集模型 |
| [`input-model.md`](input-model.md) ｜ [English](en/input-model.md) | 远程输入模型 |
| [`qml-consumption.md`](qml-consumption.md) ｜ [English](en/qml-consumption.md) | QML API 的使用、部署与生命周期 |
| [`dependency-policy.md`](dependency-policy.md) ｜ [English](en/dependency-policy.md) | 产品依赖策略 |
| [`release-package-manifest.md`](release-package-manifest.md) ｜ [English](en/release-package-manifest.md) | SDK / 运行时载荷定义 |
| [`sdk-consumption.md`](sdk-consumption.md) ｜ [English](en/sdk-consumption.md) | SDK 获取、接入与部署契约 |

## 四种接入方式的关系

```text
C++ API ---------\
QML API ----------\
Generic Plugin ----> Shared Runtime -> Core
QPA --------------/
```

四种入口之间没有父子关系：

- **C++ API**：应用链接 `HyRemote::RemoteAccess`；
- **QML API**：`import HyRemote`，薄封装同一个 Runtime；
- **Generic Plugin**：Qt public plugin 路径，保持 native QPA/platform identity；
- **QPA**：使用 Qt private ABI 的 Factory Trampoline，委托给原生 platform integration。

无论从哪个入口进入，都不会创建第二套 Session、capture、input 或 transport 架构。

## 能力边界

四种接入方式都是对等路线，各自有明确的适用条件（QPA 需要与 Qt 私有 ABI **精确**一致）。未实现的能力会被直接说明，而不是标记为"待办"占位。

安全、兼容性和平台支持以对应产品矩阵为准，不从相似环境自动推导。
