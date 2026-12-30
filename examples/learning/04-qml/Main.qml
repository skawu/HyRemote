import QtQuick
import QtQuick.Controls
import HyRemote

ApplicationWindow {
    id: window
    width: 600
    height: 270
    minimumWidth: 600
    minimumHeight: 270
    visible: true
    title: "HyRemote QML Basic"
    property bool zh: statusLanguage === "zh-CN"
    property bool startupFailed: false

    color: "#202733"
    property bool runtimeRemoteInput: acceptanceRemoteInput
    property bool acceptanceSawViewer: false
    property bool acceptancePolicyTransitionDone: false

    function tr(zhText, enText) { return zh ? zhText : enText }

    function serviceState(code) {
        switch (code) {
        case RemoteAccess.Stopped: return tr("已停止", "Stopped")
        case RemoteAccess.Starting: return tr("正在启动", "Starting")
        case RemoteAccess.Running: return tr("运行中", "Running")
        case RemoteAccess.Stopping: return tr("正在停止", "Stopping")
        case RemoteAccess.Faulted: return tr("故障", "Faulted")
        case RemoteAccess.Unavailable: return tr("暂不可用", "Unavailable")
        default: return tr("未知", "Unknown")
        }
    }

    function safeError(code, chinese) {
        // This GUI may be shared remotely. Never display diagnostic file paths or secret references.
        switch (code) {
        case RemoteAccess.NoError: return chinese ? "无" : "None"
        case RemoteAccess.InvalidConfiguration: return chinese ? "配置无效" : "Invalid configuration"
        case RemoteAccess.TargetAdapterUnavailable: return chinese ? "目标不可用" : "Target unavailable"
        case RemoteAccess.TransportUnavailable: return chinese ? "传输不可用" : "Transport unavailable"
        case RemoteAccess.RemoteInputUnavailable: return chinese ? "远程输入不可用" : "Remote input unavailable"
        case RemoteAccess.SecurityUnavailable: return chinese ? "安全配置不可用" : "Security unavailable"
        case RemoteAccess.StartFailed: return chinese ? "启动失败；请检查端口及配置" : "Start failed; check port and configuration"
        case RemoteAccess.RuntimeFailure: return chinese ? "运行故障" : "Runtime failure"
        case RemoteAccess.Cancelled: return chinese ? "已取消" : "Cancelled"
        default: return chinese ? "未知错误" : "Unknown error"
        }
    }

    function actualListener(available, address, port) {
        if (!available || address.length === 0 || port <= 0)
            return tr("未监听", "Not listening")
        const binding = (address.indexOf(":") >= 0 ? "[" + address + "]" : address) + ":" + port
        if (address === "0.0.0.0" || address === "::")
            return binding + tr("（仅绑定；连接使用宿主实际局域网地址）", " (bind only; use host LAN IP)")
        if (address === "127.0.0.1" || address === "::1")
            return binding + tr("（仅本机）", " (local only)")
        return binding + tr("（绑定地址；网络可达性未确认）", " (bind; reachability not verified)")
    }

    function publishVisibleStatus() {
        console.log("HOST_STATUS " + statusText.text.replace(/\n/g, " | "))
    }

    function applyAcceptancePolicyTransition() {
        if (acceptancePolicyTransitionDone || acceptancePolicyTransitionMs <= 0)
            return

        acceptancePolicyTransitionDone = true
        policyTransitionTimer.stop()
        remote.enabled = false
        console.log("POLICY_STOPPED")
        window.runtimeRemoteInput = true
        console.log("POLICY_INPUT " + remote.remoteInputEnabled)
        remote.enabled = true
        console.log("POLICY_RESTART_REQUESTED")
    }

    // Normal declarative use is target + enabled. The port/input bindings and acceptance transition
    // exist only so repository product-fit can exercise non-default policy and the documented
    // stop -> configure -> start lifecycle without introducing another runtime or private API.
    RemoteAccess {
        id: remote
        enabled: true
        target: window
        port: acceptancePort
        listenAddress: acceptanceLoopback ? "127.0.0.1" : "0.0.0.0"
        remoteInputEnabled: window.runtimeRemoteInput

        onStateChanged: {
            if (state === RemoteAccess.Running)
                console.log("READY " + port)
        }
        onConnectedClientCountChanged: {
            console.log("CLIENT_COUNT " + connectedClientCount)

            // In product-fit mode, transition immediately after the first viewer disconnect. This
            // removes an arbitrary hosted-runner race while still using only the public QML
            // connected-client diagnostic and stopped-runtime configuration contract. The timer
            // below remains a watchdog fallback in case that lifecycle evidence is never observed.
            if (acceptancePolicyTransitionMs > 0 && !window.acceptancePolicyTransitionDone) {
                if (connectedClientCount > 0) {
                    window.acceptanceSawViewer = true
                } else if (window.acceptanceSawViewer) {
                    window.applyAcceptancePolicyTransition()
                }
            }
        }
        onErrorChanged: {
            if (errorCode !== RemoteAccess.NoError)
                console.log("REMOTE_ERROR " + window.safeError(errorCode, false))
        }
    }

    Column {
        id: sceneContent
        anchors.fill: parent
        anchors.leftMargin: 20
        anchors.rightMargin: 20
        anchors.topMargin: 20
        anchors.bottomMargin: 8
        spacing: 12

        Row {
            spacing: 10
            height: 28

            Image {
                width: 28
                height: 28
                source: "qrc:/hyremote/branding/huayan-logo-single.png"
                fillMode: Image.PreserveAspectFit
                smooth: true
            }

            Label {
                anchors.verticalCenter: parent.verticalCenter
                text: window.tr("HyRemote · 声明式 QML 接入", "HyRemote · Declarative QML API")
                color: "#f2f4f8"
                font.pixelSize: 19
            }
        }

        Rectangle {
            width: 140
            height: 40
            radius: 3
            color: "#3977d5"

            Label {
                anchors.centerIn: parent
                text: window.tr("远程点击目标", "Remote click target")
                color: "white"
            }

            MouseArea {
                anchors.fill: parent
                onPressed: console.log("APP_POINTER x=" + mouseX + " y=" + mouseY)
                onClicked: {
                    console.log("APP_CLICKED")
                    editor.forceActiveFocus()
                }
            }
        }

        TextField {
            id: editor
            width: 320
            placeholderText: window.tr("远程键盘/文本目标（使用非敏感文本）", "Remote keyboard/text target")
            Keys.onPressed: event => console.log("APP_KEY key=" + event.key)
            onTextChanged: {
                if (text.length > 0)
                    console.log("APP_TEXT text=" + text)
            }
        }

        Rectangle {
            width: parent.width
            height: Math.max(94, statusText.implicitHeight + 12)
            radius: 5
            color: remote.errorCode !== RemoteAccess.NoError ? "#482d35" : "#293746"
            border.color: remote.errorCode !== RemoteAccess.NoError ? "#a76b77" : "#435569"
            Label {
                id: statusText
                objectName: "hostStatus"
                anchors.fill: parent
                anchors.margins: 6
                textFormat: Text.PlainText
                wrapMode: Text.WordWrap
                font.pixelSize: 13
                color: "#f2f4f8"
                text: window.tr("服务状态：", "Service state: ") + window.serviceState(remote.state)
                      + "\n" + window.tr("实际监听：", "Actual listener: ")
                      + window.actualListener(remote.hasEffectiveEndpoint, remote.effectiveListenAddress,
                                              remote.effectivePort)
                      + "\n" + window.tr("已连接查看器：", "Connected viewers: ")
                      + remote.connectedClientCount
                      + window.tr("（仅数量，非身份或授权）", " (count only, not identity or authorization)")
                      + "\n" + window.tr("远程输入请求：", "Remote input request: ")
                      + (window.runtimeRemoteInput ? window.tr("显式启用", "Enabled explicitly")
                                                  : window.tr("仅查看（默认）", "View-only (default)"))
                      + "\n" + window.tr("错误：", "Error: ") + window.safeError(remote.errorCode, window.zh)
                onTextChanged: window.publishVisibleStatus()
            }
        }
    }

    Component.onCompleted: {
        editor.forceActiveFocus()
        window.publishVisibleStatus()
        if (!remote.enabled && remote.errorCode !== RemoteAccess.NoError) {
            window.startupFailed = true
            console.log("START_FAILED " + window.safeError(remote.errorCode, false))
            // Keep the real local window visible for diagnosis. Bounded
            // validation still exits nonzero and never announces readiness.
            return
        }
        console.log("CLIENT_COUNT " + remote.connectedClientCount)
    }

    Timer {
        id: policyTransitionTimer
        interval: acceptancePolicyTransitionMs
        running: acceptancePolicyTransitionMs > 0 && !window.acceptancePolicyTransitionDone && !window.startupFailed
        repeat: false
        onTriggered: window.applyAcceptancePolicyTransition()
    }

    Timer {
        interval: acceptanceTimeoutMs
        running: acceptanceTimeoutMs > 0
        repeat: false
        onTriggered: {
            remote.enabled = false
            console.log("CLIENT_COUNT " + remote.connectedClientCount)
            console.log("STOPPED")
            Qt.exit(window.startupFailed ? 2 : 0)
        }
    }

    Timer {
        interval: 300
        running: acceptanceStatusImage.length > 0
        repeat: false
        onTriggered: sceneContent.grabToImage(function(result) {
            console.log("STATUS_IMAGE " + (result.saveToFile(acceptanceStatusImage) ? "PASS" : "FAIL"))
        })
    }
    onClosing: {
        if (window.startupFailed)
            Qt.exit(2)
    }
}
