import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The Wi-Fi hotspot (Shell.hotspot: NetworkManager over D-Bus): on and off with its state, the
// name, the password (shown: it is read off the screen), the band, a hidden network, and the
// VPN mode — the clients' traffic only through the VPN chosen; the hotspot stops if it drops.
FocusScope {
    id: root
    readonly property var hotspot: Shell.hotspot
    readonly property bool busy: ["vpn", "starting", "stopping"].includes(hotspot.state)
    property string band: hotspot.band
    property bool hiddenNet: hotspot.hidden
    property string vpn: hotspot.vpn
    property bool showPassword: false
    Component.onCompleted: hotspot.revealPassword()
    Connections {
        target: root.hotspot
        function onChanged() {
            if (!ssidField.activeFocus) ssidField.text = root.hotspot.ssid;
            if (!passwordField.activeFocus && !passwordField.edited) passwordField.text = root.hotspot.password;
        }
    }
    function stateText() {
        switch (hotspot.state) {
        case "vpn": return Theme.text("hotspotStateVpn").arg(hotspot.vpnName);
        case "starting": return Theme.text("hotspotStateStarting");
        case "stopping": return Theme.text("hotspotStateStopping");
        case "on": {
            let t = Theme.text("hotspotStateOn");
            if (hotspot.clients >= 0) t += " · " + Theme.text("hotspotClients").arg(hotspot.clients);
            if (hotspot.vpn.length) t += " · VPN " + hotspot.vpnName;
            return t;
        }
        default: return Theme.text(hotspot.available ? "hotspotStateOff" : "hotspotNoDevice");
        }
    }
    function save() {
        const values = {ssid: ssidField.text, band: root.band, hidden: root.hiddenNet, vpn: root.vpn};
        if (passwordField.edited && passwordField.text !== hotspot.password) values.password = passwordField.text;
        Theme.call("hotspot", "configure", [values], ok => { if (ok) passwordField.edited = false; });
    }
    readonly property bool dirty: ssidField.text !== hotspot.ssid || band !== hotspot.band || hiddenNet !== hotspot.hidden
                                  || vpn !== hotspot.vpn || (passwordField.edited && passwordField.text !== hotspot.password)

    ScrollView {
        id: scroll
        anchors.fill: parent
        contentWidth: availableWidth
        clip: true

        ColumnLayout {
            width: scroll.availableWidth
            spacing: 9

            // on / off and what it is doing
            ControlButton {
                objectName: "hotspot-power"
                text: Theme.text(root.hotspot.active || root.busy ? "hotspotTurnOff" : "hotspotTurnOn")
                selected: root.hotspot.active
                enabled: root.hotspot.available && root.hotspot.state !== "stopping"
                Layout.fillWidth: true
                onClicked: root.hotspot.setEnabled(!(root.hotspot.active || root.busy))
            }
            TypeText {
                objectName: "hotspot-state"
                text: root.stateText()
                color: root.hotspot.active ? Theme.accent : Theme.muted
                font.family: Theme.mono
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            TypeText {
                visible: root.hotspot.message.length > 0
                text: Theme.text(root.hotspot.message)
                color: Theme.danger
                font.pixelSize: Theme.small
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }

            SectionLabel { text: Theme.text("hotspotNetwork"); Layout.fillWidth: true }
            TypeText { text: Theme.text("hotspotName"); color: Theme.muted; font.pixelSize: Theme.small }
            SettingInput {
                id: ssidField
                objectName: "hotspot-ssid"
                text: root.hotspot.ssid
                placeholderText: "Field Signal"
                maximumLength: 32
                Layout.fillWidth: true
            }
            TypeText { text: Theme.text("password"); color: Theme.muted; font.pixelSize: Theme.small }
            RowLayout {
                Layout.fillWidth: true
                SettingInput {
                    id: passwordField
                    objectName: "hotspot-password"
                    property bool edited: false
                    text: root.hotspot.password
                    echoMode: root.showPassword ? TextInput.Normal : TextInput.Password
                    placeholderText: root.hotspot.configured ? Theme.text("hotspotPasswordKept") : Theme.text("hotspotPasswordNew")
                    maximumLength: 63
                    Layout.fillWidth: true
                    onTextEdited: edited = true
                }
                ControlButton {
                    text: Theme.text(root.showPassword ? "hotspotHide" : "hotspotShow")
                    selected: root.showPassword
                    onClicked: root.showPassword = !root.showPassword
                }
            }
            TypeText {
                visible: passwordField.edited && passwordField.text.length > 0 && passwordField.text.length < 8
                text: Theme.text("hotspotPasswordShort")
                color: Theme.danger; font.pixelSize: Theme.small
            }
            TypeText { text: Theme.text("hotspotBand"); color: Theme.muted; font.pixelSize: Theme.small }
            RowLayout {
                Layout.fillWidth: true
                Repeater {
                    model: [{id: "", key: "hotspotBandAuto"}, {id: "bg", key: "hotspotBand24"}, {id: "a", key: "hotspotBand5"}]
                    delegate: ControlButton {
                        required property var modelData
                        objectName: "hotspot-band-" + (modelData.id || "auto")
                        text: Theme.text(modelData.key)
                        selected: root.band === modelData.id
                        Layout.fillWidth: true
                        onClicked: root.band = modelData.id
                    }
                }
            }
            ControlButton {
                objectName: "hotspot-hidden"
                text: Theme.text("hotspotHidden")
                selected: root.hiddenNet
                Layout.fillWidth: true
                onClicked: root.hiddenNet = !root.hiddenNet
            }

            // the VPN mode
            SectionLabel { text: Theme.text("hotspotVpn"); Layout.fillWidth: true }
            TypeText {
                text: Theme.text("hotspotVpnHint")
                color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            ControlButton {
                objectName: "hotspot-vpn-none"
                text: Theme.text("hotspotVpnNone")
                selected: root.vpn === ""
                Layout.fillWidth: true
                onClicked: root.vpn = ""
            }
            Repeater {
                model: root.hotspot.vpns
                delegate: ControlButton {
                    required property var modelData
                    objectName: "hotspot-vpn-" + modelData.uuid
                    text: modelData.name + " · " + modelData.type + (modelData.active ? " · " + Theme.text("hotspotVpnUp") : "")
                    selected: root.vpn === modelData.uuid
                    Layout.fillWidth: true
                    onClicked: root.vpn = modelData.uuid
                }
            }
            TypeText {
                visible: root.hotspot.vpns.length === 0
                text: Theme.text("hotspotNoVpn")
                color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            ControlButton {
                visible: root.hotspot.vpns.length === 0
                text: Theme.text("vpnSettings")
                Layout.fillWidth: true
                onClicked: Shell.openSettingsSection("vpn")
            }
            TypeText {
                visible: root.vpn.length > 0 && root.vpn === root.hotspot.vpn && root.hotspot.vpnPartial
                text: Theme.text("hotspotVpnPartial")
                color: Theme.warning; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                Layout.fillWidth: true
            }

            ControlButton {
                objectName: "hotspot-save"
                text: Theme.text(root.hotspot.active ? "hotspotSaveRestart" : "save")
                enabled: root.dirty && ssidField.text.trim().length > 0
                         && (!passwordField.edited || passwordField.text.length === 0 || passwordField.text.length >= 8)
                Layout.fillWidth: true
                onClicked: root.save()
            }
            Item { Layout.preferredHeight: 12 }
        }
    }
}
