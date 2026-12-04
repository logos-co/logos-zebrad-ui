import QtQuick

// Each button asks for zcash.node.configure on its click. tests/intents.mjs
// reads requester.status.
Rectangle {
    id: root
    objectName: "requester.root"
    color: "white"

    readonly property var backend: logos.module("node_configure_requester")
    property bool ready: false

    Connections {
        target: logos
        function onViewModuleReadyChanged(moduleName, isReady) {
            if (moduleName === "node_configure_requester") root.ready = isReady && root.backend !== null
        }
    }
    Component.onCompleted: root.ready = root.backend !== null && logos.isViewModuleReady("node_configure_requester")

    Column {
        anchors.centerIn: parent
        spacing: 8
        Text { objectName: "requester.status"; text: "Status: " + (root.ready ? root.backend.status : "connecting") }
        Rectangle {
            objectName: "requester.askMainnet"
            width: 200; height: 36
            color: "#ddd"
            Text { anchors.centerIn: parent; text: "Configure mainnet" }
            MouseArea { anchors.fill: parent; onClicked: root.backend.ask("mainnet") }
        }
        Rectangle {
            objectName: "requester.askUnknown"
            width: 200; height: 36
            color: "#ddd"
            Text { anchors.centerIn: parent; text: "Configure moonnet" }
            MouseArea { anchors.fill: parent; onClicked: root.backend.ask("moonnet") }
        }
    }
}
