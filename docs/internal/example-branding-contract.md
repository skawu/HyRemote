# HyRemote V1 Example Branding Contract

Normative product rule: every HyRemote-authored GUI example uses the canonical HyRemote project logo/icon; third-party upstream applications retain their own branding.

## Canonical asset provenance

The previously implemented and verified project-logo work in PR #160 used:

```text
assets/branding/huayan-logo-single.png
```

That PR was closed during V1 scope convergence and was not merged, which is why the pre-ruling tree carried no branding asset at all. The asset has since been **restored from this provenance** rather than invented for the examples: it is the product mark at the repository root, `logo/huayan-logo-single.png`.

The single repository-wide move this document called for has been performed: the historical `assets/branding/huayan-logo-single.png` became `logo/huayan-logo-single.png`, with no duplicate, no documentation-owned copy and no per-example copy left behind.

## Consumption contract

Examples must consume the logo through one project-owned resource/deployment mechanism rather than copying the image into each example.

PR #160 already established a working Qt resource shape:

```text
hyremote-branding.qrc
  -> alias :/hyremote/branding/huayan-logo-single.png
```

and application setup equivalent to:

```cpp
QGuiApplication::setWindowIcon(
    QIcon(QStringLiteral(":/hyremote/branding/huayan-logo-single.png")));
```

The migration may centralize this further, but must preserve the one-source principle.

## Requirements

- application/window icon on supported desktop platforms;
- Widgets, Quick and QML self-authored examples use the same canonical logo;
- 产品工具的原生窗口标题栏承担品牌呈现；不在工作区重复展示同一 Logo。该规则覆盖历史 production showcase 的额外标识要求；示例仍按原合同使用同一资产；
- installed-SDK/deployed examples must resolve branding without the original source tree;
- no independent example-local logo copies;
- CI/package checks detect missing/stale canonical branding references;
- third-party qBittorrent remains pristine and keeps upstream branding.

## Historical evidence

PR #160 verified that all five then-current self-authored GUI examples configured, built and linked with the shared `.qrc` branding mechanism and that Windows application/window class icons were populated. Reuse that evidence/design input; do not retry the already-rejected absolute-resource and broken `BASE` variants documented there.

Refs #41 #109 #160 #176 #209.
