# Naming conventions

> Language / 语言: **English** | [中文](../../internal/naming-conventions.md)

This document records the naming conventions HyRemote **already** uses. It exists so contributors have a written authority instead of inferring the rules from the tree. It introduces no rename; see "What V1 does not do" below, and [`v1-api-stability.md`](../../v1-api-stability.md) for the frozen public surface.

Placement rules (which directory a new thing belongs in) live in [`repository-layout.md`](../../internal/repository-layout.md), together with the extension points for future work.

## Product identity and the four spellings

`HyRemote` is the product identity and the public namespace. Around it there are four deliberate spellings, and each is correct **only** in its own context:

| Spelling | Applies to |
| --- | --- |
| `HyRemote` | Product name, `HyRemote::` C++ namespace alias, installed header directory `HyRemote/`, QML module and URI `HyRemote`, artifact `HyRemoteRemoteAccess` |
| `hyremote` | C++ namespace `hyremote`, internal source file names, and lower-case identifiers that never leave the library |
| `HYREMOTE_` | CMake options and preprocessor macros |
| `hyremote-` | CMake targets, library and test target names |
| `qhyremote` | The Transparent QPA platform module, per Qt's own platform-plugin naming convention |

A new globally exposed C-style symbol or macro carries the `HYREMOTE_` prefix. Public C++ types inside `HyRemote::` keep normal PascalCase names and are **not** additionally prefixed (no `HYRemoteAccess`-style duplication). Internal types stay normally scoped inside their own namespace or class.

## New project-owned files (current requirement)

New project-owned source files (including headers and test sources) and technical documents use the lowercase `hy` filename prefix, for example `hyframebuffer.hpp`, `hyframebuffer.cpp` and `hycapture-design.md`. Preserve module extensions and namespaces. Fixed entries such as `AGENTS.md` and `CMakeLists.txt`, standard build/configuration/release paths, third-party files and existing public API/ABI or installation compatibility contracts are exceptions. No bulk renaming and no change to type names, public symbols or wire protocol from filename policy. The #969 P0 inventory is research, not approval of type-name migration.

## C++

- Namespace: `hyremote` for the implementation, `HyRemote::` as the public alias namespace.
- Types, classes and structs: `PascalCase` (`RemoteAccess`, `RemoteFrame`, `SessionStats`).
- Enumerations: `enum class` with `PascalCase` enumerators.
- Functions and methods: `camelCase`.
- Private data members: `m_` followed by camelCase, with the implementation behind a `struct Impl` pimpl in the files that use one; member-name style therefore rarely appears in public headers.
- Public headers: the file name may follow the public type it declares, as in `src/cpp/include/HyRemote/RemoteAccess.h`. This is the one place where a `.h`/PascalCase file name is the convention.
- New internal source and test files: follow the `hy` prefix above and the module's lowercase naming style.

### The two public-header forms are deliberate

Two forms coexist and both are intentional, not drift:

- `src/core/include/hyremote/core/*.hpp` - lower-case directory and extension, mirroring the internal namespace of an internal STATIC target that is not an installed application SDK;
- `src/cpp/include/HyRemote/RemoteAccess.h` - PascalCase directory and `.h`, matching the installed public header directory name and the public type.

Keep new headers in whichever of the two forms their module already uses.

### Existing file-name exceptions

These V1 QML frontend files predate the `snake_case` rule and keep their names under the V1 no-rename policy:

- `src/integrations/qml/QmlRemoteAccess.cpp`
- `src/integrations/qml/QmlRemoteAccess.h`
- `src/integrations/qml/QmlRemoteAccessDiagnostics.cpp`

They are historical exceptions only, not precedent for new files. New internal source and test files must still use `snake_case` and the `hy` prefix requirement above.

The repository audits this with `.github/scripts/check_source_naming.py`; the workflow is currently advisory, not a required status. The audit only reports; it never renames or reformats.

## CMake

- Options and preprocessor macros: `HYREMOTE_` (`HYREMOTE_BUILD_TESTS`, `HYREMOTE_WITH_QPA_PROXY`).
- Targets, libraries and test targets: `hyremote-` (`hyremote-core`, `hyremote-remoteaccess`, `hyremote-qpa-native-semantics`).
- Exported package and alias targets: `HyRemote::<Component>`.
- The platform module keeps Qt's convention: `qhyremote`.

## QML

- Module and URI: `HyRemote`, imported as `import HyRemote`.
- The module directory must equal the URI, which is why the payload lives at `src/qml`, not in a flat directory; this is required by QML, not a style choice.
- The element is `QML_NAMED_ELEMENT(RemoteAccess)`: it carries no prefix, because QML imports form one global namespace. This is the single real collision risk in the naming surface and it is **accepted for 1.x**; changing it would be a breaking public-API change.

## What V1 does not do

- No blanket rename to a unified spelling, and no rename of existing V1 files for style.
- No rename of `src/cpp`, its target, `HyRemote::RemoteAccess`, its `EXPORT_NAME` or the installed package contract; the layout, build and package expectations are frozen (see `repository-layout.md` and `v1-api-stability.md`).
- No prefix or alias for the QML element, and no V1.1 pre-commitment about one.
- Identifiers, log tokens and CMake target names are never changed as part of a language or comment change.
