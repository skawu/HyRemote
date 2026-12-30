import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic as Basic
import QtQuick.Layouts
import QtQuick.Dialogs as NativeDialogs

ApplicationWindow {
    id: root
    objectName: "hyWorkbenchRoot"
    width: 1366
    height: 768
    minimumWidth: 800
    minimumHeight: 600
    visible: true
    title: root.tr("windowTitle")

    property alias currentPage: desktopNavigation.currentIndex
    property alias currentRoute: routeTabs.currentIndex
    property var hyWorkbench: null
    readonly property int titlePx: Math.max(16, Qt.application.font.pixelSize + 2)
    readonly property int bodyPx: Math.max(13, Qt.application.font.pixelSize + 1)
    readonly property int codePx: Math.max(13, Qt.application.font.pixelSize + 1)
    readonly property int auxPx: Math.max(12, Qt.application.font.pixelSize)
    function shortRoute(id) {
        if (id === "qml") return "QML"
        if (id === "generic") return "Generic"
        if (id === "qpa") return "QPA"
        return "C++"
    }

    function checkName(id) {
        const zh = hyWorkbench.language === "zh"
        const names = {
            "manifest": zh ? "SDK 安装清单" : "SDK manifest",
            "kit": zh ? "Qt Kit 信息" : "Qt Kit information",
            "kit-binaries": zh ? "Qt 构建工具" : "Qt build tools",
            "version-match": zh ? "Qt 版本匹配" : "Qt version match",
            "arch-match": zh ? "目标架构匹配" : "Architecture match",
            "qpa-exact": zh ? "QPA 精确资格声明" : "QPA exact qualification declaration",
            "sdk-version": zh ? "SDK 版本" : "SDK version",
            "cmake-package": zh ? "CMake 软件包" : "CMake package",
            "cpp": "C++", "qml": "QML", "generic": "Generic", "qpa": zh ? "QPA 载荷文件" : "QPA payload files"
        }
        return names[id] || id
    }
    function checkResultText(result) {
        const zh = hyWorkbench.language === "zh"
        const names = {
            "PASS_OBSERVED": zh ? "静态检查通过" : "Static check passed",
            "FAIL_OBSERVED": zh ? "缺项或不匹配" : "Missing or mismatched",
            "NOT_RUN": zh ? "未检查" : "Not checked",
            "NOT_APPLICABLE": zh ? "不适用" : "Not applicable",
            "UNKNOWN_SOURCE": zh ? "无法确认" : "Not verified"
        }
        return names[result] || (zh ? "无法确认" : "Not verified")
    }
    function tr(key) {
        const zh = hyWorkbench.language === "zh"
        const map = {
            windowTitle: zh ? "HyRemoteTool · 华颜远程开发工具" : "HyRemoteTool · Developer Workbench",
            version: zh
                ? (hyWorkbench && hyWorkbench.version === "0.0.0"
                   ? "开发构建（未定版）"
                   : "V" + (hyWorkbench ? hyWorkbench.version : "0.0.0"))
                : (hyWorkbench && hyWorkbench.version === "0.0.0"
                   ? "Development build (unversioned)"
                   : "V" + (hyWorkbench ? hyWorkbench.version : "0.0.0")),
            environment: zh ? "开发环境" : "Environment",
            integration: zh ? "集成指导" : "Integration",
            connection: zh ? "连接验证" : "Connection",
            diagnostics: zh ? "诊断报告" : "Diagnostics",
            help: zh ? "帮助" : "Help",
            language: zh ? "语言" : "Language",
            autoLanguage: zh ? "自动跟随系统" : "Auto (system)",
            languageAuto: zh ? "自动跟随系统" : "Follows OS locale",
            languageExplicit: zh ? "已显式保存" : "Explicit preference",
            languageCli: zh ? "语言仅本次生效" : "Language for this launch only",
            languageSaveFailed: zh ? "语言偏好保存失败；已恢复当前生效语言。" : "Could not save language preference; restored the active language.",
            legacy: zh ? "兼容联调入口" : "Legacy access",
            sdkRoot: zh ? "SDK 安装目录" : "SDK directory",
            kitRoot: zh ? "Qt Kit 目录" : "Qt Kit directory",
            browse: zh ? "浏览…" : "Browse…",
            inspect: zh ? "检查环境" : "Check environment",
            checks: zh ? "检查结果" : "Check results",
            emptyChecks: zh ? "选择 SDK 安装目录和项目使用的 Qt Kit，再检查环境。检查不会修改工程或扫描其他目录。" : "Select the SDK directory and the Qt Kit used by your project, then check the environment. This does not modify the project or scan other directories.",
            invalidPort: zh ? "请输入 1–65535 之间的端口号。" : "Enter a port number from 1 to 65535.",
            source: zh ? "来源" : "Source",
            reason: zh ? "原因" : "Reason",
            next: zh ? "下一步" : "Next step",
            routes: zh ? "接入路线" : "Integration routes",
            prerequisites: zh ? "1 前置条件" : "1 Prerequisites",
            minimalCall: zh ? "2 最小接入" : "2 Minimal integration",
            cmakeDeploy: zh ? "3 构建与部署" : "3 Build and deploy",
            launchVerify: zh ? "4 启动与验证" : "4 Launch and verify",
            copyCode: zh ? "复制代码" : "Copy code",
            copy: zh ? "复制完整指导" : "Copy full guidance",
            copyReport: zh ? "复制报告" : "Copy report",
            host: zh ? "远程主机" : "Remote host",
            port: zh ? "端口" : "Port",
            connect: zh ? "连接（只读）" : "Connect (read-only)",
            cancel: zh ? "取消" : "Cancel",
            end: zh ? "结束" : "End",
            sample: zh ? "取样当前帧" : "Sample current frame",
            stage: zh ? "阶段" : "Stage",
            failure: zh ? "失败分类" : "Failure",
            nextStep: zh ? "下一步建议" : "Next step",
            stats: zh ? "本机观察：帧 / 字节 / FPS / 吞吐" : "Local observations: frames / bytes / FPS / throughput",
            frameSize: zh ? "接收帧尺寸" : "Received frame size",
            events: zh ? "连接事件" : "Connection events",
            preview: zh ? "单帧取样" : "Frame sample",
            noSample: zh ? "尚未取样" : "No sample captured",
            diagnosticsPreview: zh ? "连接诊断预览（默认遮蔽端点）" : "Connection diagnostics preview (endpoint redacted)",
            sdkSummary: zh ? "SDK 核对摘要（白名单字段）" : "SDK inspection summary (allow-listed fields)",
            save: zh ? "保存报告" : "Save report",
            masked: zh ? "端点默认遮蔽；报告只含本机客户端观察。" : "Endpoints are redacted by default; reports contain local client observations only.",
            legacyAsk: zh ? "切换到兼容联调入口将结束当前只读验证，并打开既有 Widgets 界面。继续？" : "Switching to legacy access ends the current read-only verification and opens the existing Widgets window. Continue?",
            confirm: zh ? "确认切换" : "Confirm switch",
            helpText: zh ? "此工作台仅做 SDK/Qt Kit 静态核对、四路线指导、只读连接验证与脱敏诊断。不执行命令、不扫描磁盘、不实施远程控制、不宣称 ABI 或运行资格。" : "This workbench only performs static SDK/Kit inspection, four-route guidance, read-only connection verification and redacted diagnostics. It executes no commands, scans no disks, implements no remote control, and claims no ABI or runtime qualification."
        }
        return map[key] || key
    }

    palette.window: "#f3f3f3"
    palette.windowText: "#252525"
    palette.base: "#ffffff"
    palette.text: "#252525"
    palette.button: "#eeeeee"
    palette.buttonText: "#252525"
    palette.highlight: "#28669b"
    palette.highlightedText: "#ffffff"

    component ActionButton: Basic.Button {
        id: button
        property bool primary: false
        implicitHeight: Math.max(28, implicitContentHeight + 10)
        Layout.minimumWidth: implicitWidth
        padding: 5
        leftPadding: 10
        rightPadding: 10
        font.pixelSize: root.bodyPx
        palette.button: primary ? "#e0edf8" : "#eeeeee"
        palette.buttonText: "#252525"
    }

    component NavButton: Basic.TabButton {
        id: navButton
        font.pixelSize: root.bodyPx
        width: implicitWidth
        leftPadding: 16
        rightPadding: 16
        topPadding: 7
        bottomPadding: 7
        palette.windowText: "#1d4f7a"
        palette.brightText: "#454545"
        background: Rectangle {
            implicitHeight: 40
            color: navButton.checked ? "#dceaf5" : (navButton.down ? "#d9d9d9" : "#eeeeee")
            border.width: navButton.visualFocus ? 1 : 0
            border.color: "#28669b"
            Rectangle {
                objectName: navButton.objectName + "Selection"
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 3
                color: "#28669b"
                visible: navButton.checked
            }
        }
    }

    component SectionTitle: Text {
        font.pixelSize: root.bodyPx + 1
        font.bold: true
        color: "#252525"
        wrapMode: Text.WordWrap
    }

    component BodyText: Text {
        font.pixelSize: root.bodyPx
        color: "#454545"
        wrapMode: Text.WordWrap
    }

    component ScrollPage: Flickable {
        id: flick
        property int pageMargin: 12
        contentWidth: width
        contentHeight: inner.implicitHeight + 2 * pageMargin
        clip: true
        default property alias pageContent: inner.data
        function revealControl(control) {
            const pos = control.mapToItem(flick.contentItem, 0, 0)
            const top = pos.y - 8
            const bottom = pos.y + control.height + 8
            if (top < contentY)
                contentY = Math.max(0, top)
            else if (bottom > contentY + height)
                contentY = Math.min(Math.max(0, contentHeight - height), bottom - height)
        }
        ColumnLayout {
            id: inner
            x: flick.pageMargin
            y: flick.pageMargin
            width: Math.max(0, flick.width - 2 * flick.pageMargin - flick.ScrollBar.vertical.width)
            spacing: 8
        }
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
    }

    component RoutePanel: ScrollPage {
        id: routePanel
        property int routeIndex: 0
        property var route: hyWorkbench.routes[routeIndex]
        // The integration page is the sole vertical scroller. The selected
        // route contributes its complete content height to the outer layout.
        interactive: false
        ScrollBar.vertical.policy: ScrollBar.AlwaysOff
        SectionTitle { Layout.fillWidth: true; text: route.title }
        SectionTitle { Layout.fillWidth: true; text: root.tr("prerequisites") }
        BodyText { Layout.fillWidth: true; text: route.prerequisites }
        SectionTitle { Layout.fillWidth: true; text: root.tr("minimalCall") }
        CodeBlock { blockName: "hyRouteCode_" + route.id; codeText: route.call }
        ActionButton {
            objectName: "hyCopyCode_" + route.id
            text: root.tr("copyCode")
            onActiveFocusChanged: if (activeFocus) integrationPage.revealControl(this)
            onClicked: hyWorkbench.copyRouteCode(route.id)
        }
        SectionTitle { Layout.fillWidth: true; text: root.tr("cmakeDeploy") }
        CodeBlock { blockName: "hyRouteDeploy_" + route.id; codeText: route.deploy }
        SectionTitle { Layout.fillWidth: true; text: root.tr("launchVerify") }
        BodyText { Layout.fillWidth: true; text: route.launch + "\n" + route.verify }
        ActionButton {
            objectName: "hyCopyGuide_" + route.id
            text: root.tr("copy")
            primary: true
            onActiveFocusChanged: if (activeFocus) integrationPage.revealControl(this)
            onClicked: hyWorkbench.copyGuidance(route.id)
        }
    }

    component CodeBlock: Rectangle {
        id: block
        property string codeText: ""
        property string blockName: ""
        radius: 0
        color: "#fafafa"
        border.color: "#c9c9c9"
        Layout.fillWidth: true
        Layout.preferredHeight: Math.max(72, codeArea.contentHeight + 16)
        Basic.TextArea {
            id: codeArea
            objectName: block.blockName
            anchors.fill: parent
            anchors.margins: 8
            readOnly: true
            selectByMouse: true
            text: block.codeText
            font.family: "Consolas"
            font.pixelSize: root.codePx
            color: "#1d3342"
            wrapMode: TextEdit.Wrap
            background: Rectangle { color: "transparent" }
            padding: 0
        }
    }

    background: Rectangle { color: root.palette.window }

    header: Rectangle {
        color: "#f3f3f3"
        height: toolbarColumn.implicitHeight + 1
        ColumnLayout {
            id: toolbarColumn
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            spacing: 0
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 10
                Layout.rightMargin: 10
                Layout.topMargin: 4
                Layout.bottomMargin: 4
                spacing: 8
                Item { Layout.fillWidth: true }
                Text { text: root.tr("language"); font.pixelSize: root.auxPx; color: "#5a5a5a" }
                Basic.ComboBox {
                    id: languageCombo
                    objectName: "hyLanguageCombo"
                    Layout.preferredWidth: Math.max(136, implicitWidth)
                    model: [root.tr("autoLanguage"), "简体中文", "English"]
                    currentIndex: hyWorkbench.languageSource === "cli"
                        ? (hyWorkbench.language === "zh" ? 1 : 2)
                        : (hyWorkbench.languagePreference === "zh" ? 1 : (hyWorkbench.languagePreference === "en" ? 2 : 0))
                    font.pixelSize: root.bodyPx
                    onActivated: {
                        const before = currentIndex
                        hyWorkbench.setLanguagePreference(index === 1 ? "zh" : index === 2 ? "en" : "auto")
                        if (hyWorkbench.languageNotice.length > 0)
                            currentIndex = before
                    }
                }
                ActionButton { text: root.tr("help"); onClicked: helpDialog.open() }
                ActionButton { objectName: "hyLegacyButton"; text: root.tr("legacy"); onClicked: legacyDialog.open() }
            }
            Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: "#d0d0d0" }
            Basic.TabBar {
                id: desktopNavigation
                objectName: "hyDesktopNavigation"
                Layout.fillWidth: true
                background: Rectangle { color: "#eeeeee" }
                NavButton { objectName: "hyNavEnvironment"; text: root.tr("environment") }
                NavButton { objectName: "hyNavIntegration"; text: root.tr("integration") }
                NavButton { objectName: "hyNavConnection"; text: root.tr("connection") }
                NavButton { objectName: "hyNavDiagnostics"; text: root.tr("diagnostics") }
            }
        }
        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: "#bdbdbd" }
    }

    footer: Rectangle {
        color: "#eeeeee"
        height: statusRow.implicitHeight + 8
        Rectangle { anchors.top: parent.top; width: parent.width; height: 1; color: "#c9c9c9" }
        RowLayout {
            id: statusRow
            anchors.fill: parent
            anchors.margins: 4
            spacing: 8
            Text { text: root.tr("version"); font.pixelSize: root.auxPx; color: "#5a5a5a" }
            Item { Layout.fillWidth: true }
            Text {
                objectName: "hyLanguageNotice"
                visible: hyWorkbench.languageNotice.length > 0
                Layout.fillWidth: visible
                text: hyWorkbench.languageNotice
                font.pixelSize: root.auxPx
                color: "#9b4a25"
                elide: Text.ElideRight
            }
            Text {
                objectName: "hyLanguageSource"
                text: hyWorkbench.languageSource === "cli" ? root.tr("languageCli")
                    : (hyWorkbench.languageSource === "explicit" ? root.tr("languageExplicit") : root.tr("languageAuto"))
                font.pixelSize: root.auxPx
                color: "#5a5a5a"
            }
            Text { text: "© Huayan"; font.pixelSize: root.auxPx; color: "#5a5a5a" }
        }
    }

    NativeDialogs.FolderDialog {
        id: folderDialog
        objectName: "hyFolderDialog"
        property bool selectSdk: true
        title: selectSdk ? root.tr("sdkRoot") : root.tr("kitRoot")
        options: NativeDialogs.FolderDialog.ReadOnly
        onAccepted: hyWorkbench.selectDirectory(selectedFolder, selectSdk)
    }

    Dialog {
        id: helpDialog
        objectName: "hyHelpDialog"
        title: root.tr("help")
        anchors.centerIn: parent
        width: Math.min(560, root.width - 40)
        height: Math.min(root.height - 40, Math.max(220, implicitHeight))
        standardButtons: Dialog.Close
        contentItem: ScrollView {
            id: helpDialogScroll
            contentWidth: availableWidth
            contentHeight: helpDialogText.implicitHeight
            implicitHeight: contentHeight
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            Label {
                id: helpDialogText
                objectName: "hyDialogText"
                width: helpDialogScroll.availableWidth
                height: implicitHeight
                font.pixelSize: root.bodyPx
                text: root.tr("helpText")
                wrapMode: Text.WordWrap
            }
        }
    }

    Dialog {
        id: legacyDialog
        objectName: "hyLegacyDialog"
        title: root.tr("legacy")
        anchors.centerIn: parent
        width: Math.min(520, root.width - 40)
        height: Math.min(root.height - 40, Math.max(180, implicitHeight))
        standardButtons: Dialog.Yes | Dialog.No
        contentItem: ScrollView {
            id: legacyDialogScroll
            contentWidth: availableWidth
            contentHeight: legacyDialogText.implicitHeight
            implicitHeight: contentHeight
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            Label {
                id: legacyDialogText
                objectName: "hyDialogText"
                width: legacyDialogScroll.availableWidth
                height: implicitHeight
                font.pixelSize: root.bodyPx
                text: root.tr("legacyAsk")
                wrapMode: Text.WordWrap
            }
        }
        onAccepted: hyWorkbench.requestLegacySwitch()
    }

    Item {
        anchors.fill: parent

        StackLayout {
            id: pages
            anchors.fill: parent
            currentIndex: root.currentPage

            ScrollPage {
                id: environmentPage
                objectName: "hyEnvironmentPage"
                GridLayout {
                    Layout.fillWidth: true
                    columns: 3
                    rowSpacing: 8
                    columnSpacing: 12
                    BodyText { text: root.tr("sdkRoot") }
                    Basic.TextField {
                        id: sdkField
                        objectName: "hySdkRootField"
                        Accessible.name: root.tr("sdkRoot")
                        Layout.fillWidth: true
                        font.pixelSize: root.bodyPx
                        text: hyWorkbench.sdkRoot
                        onTextEdited: hyWorkbench.setSdkRoot(text)
                    }
                    ActionButton {
                        objectName: "hyBrowseSdk"
                        text: root.tr("browse")
                        Accessible.name: root.tr("browse") + " " + root.tr("sdkRoot")
                        onClicked: { folderDialog.selectSdk = true; folderDialog.open() }
                    }
                    BodyText { text: root.tr("kitRoot") }
                    Basic.TextField {
                        id: kitField
                        objectName: "hyKitRootField"
                        Accessible.name: root.tr("kitRoot")
                        Layout.fillWidth: true
                        font.pixelSize: root.bodyPx
                        text: hyWorkbench.kitRoot
                        onTextEdited: hyWorkbench.setKitRoot(text)
                    }
                    ActionButton {
                        objectName: "hyBrowseKit"
                        text: root.tr("browse")
                        Accessible.name: root.tr("browse") + " " + root.tr("kitRoot")
                        onClicked: { folderDialog.selectSdk = false; folderDialog.open() }
                    }
                    Item { }
                    ActionButton {
                        objectName: "hyInspectButton"
                        primary: true
                        Layout.alignment: Qt.AlignLeft
                        Layout.columnSpan: 2
                        text: root.tr("inspect")
                        enabled: sdkField.text.trim().length > 0 && kitField.text.trim().length > 0
                        onClicked: { hyWorkbench.setSdkRoot(sdkField.text); hyWorkbench.setKitRoot(kitField.text); hyWorkbench.inspectSelectedPaths() }
                    }
                }
                Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: "#c9c9c9" }
                SectionTitle { Layout.fillWidth: true; text: root.tr("checks") }
                BodyText {
                    objectName: "hyEnvironmentEmpty"
                    Layout.fillWidth: true
                    visible: hyWorkbench.checks.length === 0
                    text: root.tr("emptyChecks")
                }
                BodyText {
                    objectName: "hyEnvironmentSummary"
                    Layout.fillWidth: true
                    visible: hyWorkbench.checks.length > 0
                    text: hyWorkbench.inspectionSummary.label + " · " + hyWorkbench.inspectionSummary.reason
                }
                BodyText {
                    Layout.fillWidth: true
                    visible: hyWorkbench.checks.length > 0
                    text: root.tr("next") + ": " + hyWorkbench.inspectionSummary.nextStep
                }
                Repeater {
                    model: hyWorkbench.checks
                    Rectangle {
                        Layout.fillWidth: true
                        radius: 0
                        color: "transparent"
                        implicitHeight: checkColumn.implicitHeight + 12
                        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: "#d0d0d0" }
                        ColumnLayout {
                            id: checkColumn
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.margins: 8
                            spacing: 4
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8
                                Text { Layout.fillWidth: true; text: root.checkName(modelData.id); font.bold: true; font.pixelSize: root.bodyPx; color: "#252525"; wrapMode: Text.WordWrap }
                                Text { text: root.checkResultText(modelData.result); font.pixelSize: root.bodyPx; color: modelData.result === "FAIL_OBSERVED" ? "#9b4a25" : (modelData.result === "PASS_OBSERVED" ? "#21663e" : "#454545") }
                            }
                            BodyText { Layout.fillWidth: true; text: root.tr("source") + ": " + modelData.source; font.pixelSize: root.auxPx }
                            BodyText { Layout.fillWidth: true; text: root.tr("reason") + ": " + modelData.reason }
                            BodyText { Layout.fillWidth: true; text: root.tr("next") + ": " + modelData.nextStep }
                        }
                    }
                }
            }

            ScrollPage {
                id: integrationPage
                objectName: "hyIntegrationPage"
                Basic.TabBar {
                    id: routeTabs
                    objectName: "hyRouteTabs"
                    Layout.fillWidth: true
                    background: Rectangle { color: "#eeeeee" }
                    NavButton { objectName: "hyRouteTab_cpp"; text: root.shortRoute("cpp") }
                    NavButton { objectName: "hyRouteTab_qml"; text: root.shortRoute("qml") }
                    NavButton { objectName: "hyRouteTab_generic"; text: root.shortRoute("generic") }
                    NavButton { objectName: "hyRouteTab_qpa"; text: root.shortRoute("qpa") }
                }
                Rectangle {
                    objectName: "hyIntegrationStatus"
                    Layout.fillWidth: true
                    radius: 0
                    color: {
                        const status = hyWorkbench.inspectionSummary.status || ""
                        if (status === "MISMATCH" || status === "STATIC_MISSING") return "#fff2e8"
                        if (status === "UNKNOWN_SOURCE" || status === "QUALIFICATION_ONLY") return "#f4f0e8"
                        if (status === "STATIC_PASS") return "#e8f5ee"
                        return "#eef3f7"
                    }
                    border.color: "#c9c9c9"
                    implicitHeight: statusColumn.implicitHeight + 16
                    ColumnLayout {
                        id: statusColumn
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: 8
                        spacing: 4
                        Text { objectName: "hyIntegrationStatusText"; Layout.fillWidth: true; text: hyWorkbench.inspectionSummary.label + " · " + hyWorkbench.inspectionSummary.reason; font.pixelSize: root.bodyPx; font.bold: true; color: "#252525"; wrapMode: Text.WordWrap }
                        Text { objectName: "hyIntegrationStatusNext"; Layout.fillWidth: true; text: root.tr("next") + ": " + hyWorkbench.inspectionSummary.nextStep; font.pixelSize: root.auxPx; color: "#454545"; wrapMode: Text.WordWrap }
                    }
                }
                StackLayout {
                    id: routeStack
                    Layout.fillWidth: true
                    Layout.preferredHeight: [cppRoute.contentHeight, qmlRoute.contentHeight,
                                             genericRoute.contentHeight, qpaRoute.contentHeight][root.currentRoute]
                    Layout.minimumHeight: Layout.preferredHeight
                    currentIndex: root.currentRoute
                    onCurrentIndexChanged: integrationPage.contentY = 0
                    RoutePanel { id: cppRoute; objectName: "hyRoutePanel_cpp"; routeIndex: 0; visible: root.currentRoute === 0 }
                    RoutePanel { id: qmlRoute; objectName: "hyRoutePanel_qml"; routeIndex: 1; visible: root.currentRoute === 1 }
                    RoutePanel { id: genericRoute; objectName: "hyRoutePanel_generic"; routeIndex: 2; visible: root.currentRoute === 2 }
                    RoutePanel { id: qpaRoute; objectName: "hyRoutePanel_qpa"; routeIndex: 3; visible: root.currentRoute === 3 }
                }
            }

            ScrollPage {
                id: connectionPage
                objectName: "hyConnectionPage"
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    BodyText { text: root.tr("host") }
                    Basic.TextField {
                        id: hostField
                        objectName: "hyHostField"
                        Accessible.name: root.tr("host")
                        Layout.fillWidth: true
                        Layout.minimumWidth: 100
                        font.pixelSize: root.bodyPx
                        text: "127.0.0.1"
                        enabled: !hyWorkbench.connectionPending && !hyWorkbench.connected
                    }
                    BodyText { text: root.tr("port") }
                    Basic.TextField {
                        id: portField
                        objectName: "hyPortField"
                        Accessible.name: root.tr("port")
                        Layout.preferredWidth: 84
                        font.pixelSize: root.bodyPx
                        text: "5921"
                        validator: RegularExpressionValidator { regularExpression: /^[0-9]{1,5}$/ }
                        readonly property bool validPort: acceptableInput && Number(text) >= 1 && Number(text) <= 65535
                        inputMethodHints: Qt.ImhDigitsOnly
                        enabled: hostField.enabled
                    }
                }
                BodyText {
                    objectName: "hyPortHint"
                    Layout.fillWidth: true
                    visible: !portField.validPort
                    color: "#9b4a25"
                    text: root.tr("invalidPort")
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    ActionButton {
                        objectName: "hyConnectButton"
                        primary: true
                        text: root.tr("connect")
                        enabled: hostField.enabled && hostField.text.trim().length > 0 && portField.validPort
                        onClicked: hyWorkbench.connectHost(hostField.text, Number(portField.text))
                    }
                    ActionButton { objectName: "hyCancelButton"; text: root.tr("cancel"); enabled: hyWorkbench.connectionPending; onClicked: hyWorkbench.cancelConnection() }
                    ActionButton { objectName: "hyEndButton"; text: root.tr("end"); enabled: hyWorkbench.connected; onClicked: hyWorkbench.endSession() }
                    Item { Layout.fillWidth: true }
                }
                Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: "#c9c9c9" }
                GridLayout {
                    Layout.fillWidth: true
                    columns: 2
                    rowSpacing: 4
                    columnSpacing: 16
                    BodyText { text: root.tr("stage") + ": " + hyWorkbench.stageText; objectName: "hyStageText" }
                    BodyText { Layout.fillWidth: true; text: root.tr("failure") + ": " + hyWorkbench.failureText; objectName: "hyFailureText" }
                    BodyText { Layout.columnSpan: 2; Layout.fillWidth: true; text: root.tr("nextStep") + ": " + hyWorkbench.nextStep; objectName: "hyNextStepText" }
                    BodyText { objectName: "hyFrameSizeText"; Layout.columnSpan: 2; Layout.fillWidth: true; text: root.tr("frameSize") + ": " + (hyWorkbench.frameWidth > 0 && hyWorkbench.frameHeight > 0 ? hyWorkbench.frameWidth + " × " + hyWorkbench.frameHeight : "—") }
                    BodyText { Layout.columnSpan: 2; Layout.fillWidth: true; text: hyWorkbench.connectionState + " | " + root.tr("stats") + ": " + hyWorkbench.frames + " / " + hyWorkbench.bytes + " / " + hyWorkbench.fps.toFixed(1) + " / " + hyWorkbench.mbps.toFixed(2); objectName: "hyStatsText" }
                }
                RowLayout {
                    Layout.fillWidth: true
                    SectionTitle { text: root.tr("preview"); Layout.fillWidth: true }
                    ActionButton { objectName: "hySampleButton"; text: root.tr("sample"); enabled: hyWorkbench.connected && hyWorkbench.frameWidth > 0 && hyWorkbench.frameHeight > 0; onClicked: hyWorkbench.sampleFrame() }
                }
                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.max(160, Math.min(360, root.height * 0.38))
                    color: "#ffffff"
                    border.color: "#bdbdbd"
                    Image { anchors.fill: parent; anchors.margins: 4; fillMode: Image.PreserveAspectFit; source: hyWorkbench.sampleImage }
                    Text { anchors.centerIn: parent; visible: hyWorkbench.sampleImage.length === 0; text: root.tr("noSample"); color: "#666666"; font.pixelSize: root.bodyPx }
                }
                SectionTitle { Layout.fillWidth: true; text: root.tr("events") }
                Basic.TextArea { objectName: "hyEventsText"; Layout.fillWidth: true; Layout.preferredHeight: Math.max(100, contentHeight + topPadding + bottomPadding); readOnly: true; selectByMouse: true; font.pixelSize: root.bodyPx; text: hyWorkbench.eventsText; wrapMode: TextEdit.Wrap; background: Rectangle { color: "#ffffff"; border.color: "#c9c9c9" } }
            }

            ScrollPage {
                id: diagnosticsPage
                objectName: "hyDiagnosticsPage"
                SectionTitle { Layout.fillWidth: true; text: root.tr("diagnosticsPreview") }
                BodyText { Layout.fillWidth: true; text: root.tr("masked") }
                Basic.TextArea { objectName: "hyDiagnosticsText"; Layout.fillWidth: true; Layout.preferredHeight: Math.max(220, contentHeight + topPadding + bottomPadding); readOnly: true; selectByMouse: true; font.family: "Consolas"; font.pixelSize: root.codePx; text: hyWorkbench.diagnosticsJson; wrapMode: TextEdit.Wrap; background: Rectangle { color: "#ffffff"; border.color: "#c9c9c9" } }
                RowLayout { spacing: 8
                    ActionButton { objectName: "hyCopyDiagnostics"; text: root.tr("copyReport"); onClicked: hyWorkbench.copyDiagnostics() }
                    ActionButton { objectName: "hySaveDiagnostics"; text: root.tr("save"); onClicked: hyWorkbench.saveDiagnostics() }
                }
                SectionTitle { Layout.fillWidth: true; text: root.tr("sdkSummary") }
                Basic.TextArea { objectName: "hySdkSummaryText"; Layout.fillWidth: true; Layout.preferredHeight: Math.max(130, contentHeight + topPadding + bottomPadding); readOnly: true; selectByMouse: true; font.family: "Consolas"; font.pixelSize: root.codePx; text: hyWorkbench.sdkSummary; wrapMode: TextEdit.Wrap; background: Rectangle { color: "#ffffff"; border.color: "#c9c9c9" } }
            }
        }
    }
}
