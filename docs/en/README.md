# HyRemote documentation

> Language / 语言: **English** | [中文](../README.md)

HyRemote is a remote-access framework for existing Qt applications. The product provides **one Shared Runtime** and four peer integration frontends: C++ API, QML API, Generic Plugin, and QPA. Qt Widgets and Qt Quick are Runtime target types rather than separate products.

This area provides product integration, deployment, security, compatibility, and capability-boundary guidance.

## Start here

| Your scenario | Recommended entry | Current status |
| --- | --- | --- |
| Add a small amount of C++ and control the remote-access lifecycle explicitly | [`getting-started/cpp.md`](getting-started/cpp.md) | peer route |
| Keep the application Qt-only and preserve its native Qt platform | [`getting-started/generic.md`](getting-started/generic.md) | peer route |
| Prefer declarative configuration in a Qt Quick application | [`getting-started/qml.md`](getting-started/qml.md) | peer route |
| Need the specialized `-platform hyremote` zero-code route | [`getting-started/qpa-proxy.md`](getting-started/qpa-proxy.md) | peer route |
| Install, build, and acquire the SDK | [`guide/install.md`](guide/install.md) · [中文](../guide/install.md) | Product guide |
| Package and deploy | [`guide/deployment.md`](guide/deployment.md) · [中文](../guide/deployment.md) | Product guide |
| Host authentication, state, watermark and operational verification | [Host remote service guide](guide/hyhost-service-usage.md) · [中文](../guide/hyhost-service-usage.md) | Product guide |
| Connect a viewer, enable control, and reconnect | [`guide/viewer-connection.md`](guide/viewer-connection.md) | Product guide |
| Security model and deployment boundary | [`security.md`](security.md) · [中文](../security.md) | Product guide |
| Troubleshoot | [`guide/troubleshooting.md`](guide/troubleshooting.md) | Product guide |

## Product overview

Read the [product overview](product-overview.md) to choose an integration route. Check [compatibility](compatibility.md) for your Qt version, platform and route, and read the [security guide](security.md) before deployment.

## Product reference

| Document | Purpose |
| --- | --- |
| [`product-overview.md`](product-overview.md) ｜ [中文](../product-overview.md) | Product positioning, integration frontends, and capability boundaries |
| [`architecture.md`](architecture.md) ｜ [中文](../architecture.md) | Core, Shared Runtime, and four integration frontends |
| [`compatibility.md`](compatibility.md) ｜ [中文](../compatibility.md) | Current platform, Qt, and integration compatibility matrix |
| [`security.md`](security.md) ｜ [中文](../security.md) | Current security behavior, defaults, and unsupported security capabilities |
| [`security-model.md`](security-model.md) ｜ [中文](../security-model.md) | Trust boundaries, threat model, and later security requirements |
| [`known-limitations.md`](known-limitations.md) ｜ [中文](../known-limitations.md) | Known product limitations |
| [`versioning.md`](versioning.md) ｜ [中文](../versioning.md) | Meaning of the product version number |
| [`v1-api-stability.md`](v1-api-stability.md) ｜ [中文](../v1-api-stability.md) | Public API stability boundary |
| [`widgets-capture.md`](widgets-capture.md) ｜ [中文](../widgets-capture.md) | Widgets capture model |
| [`quick-capture.md`](quick-capture.md) ｜ [中文](../quick-capture.md) | Qt Quick capture model |
| [`input-model.md`](input-model.md) ｜ [中文](../input-model.md) | Remote-input model |
| [`qml-consumption.md`](qml-consumption.md) ｜ [中文](../qml-consumption.md) | QML API consumption, deployment, and lifecycle |
| [`dependency-policy.md`](dependency-policy.md) ｜ [中文](../dependency-policy.md) | Product dependency policy |
| [`release-package-manifest.md`](release-package-manifest.md) ｜ [中文](../release-package-manifest.md) | SDK/runtime payload definition |
| [`sdk-consumption.md`](sdk-consumption.md) ｜ [中文](../sdk-consumption.md) | SDK acquisition, integration, and deployment contract |

## How the four frontends relate

```text
C++ API ---------\
QML API ----------\
Generic Plugin ----> Shared Runtime -> Core
QPA --------------/
```

The four frontends are peers:

- **C++ API**: application links `HyRemote::RemoteAccess`;
- **QML API**: `import HyRemote`, a thin declarative frontend over the same Runtime;
- **Generic Plugin**: public Qt plugin route that keeps the native QPA/platform identity;
- **QPA**: private-ABI Factory Trampoline that delegates to the native platform integration.

No frontend creates a second Session, capture, input, or transport architecture.

## Capability boundaries

The four integration routes are **peers**; each has its own stated conditions (QPA needs an **exact** Qt private-ABI
match). Capability that does not exist is stated as such rather than parked behind a placeholder label.

Security, compatibility, and platform claims are limited to the explicitly stated matrix; similar environments are not assumed to be supported.
