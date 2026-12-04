import QtQuick
import QtQuick.Layouts

import Logos.Theme
import Logos.Controls
import Logos.Layouts

Item {
    id: root
    objectName: "zebradRoot"

    readonly property var backend: (typeof logos !== "undefined" && logos) ? logos.module("zebrad_ui") : null
    readonly property bool ready: backend !== null

    function j(raw, fallback) { try { return raw ? JSON.parse(raw) : fallback } catch (e) { return fallback } }
    readonly property var networks: ready ? j(backend.networksJson, ["mainnet", "testnet"]) : ["mainnet", "testnet"]
    readonly property var st: ready ? j(backend.statusJson, ({})) : ({})
    readonly property bool cfgRead: ready && backend.configJson !== ""
    readonly property var cfg: cfgRead ? j(backend.configJson, ({})) : ({})
    readonly property string nodeState: ready ? backend.state : "unavailable"
    readonly property bool running: nodeState === "running"
    readonly property bool stopped: nodeState === "stopped" || nodeState === "failed" || nodeState === "unavailable"
    readonly property bool active: nodeState === "starting" || running

    // Zebra's gauges are -1 until it first sets them.
    function num(v) { var n = Number(v); return (v === undefined || v === null || v === "" || !isFinite(n)) ? -1 : n }
    readonly property real height_: num(st.height)
    readonly property real estimated: num(st.estimatedHeight)
    readonly property real finalized: num(st.finalizedHeight)
    readonly property int peers: num(st.peers)
    // The tip estimate runs on the clock, so a node at the tip reads a few blocks short of it.
    readonly property int tipSlack: 10
    // In the spike, 4 of 18 starts held only 2 peers for 45 s to 5 min, syncing at a crawl meanwhile.
    readonly property int minPeers: 3

    // Pure, so a test can drive states a live node will not hold on demand.
    function syncState(height, estimate, peerCount) {
        if (height >= 0 && estimate > 0 && estimate - height <= root.tipSlack)
            return peerCount > 0 ? "synced" : "nopeers"
        if (peerCount < root.minPeers) return "waiting"
        return "syncing"
    }
    // Regtest blocks carry 2011 timestamps, so the estimate runs millions ahead of a chain
    // that has no network to catch up with; the module reports it 100% synced.
    readonly property bool regtest: ready && backend.network === "regtest"
    readonly property string sync: !running ? "" : regtest ? "synced" : syncState(height_, estimated, peers)
    readonly property bool synced: sync === "synced"
    readonly property bool estimateKnown: height_ >= 0 && estimated > 0
    readonly property real progress: synced ? 1 : (estimateKnown ? Math.min(1, height_ / estimated) : 0)
    readonly property real percent: num(st.syncPercent) >= 0 ? num(st.syncPercent) : progress * 100

    function syncLabel(s) {
        if (s === "synced") return "Synced"
        if (s === "nopeers") return "No peers"
        if (s === "waiting") return "Waiting for peers"
        return s === "syncing" ? "Syncing" : ""
    }
    function stateColour(s) {
        if (s === "running") return Theme.palette.success
        if (s === "starting" || s === "stopping") return Theme.palette.info
        if (s === "failed" || s === "unavailable") return Theme.palette.error
        return Theme.palette.textTertiary
    }
    function fmtNum(n) { return n < 0 ? "—" : Number(n).toLocaleString(Qt.locale(), "f", 0) }
    function fmtUptime(s) {
        s = s || 0
        var h = Math.floor(s / 3600), m = Math.floor((s % 3600) / 60)
        return h > 0 ? (h + "h " + m + "m") : (m + "m " + (s % 60) + "s")
    }

    // ---- what the node opens to other programs ----
    // rpcExposed maps each listener to its address, "" while it is closed.
    readonly property var portNames: ({ lightwalletd: "lightwalletd gRPC", jsonRpc: "JSON-RPC",
                                        indexer: "indexer gRPC", health: "health endpoint" })
    readonly property var portNotes: ({ lightwalletd: ": no TLS and no authentication.",
                                        jsonRpc: ": no TLS; callers need the cookie in the cache directory." })
    readonly property var openPorts: {
        var e = active && st.rpcExposed ? st.rpcExposed : ({})
        var out = []
        for (const k in e)
            if (typeof e[k] === "string" && e[k] !== "") out.push({ key: k, name: portNames[k] || k, addr: e[k] })
        return out
    }
    readonly property bool exposed: openPorts.length > 0
    function exposedLine() {
        return root.exposed ? root.openPorts.map(function (p) { return p.name + " on " + p.addr }).join(" · ")
                            : "Nothing. The wallet reaches the node over Logos IPC."
    }
    function exposedNotice() {
        return root.openPorts.map(function (p) { return p.name + " on " + p.addr + (root.portNotes[p.key] || ".") }).join("\n")
               + "\nAny program on this computer can reach them, and so can web pages in a browser on this computer."
    }
    // Only a loopback address keeps a port on this computer.
    function loopback(a) {
        return /^(127\.\d{1,3}\.\d{1,3}\.\d{1,3}|\[::1\]|localhost)(:\d+)?$/.test(String(a || "").trim().toLowerCase())
    }
    function suggested(kind) {
        if (kind === "lightwalletd") return "127.0.0.1:9067"
        return root.ready && backend.network === "mainnet" ? "127.0.0.1:8232" : "127.0.0.1:18232"
    }

    // ---- the settings form ----
    // The form's copy of the two expose settings: a switch turns on only through its warning.
    property bool lwdOn: false
    property bool rpcOn: false
    property string confirmKind: ""

    function loadForm() {
        cacheDirField.text = cfg.cacheDir || ""
        listenField.text = cfg.listenAddr || ""
        peersField.text = cfg.peersetInitialTargetSize !== undefined ? String(cfg.peersetInitialTargetSize) : ""
        logFilterField.text = cfg.logFilter || ""
        minerField.text = cfg.minerAddress || ""
        lwdField.text = cfg.exposeLightwalletd || ""
        rpcField.text = cfg.exposeJsonRpc || ""
        root.lwdOn = !!cfg.exposeLightwalletd
        root.rpcOn = !!cfg.exposeJsonRpc
    }
    onCfgChanged: loadForm()

    readonly property bool formValid: cacheDirField.text.trim() !== "" && listenField.text.trim() !== ""
        && logFilterField.text.trim() !== "" && /^[1-9]\d*$/.test(peersField.text.trim())
        && (!root.lwdOn || lwdField.text.trim() !== "") && (!root.rpcOn || rpcField.text.trim() !== "")

    function saveForm() {
        var c = {
            cacheDir: cacheDirField.text.trim(), listenAddr: listenField.text.trim(),
            peersetInitialTargetSize: parseInt(peersField.text.trim(), 10), logFilter: logFilterField.text.trim(),
            exposeLightwalletd: root.lwdOn ? lwdField.text.trim() : "",
            exposeJsonRpc: root.rpcOn ? rpcField.text.trim() : ""
        }
        if (backend.network === "regtest") c.minerAddress = minerField.text.trim()
        backend.saveConfig(JSON.stringify(c))
    }

    // Turning a port off needs no warning; turning one on does.
    function toggleExpose(kind) {
        if (kind === "lightwalletd" && root.lwdOn) { root.lwdOn = false; return }
        if (kind === "jsonRpc" && root.rpcOn) { root.rpcOn = false; return }
        root.confirmKind = kind
        exposeDialog.open()
    }
    function confirmExpose() {
        if (root.confirmKind === "lightwalletd") {
            root.lwdOn = true
            if (lwdField.text.trim() === "") lwdField.text = root.suggested("lightwalletd")
        } else if (root.confirmKind === "jsonRpc") {
            root.rpcOn = true
            if (rpcField.text.trim() === "") rpcField.text = root.suggested("jsonRpc")
        }
        exposeDialog.close()
    }

    // The views' QML path, which zcash_wallet_ui still asks on, until 0.5.
    // Through intents_module, ZebradBackend::deliver answers instead.
    Connections {
        target: (typeof logos !== "undefined") ? logos : null
        ignoreUnknownSignals: true
        function onIntentRequested(requestId, intent, params, requesterName) {
            if (intent !== "zcash.node.configure") return
            var n = params && params.network ? String(params.network) : ""
            if (n !== "" && root.networks.indexOf(n) < 0) { logos.respond(requestId, false, ({}), "bad_request"); return }
            if (n !== "" && root.stopped) backend.selectNetwork(n)
            logos.respond(requestId, true, ({}), "")
        }
    }

    // The stats' labels share the widest one's width, so their values line up.
    readonly property real statLabelWidth: Math.ceil(finalizedLabel.implicitWidth)

    Rectangle { anchors.fill: parent; color: Theme.palette.background }

    LogosScrollView {
        anchors.fill: parent
        anchors.margins: Theme.pageMargin(root.width)

        ColumnLayout {
            width: root.width - 2 * Theme.pageMargin(root.width)
            spacing: Theme.spacing.large

            // The network goes under the title where the line is short of room.
            LogosItemLayout {
                id: header
                objectName: "zebradHeader"
                Layout.fillWidth: true
                minimumContentWidth: titleRow.implicitWidth

                RowLayout {
                    id: titleRow
                    // The badge's margin, not spacing: spacing would also go before the filler.
                    spacing: 0
                    LogosText {
                        objectName: "titleText"
                        Layout.fillWidth: true
                        Layout.maximumWidth: Math.ceil(implicitWidth)
                        wrapMode: Text.Wrap
                        text: "Zcash Zebra Node"
                        font.pixelSize: Theme.typography.panelTitleText
                        font.weight: Theme.typography.weightBold
                    }
                    LogosBadge {
                        objectName: "stateBadge"
                        Layout.leftMargin: Theme.spacing.medium
                        text: root.nodeState || "checking"
                        color: root.stateColour(root.nodeState)
                    }
                    // Lets the row take the line, or the layout spreads the spare room
                    // and the network lands mid-line instead of at the end.
                    Item { Layout.fillWidth: true }
                }

                meta: [
                    LogosText { text: "Network"; color: Theme.palette.textTertiary },
                    LogosComboBox {
                        objectName: "networkCombo"
                        model: root.networks
                        enabled: root.ready && root.stopped && !backend.busy
                        currentIndex: Math.max(0, root.networks.indexOf(root.ready ? backend.network : "testnet"))
                        onActivated: function(index) { backend.selectNetwork(root.networks[index]) }
                    }
                ]
            }

            LogosFrame {
                Layout.fillWidth: true
                backgroundColor: Theme.palette.surfaceRaised
                borderColor: Theme.palette.borderSecondary
                radius: Theme.spacing.radiusLarge
                padding: Theme.spacing.large

                contentItem: ColumnLayout {
                    spacing: Theme.spacing.medium

                    LogosItemLayout {
                        Layout.fillWidth: true
                        LogosText {
                            objectName: "heightText"
                            textFormat: Text.PlainText
                            wrapMode: Text.Wrap
                            font.weight: Theme.typography.weightBold
                            text: root.running ? "Height " + root.fmtNum(root.height_)
                                                 + (root.estimated > 0 && !root.regtest ? " / " + root.fmtNum(root.estimated) : "")
                                  : root.nodeState === "starting" ? "Starting…"
                                  : root.nodeState === "stopping" ? "Stopping…"
                                  : root.nodeState === "" ? "Checking…" : "Not running"
                        }
                        meta: [
                            LogosText {
                                objectName: "syncText"
                                Layout.fillWidth: true
                                visible: text !== ""
                                wrapMode: Text.Wrap
                                textFormat: Text.PlainText
                                color: root.sync === "waiting" || root.sync === "nopeers" ? Theme.palette.warning : Theme.palette.textTertiary
                                text: root.syncLabel(root.sync)
                                      + (root.running && !root.synced && root.estimateKnown && root.estimated - root.height_ > root.tipSlack
                                         ? " · " + root.fmtNum(root.estimated - root.height_) + " blocks behind" : "")
                            },
                            LogosText {
                                objectName: "syncPercent"
                                visible: root.running && root.estimateKnown && !root.synced
                                textFormat: Text.PlainText
                                text: (Math.floor(root.percent * 10) / 10) + "%"
                            }
                        ]
                    }

                    LogosProgressBar {
                        objectName: "syncBar"
                        Layout.fillWidth: true
                        value: root.progress
                        trackColor: Theme.palette.borderSecondary
                        indeterminate: root.nodeState === "starting" || (root.running && !root.estimateKnown)
                        fillColor: root.synced ? Theme.palette.success
                                   : (root.sync === "waiting" || root.sync === "nopeers") ? Theme.palette.warning : Theme.palette.info
                    }

                    LogosText {
                        objectName: "waitingText"
                        Layout.fillWidth: true
                        visible: root.sync === "waiting" || root.sync === "nopeers"
                        wrapMode: Text.Wrap
                        textFormat: Text.PlainText
                        color: Theme.palette.textSecondary
                        text: root.sync === "nopeers" ? "No peer connected, so no new block can arrive until Zebra finds one."
                              : (root.peers > 0 ? "Connected to " + root.peers + (root.peers === 1 ? " peer" : " peers")
                                                : "No peer connected yet")
                                + ". Zebra keeps looking for more"
                                + (root.num(root.st.uptimeSecs) < 600 ? "; after a start this has taken up to five minutes." : ".")
                    }

                    // Two label-value pairs a row, or one where that is all that fits.
                    LogosCardGrid {
                        Layout.fillWidth: true
                        // As wide as the card: past its own maximum it would centre itself.
                        maximumWidth: width
                        maximumColumns: 2
                        balanced: false
                        spacing: Theme.spacing.small

                        RowLayout {
                            spacing: Theme.spacing.medium
                            LogosText { Layout.preferredWidth: root.statLabelWidth; text: "Peers"; color: Theme.palette.textTertiary }
                            LogosText { objectName: "peersText"; Layout.fillWidth: true; wrapMode: Text.Wrap; textFormat: Text.PlainText; text: root.running ? root.fmtNum(root.peers) : "—" }
                        }
                        RowLayout {
                            spacing: Theme.spacing.medium
                            LogosText { Layout.preferredWidth: root.statLabelWidth; text: "Uptime"; color: Theme.palette.textTertiary }
                            LogosText { Layout.fillWidth: true; wrapMode: Text.Wrap; textFormat: Text.PlainText; text: root.running ? root.fmtUptime(root.st.uptimeSecs) : "—" }
                        }
                        RowLayout {
                            spacing: Theme.spacing.medium
                            LogosText { id: finalizedLabel; Layout.preferredWidth: root.statLabelWidth; text: "Finalized"; color: Theme.palette.textTertiary }
                            LogosText { objectName: "finalizedText"; Layout.fillWidth: true; wrapMode: Text.Wrap; textFormat: Text.PlainText; text: root.running ? root.fmtNum(root.finalized) : "—" }
                        }
                        RowLayout {
                            spacing: Theme.spacing.medium
                            LogosText { Layout.preferredWidth: root.statLabelWidth; text: "Version"; color: Theme.palette.textTertiary }
                            LogosText { objectName: "versionText"; Layout.fillWidth: true; wrapMode: Text.Wrap; textFormat: Text.PlainText; text: root.st.version || "—" }
                        }
                    }

                    // Values that can be long: the label above, the value the card's width.
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: Theme.spacing.tiny
                        LogosText { text: "Cache directory"; color: Theme.palette.textTertiary }
                        LogosText {
                            objectName: "cacheDirText"
                            Layout.fillWidth: true
                            textFormat: Text.PlainText
                            wrapMode: Text.WrapAnywhere
                            text: (root.active && root.st.cacheDir ? root.st.cacheDir : root.cfg.cacheDir) || "—"
                        }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: Theme.spacing.tiny
                        LogosText { text: "Open to other programs"; color: Theme.palette.textTertiary }
                        LogosText {
                            objectName: "exposedText"
                            Layout.fillWidth: true
                            textFormat: Text.PlainText
                            wrapMode: Text.Wrap
                            color: root.exposed ? Theme.palette.warning : Theme.palette.text
                            text: root.active ? root.exposedLine() : "—"
                        }
                    }

                    LogosNotice {
                        objectName: "exposedNotice"
                        Layout.fillWidth: true
                        severity: LogosNotice.Warning
                        shown: root.exposed
                        title: "Ports open to every program on this computer"
                        message: root.exposedNotice()
                    }

                    LogosText {
                        Layout.fillWidth: true
                        visible: root.running && root.num(root.st.chainAgeSecs) > 10
                        wrapMode: Text.Wrap
                        textFormat: Text.PlainText
                        color: Theme.palette.textTertiary
                        text: "Status sampled " + root.num(root.st.chainAgeSecs) + " s ago."
                    }

                    LogosText {
                        objectName: "errorText"
                        Layout.fillWidth: true
                        visible: text !== ""
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        color: Theme.palette.error
                        text: !root.ready ? "The node module is not available."
                              : root.nodeState === "unavailable" ? "zebrad_module is not answering."
                              : (backend.lastError || root.st.lastError || "")
                    }

                    // The buttons stack where they don't fit in a row.
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.spacing.medium
                        LogosButtonRow {
                            id: nodeButtons
                            objectName: "nodeButtons"
                            Layout.fillWidth: true
                            stackOnPhone: false
                            alignment: Qt.AlignLeft
                            leftActions: [
                                LogosButton {
                                    objectName: "startButton"
                                    text: "Start"
                                    enabled: root.ready && root.stopped && !backend.busy
                                    onClicked: backend.start()
                                },
                                LogosButton {
                                    objectName: "stopButton"
                                    text: "Stop"
                                    enabled: root.ready && root.active && !backend.busy
                                    onClicked: backend.stop()
                                }
                            ]
                        }
                        LogosSpinner { visible: root.ready && backend.busy; running: visible }
                    }
                }
            }

            LogosNotice {
                objectName: "mainnetNotice"
                Layout.fillWidth: true
                severity: LogosNotice.Warning
                shown: root.ready && backend.network === "mainnet" && root.stopped
                message: "A mainnet node keeps the whole chain, unpruned: about 300 GB in "
                    + (root.cfg.cacheDir || "its cache directory") + ". The first sync takes hours to days."
            }

            // The form keeps the page's side margins inside the card.
            LogosFrame {
                Layout.fillWidth: true
                backgroundColor: Theme.palette.surfaceRaised
                borderColor: Theme.palette.borderSecondary
                radius: Theme.spacing.radiusLarge
                topPadding: Theme.spacing.large
                bottomPadding: Theme.spacing.large
                leftPadding: 0
                rightPadding: 0

                contentItem: LogosFormLayout {
                    id: settingsForm
                    objectName: "settingsForm"
                    // As wide as the card, as the other cards' contents are.
                    maximumWidth: width
                    enabled: root.cfgRead && root.stopped && !backend.busy
                    leftActions: [ LogosButton { objectName: "revertButton"; text: "Revert"; onClicked: root.loadForm() } ]
                    rightActions: [ LogosButton { objectName: "saveButton"; text: "Save settings"; enabled: root.formValid; onClicked: root.saveForm() } ]

                    LogosText {
                        text: "Settings for " + (root.ready ? backend.network : "") + " (apply on the next start)"
                        wrapMode: Text.Wrap
                        font.weight: Theme.typography.weightBold
                    }
                    LogosFormField { label: "Cache directory"; LogosTextField { id: cacheDirField; objectName: "cacheDirField" } }
                    LogosFormField { label: "Listen address"; LogosTextField { id: listenField; objectName: "listenField"; placeholderText: "where other Zcash nodes reach this one" } }
                    LogosFormField { label: "Initial peers"; narrow: true; LogosTextField { id: peersField; objectName: "peersField"; placeholderText: "25" } }
                    LogosFormField { label: "Log filter"; narrow: true; LogosTextField { id: logFilterField; objectName: "logFilterField"; placeholderText: "info" } }
                    LogosFormField {
                        label: "Miner address"
                        visible: root.ready && backend.network === "regtest"
                        LogosTextField { id: minerField; objectName: "minerField" }
                    }

                    LogosText {
                        text: "Open to other programs on this computer"
                        wrapMode: Text.Wrap
                        font.weight: Theme.typography.weightBold
                    }
                    LogosText {
                        wrapMode: Text.Wrap
                        color: Theme.palette.textSecondary
                        text: "Off by default. The wallet does not need them: it reaches the node over Logos IPC. "
                            + "Turn one on only for another program on this computer that asks for it."
                    }

                    // A port's switch turns it on through its warning; the address is where it listens.
                    LogosFormField {
                        label: "lightwalletd gRPC"
                        ColumnLayout {
                            spacing: Theme.spacing.small
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: Theme.spacing.medium
                                LogosSwitch {
                                    objectName: "exposeLwdSwitch"
                                    Accessible.name: "Open lightwalletd gRPC to other programs"
                                    checkable: false
                                    checked: root.lwdOn
                                    onClicked: root.toggleExpose("lightwalletd")
                                }
                                LogosTextField { id: lwdField; objectName: "exposeLwdField"; Layout.fillWidth: true; enabled: root.lwdOn; placeholderText: root.suggested("lightwalletd") }
                            }
                            LogosText {
                                Layout.fillWidth: true
                                visible: root.lwdOn
                                wrapMode: Text.Wrap
                                color: Theme.palette.warning
                                text: "No TLS and no authentication: any program on this computer, or a web page in a browser here, "
                                      + "can read the chain and send transactions through it."
                                      + (lwdField.text.trim() !== "" && !root.loopback(lwdField.text) ? " This address is reachable from other computers too." : "")
                            }
                        }
                    }
                    LogosFormField {
                        label: "JSON-RPC"
                        ColumnLayout {
                            spacing: Theme.spacing.small
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: Theme.spacing.medium
                                LogosSwitch {
                                    objectName: "exposeRpcSwitch"
                                    Accessible.name: "Open JSON-RPC to other programs"
                                    checkable: false
                                    checked: root.rpcOn
                                    onClicked: root.toggleExpose("jsonRpc")
                                }
                                LogosTextField { id: rpcField; objectName: "exposeRpcField"; Layout.fillWidth: true; enabled: root.rpcOn; placeholderText: root.suggested("jsonRpc") }
                            }
                            LogosText {
                                Layout.fillWidth: true
                                visible: root.rpcOn
                                wrapMode: Text.Wrap
                                color: Theme.palette.warning
                                text: "No TLS. Callers need the cookie Zebra writes in the cache directory, but any program on this computer can reach the port, and so can web pages in a browser here."
                                      + (rpcField.text.trim() !== "" && !root.loopback(rpcField.text) ? " This address is reachable from other computers too." : "")
                            }
                        }
                    }
                }
            }

            LogosFrame {
                Layout.fillWidth: true
                backgroundColor: Theme.palette.surfaceRaised
                borderColor: Theme.palette.borderSecondary
                radius: Theme.spacing.radiusLarge
                padding: Theme.spacing.large

                contentItem: ColumnLayout {
                    spacing: Theme.spacing.small
                    LogosText { text: "Node log"; font.weight: Theme.typography.weightBold }
                    LogosText {
                        objectName: "logText"
                        Layout.fillWidth: true
                        textFormat: Text.PlainText
                        wrapMode: Text.WrapAnywhere
                        font.family: Theme.typography.mono
                        font.pixelSize: Theme.typography.secondaryText
                        color: Theme.palette.textTertiary
                        text: root.ready && backend.logText ? backend.logText : "No log yet."
                    }
                }
            }
        }
    }

    // Centred on a desktop, a sheet across the bottom of a phone-wide view.
    LogosWarningDialog {
        id: exposeDialog
        objectName: "exposeDialog"
        preferredWidth: 560
        title: root.confirmKind === "lightwalletd" ? "Open lightwalletd gRPC to other programs?" : "Open JSON-RPC to other programs?"
        message: root.confirmKind === "lightwalletd"
                 ? "This opens a TCP port with no TLS and no authentication. Anything that reaches it can read the chain and "
                   + "send transactions through your node: any program on this computer, and web pages open in a browser on "
                   + "this computer. The wallet does not need it."
                 : "This opens a TCP port with no TLS. Callers need the cookie Zebra writes in its cache directory, but any "
                   + "program on this computer can reach the port, and so can web pages open in a browser on this computer. "
                   + "The wallet does not need it."
        onClosed: root.confirmKind = ""
        leftActions: [ LogosButton { objectName: "exposeCancelButton"; text: "Cancel"; onClicked: exposeDialog.close() } ]
        rightActions: [ LogosButton { objectName: "exposeConfirmButton"; text: "Open the port"; onClicked: root.confirmExpose() } ]
    }
}
