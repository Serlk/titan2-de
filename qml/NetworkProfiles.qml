import QtQuick
import QtQuick.Layouts

ColumnLayout {
    id: root
    property var controller
    property string kind: "network"
    readonly property var service: Shell.devices
    readonly property var profiles: (service.data.network.profiles || []).filter(p => kind === "vpn" ? ["vpn", "wireguard"].includes(p.type) : kind === "mobile" ? ["gsm", "cdma"].includes(p.type) : !["vpn", "wireguard", "gsm", "cdma"].includes(p.type))
    spacing: 8
    SectionLabel { text: Theme.text("savedConnections"); detail: String(root.profiles.length); Layout.fillWidth: true }
    TypeText { visible: root.profiles.length === 0; text: Theme.text("noProfiles"); color: Theme.muted; Layout.fillWidth: true; wrapMode: Text.Wrap }
    Repeater {
        model: root.profiles
        delegate: SettingCard {
            required property var modelData
            Layout.fillWidth: true
            TypeText { text: modelData.name; font.bold: true; Layout.fillWidth: true }
            TypeText {
                text: modelData.type + " · " + Theme.text(modelData.active ? "netConnected" : "netDisconnected") + (modelData.active ? " / " + modelData.device : "")
                color: modelData.active ? Theme.accent : Theme.muted
                font.family: Theme.mono
                font.pixelSize: Theme.small
                Layout.fillWidth: true
            }
            RowLayout {
                Layout.fillWidth: true
                ControlButton {
                    Layout.fillWidth: true
                    text: Theme.text(modelData.active ? "disconnect" : "connect")
                    enabled: !service.busy
                    onClicked: service.perform(modelData.active ? "connectionDown" : root.kind === "mobile" ? "mobileUse" : "connectionUp", {id: modelData.uuid})
                }
                ControlButton {
                    text: Theme.text("credentials")
                    enabled: !service.busy && ["vpn", "802-11-wireless", "gsm"].includes(modelData.type)
                    onClicked: root.controller.ask("connectionUp", {id: modelData.uuid, secretKey: modelData.type === "vpn" ? "vpn.secrets.password" : modelData.type === "gsm" ? "gsm.password" : "802-11-wireless-security.psk"}, "credentials", "credentialsHint", [{key: "password", label: Theme.text("password"), secret: true}])
                }
                ControlButton {
                    text: "IP / DNS"
                    enabled: !service.busy
                    onClicked: service.inspectProfile(modelData.uuid)
                }
            }
            RowLayout {
                Layout.fillWidth: true
                ControlButton {
                    text: Theme.text("autoConnect") + " · " + Theme.text(modelData.autoconnect ? "on" : "off")
                    Layout.fillWidth: true
                    selected: modelData.autoconnect
                    enabled: !service.busy && !["vpn", "wireguard"].includes(modelData.type)
                    onClicked: service.perform("autoconnect", {id: modelData.uuid, enabled: !modelData.autoconnect})
                }
                ControlButton {
                    text: Theme.text("forget")
                    destructive: true
                    enabled: !service.busy
                    onClicked: root.controller.confirm("connectionDelete", {id: modelData.uuid}, "forget", "forgetConnectionHint")
                }
            }
        }
    }
}
