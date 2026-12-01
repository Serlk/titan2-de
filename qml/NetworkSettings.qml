import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts

// Network and VPN, as nm-applet, GNOME's and Plasma's settings offer them: the state and the
// captive-portal login, Wi-Fi (saved networks connect at a tap; 802.1X with its own form; hidden,
// Enhanced Open), wired links, the saved profiles; a profile in full (what it has now, the
// password, autoconnect, metered, MAC, DNS over TLS, VPN with it, IPv4/IPv6, 802.1X); the proxy;
// VPN files and WireGuard by hand. Lists: Shell.devices; the rest: Shell.network.
FocusScope {
    id: root
    property var controller
    property string section: "network"
    readonly property var service: Shell.devices
    readonly property var net: Shell.network
    readonly property var state: service.data.network || ({})
    readonly property var profiles: state.profiles || []
    readonly property var vpns: profiles.filter(p => ["vpn", "wireguard"].includes(p.type))
    property string page: ""           // "" | details | proxy | enterprise | wireguard
    property string uuid: ""
    property var target: ({})         // the network the 802.1X form is for
    readonly property bool modalOpen: files.visible
    function closeDialogs() { if (files.visible) { files.close(); return true; } return false; }
    function back() {
        if (!page.length) return false;
        if (page === "details") net.close();
        page = "";
        net.clearMessage();
        return true;
    }
    function details(id) { uuid = id; net.clearMessage(); net.open(id); page = "details"; }
    // that target's action runs (Devices.pending: target → action)
    function working(key) { return !!key && service.pending[key] !== undefined; }
    function profileOn(device) { return profiles.find(p => p.active && p.device === device) || null; }
    function messageText(m) {
        if (!m || !m.length) return "";
        if (m.startsWith("networkInvalid:")) return Theme.text("networkInvalid").arg(m.slice(15));
        return Theme.text(m);
    }
    // a network tapped: connected — its profile; saved — connect it; 802.1X — its form; else a password
    function tapped(n) {
        if (n.active) { const p = profileOn(n.device); if (p) details(p.uuid); return; }
        if (n.saved && n.saved.length) { service.perform("connectionUp", {id: n.saved}); return; }   // (a wrong password: the card above asks again)
        const security = n.security || "";
        if (security.includes("802.1X")) { target = n; page = "enterprise"; return; }
        if (security.includes("WEP")) { controller.ask("networkAdvanced", {}, "advancedNetwork", "wepHint", []); return; }
        // a WPA2/WPA3 network takes WPA2 too: the one every driver can do (SAE is not everywhere)
        const mode = security.includes("OWE") ? "owe" : security.includes("WPA3") && !/WPA[12]/.test(security) ? "sae" : security.includes("WPA") ? "wpa-psk" : "open";
        const fields = [{key: "ssid", label: "SSID", value: n.ssid}];
        if (mode === "wpa-psk" || mode === "sae") fields.push({key: "password", label: Theme.text("password"), secret: true});
        fields.push({key: "remember", label: Theme.text("rememberNetwork"), kind: "toggle", value: true});
        controller.ask("wifiConnect", {device: n.device, security: mode, hidden: false}, "connectWifi", "wifiPasswordHint", fields);
    }
    function hidden() {
        const devices = (state.devices || []).filter(d => d.type === "wifi");
        if (!devices.length) return;
        controller.ask("wifiConnect", {device: devices[0].id, hidden: true}, "hiddenNetwork", "hiddenNetworkHint", [
            {key: "ssid", label: "SSID", value: ""},
            {key: "security", label: Theme.text("security"), kind: "choice", value: "wpa-psk", choices: [
                {label: "WPA / WPA2", value: "wpa-psk"}, {label: "WPA3", value: "sae"},
                {label: Theme.text("enhancedOpen"), value: "owe"}, {label: Theme.text("openNetwork"), value: "open"}]},
            {key: "password", label: Theme.text("password"), secret: true},
            {key: "remember", label: Theme.text("rememberNetwork"), kind: "toggle", value: true}
        ]);
    }
    Component.onCompleted: { net.refresh(); net.clearMessage(); }

    // the pieces of the forms below (their scope is their own: what they need is given)
    component Choice: RowLayout {
        id: choiceRow
        property var owner
        property string label
        property string key
        property var choices: []     // [{label, value}]
        Layout.fillWidth: true
        TypeText { text: choiceRow.label; Layout.fillWidth: true; wrapMode: Text.Wrap }
        SettingChoice {
            objectName: "choice-" + choiceRow.key
            Layout.preferredWidth: 190
            model: choiceRow.choices
            textRole: "label"; valueRole: "value"
            currentIndex: Math.max(0, choiceRow.choices.findIndex(c => c.value === choiceRow.owner.value(choiceRow.key)))
            onActivated: choiceRow.owner.edit(choiceRow.key, currentValue)
        }
    }
    component Field: ColumnLayout {
        id: fieldColumn
        property var owner
        property string label
        property string key
        property string placeholder
        spacing: 3
        Layout.fillWidth: true
        TypeText { text: fieldColumn.label; color: Theme.muted; font.pixelSize: Theme.small }
        SettingInput {
            objectName: "field-" + fieldColumn.key
            text: fieldColumn.owner.value(fieldColumn.key)
            placeholderText: fieldColumn.placeholder
            Layout.fillWidth: true
            onTextEdited: fieldColumn.owner.edit(fieldColumn.key, text)
        }
    }
    component PathField: RowLayout {
        id: pathRow
        property alias path: pathInput.text
        property string label
        property var chooser
        property var filters: [Theme.text("certificates") + " (*.pem *.crt *.cer *.der *.p12 *.pfx *.key)", Theme.text("allFiles") + " (*)"]
        Layout.fillWidth: true
        SettingInput { id: pathInput; placeholderText: pathRow.label; Layout.fillWidth: true }
        ControlButton { text: "…"; onClicked: pathRow.chooser(pathRow.filters, p => pathInput.text = p) }
    }
    component Line: ColumnLayout {
        property alias text: input.text
        property string label
        property string placeholder
        property bool secret: false
        spacing: 3
        Layout.fillWidth: true
        TypeText { text: parent.label; color: Theme.muted; font.pixelSize: Theme.small }
        SettingInput {
            id: input
            placeholderText: parent.placeholder
            echoMode: parent.secret ? TextInput.Password : TextInput.Normal
            inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText | (parent.secret ? Qt.ImhSensitiveData : 0)
            Layout.fillWidth: true
        }
    }

    ScrollView {
        id: scroll
        objectName: "networkScroll"
        anchors.fill: parent
        contentWidth: availableWidth
        clip: true
        Loader {
            width: scroll.availableWidth
            sourceComponent: root.page === "details" ? detailsPage : root.page === "proxy" ? proxyPage
                           : root.page === "enterprise" ? enterprisePage : root.page === "wireguard" ? wireguardPage
                           : root.section === "vpn" ? vpnPage : networkPage
        }
    }

    FileDialog {
        id: files
        property var pick: null       // function(path)
        title: Theme.text("chooseFile")
        onAccepted: if (pick) pick(decodeURIComponent(selectedFile.toString().replace(/^file:\/\//, "")))
    }
    function choose(filters, done) { files.nameFilters = filters; files.pick = done; files.open(); }

    // ------------------------------------------------------------------ the list
    Component {
        id: networkPage
        ColumnLayout {
            spacing: 10
            // the state: online, limited, a login page; networking itself
            SettingCard {
                Layout.fillWidth: true
                RowLayout {
                    Layout.fillWidth: true
                    TypeText {
                        objectName: "networkState"
                        text: Theme.text("connectivity_" + (root.state.connectivity || "unknown"))
                        color: root.state.connectivity === "full" ? Theme.accent : root.state.connectivity === "portal" ? Theme.warning : Theme.muted
                        font.family: Theme.mono; wrapMode: Text.Wrap; Layout.fillWidth: true
                    }
                    ControlButton {
                        objectName: "networkingPower"
                        text: Theme.text(root.net.state.networking === false ? "off" : "on")
                        selected: root.net.state.networking !== false
                        enabled: !root.net.busy
                        onClicked: root.net.setNetworking(root.net.state.networking === false)
                    }
                }
                ControlButton {
                    objectName: "portalLogin"
                    visible: root.state.connectivity === "portal"
                    text: Theme.text("portalLogin")
                    selected: true
                    Layout.fillWidth: true
                    onClicked: Qt.openUrlExternally(root.net.state.portalUrl || "http://nmcheck.gnome.org/check_network_status.txt")
                }
                ControlButton {
                    visible: root.net.state.checkAvailable === true
                    text: Theme.text("connectivityCheck")
                    selected: root.net.state.checkEnabled === true
                    enabled: !root.net.busy
                    Layout.fillWidth: true
                    onClicked: root.net.setConnectivityCheck(!(root.net.state.checkEnabled === true))
                }
            }
            // a saved network whose password no longer works: enter it again (NetworkManager keeps it)
            SettingCard {
                id: passwordCard
                readonly property var failed: root.service.failure || ({})
                // an 802.1X network asks for its account's password, a WPA one for its key
                readonly property bool enterprise: (root.state.networks || []).some(n => n.saved === failed.id && (n.security || "").includes("802.1X"))
                readonly property var failedProfile: root.profiles.find(p => p.uuid === failed.id && p.type === "802-11-wireless") || null
                visible: failed.message === "networkWrongPassword" && failed.action === "connectionUp" && failedProfile !== null
                Layout.fillWidth: true
                TypeText { text: Theme.text("networkWrongPasswordSaved") + (passwordCard.failedProfile ? ": " + passwordCard.failedProfile.name : ""); color: Theme.danger; wrapMode: Text.Wrap; Layout.fillWidth: true }
                ControlButton {
                    objectName: "networkEnterPassword"
                    text: Theme.text("networkEnterPassword"); selected: true; Layout.fillWidth: true
                    onClicked: root.controller.ask("connectionUp", {id: passwordCard.failed.id, secretKey: passwordCard.enterprise ? "802-1x.password" : "802-11-wireless-security.psk"}, "connectWifi", "wifiPasswordHint",
                                                   [{key: "password", label: Theme.text("password"), secret: true}])
                }
            }
            // Wi-Fi
            SettingCard {
                Layout.fillWidth: true
                RowLayout {
                    Layout.fillWidth: true
                    Glyph { name: "wifi"; color: Theme.accent }
                    TypeText { text: "Wi-Fi"; Layout.fillWidth: true; font.bold: true }
                    ControlButton {
                        objectName: "wifiPower"
                        working: root.working("wifiPower")
                        text: Theme.text(root.state.wifiEnabled === true ? "on" : "off")
                        selected: root.state.wifiEnabled === true
                        enabled: root.state.available === true && root.state.wifiHardware === true
                        onClicked: root.service.perform("wifiPower", {enabled: !root.state.wifiEnabled === true})
                    }
                }
                TypeText {
                    text: Theme.text(root.state.wifiHardware ? "wifiHint" : "wifiHardwareUnavailable")
                    color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true
                }
                RowLayout {
                    Layout.fillWidth: true
                    ControlButton { text: Theme.text("scan"); Layout.fillWidth: true; working: root.working("scanWifi"); enabled: root.state.wifiEnabled === true; onClicked: root.service.perform("scanWifi") }
                    ControlButton { text: Theme.text("hiddenNetwork"); Layout.fillWidth: true; enabled: root.state.wifiEnabled === true; onClicked: root.hidden() }
                }
            }
            TapGuard { id: wifiGuard }
            Repeater {
                model: root.state.wifiEnabled === true ? (root.state.networks || []) : []
                onModelChanged: wifiGuard.note(model, n => n.device + "/" + n.bssid)
                delegate: ControlButton {
                    required property var modelData
                    required property int index
                    objectName: "wifi-" + modelData.ssid
                    working: root.working(modelData.saved) || root.working(modelData.device) && !modelData.active
                    Layout.fillWidth: true
                    implicitHeight: 56
                    selected: modelData.active
                    // signal, name, lock, band, saved
                    text: "▂▄▆█".slice(0, Math.max(1, Math.ceil(modelData.signal / 25))) + "  " + modelData.ssid
                          + (modelData.security ? "  🔒" : "") + (modelData.band ? " · " + modelData.band + " " + Theme.text("ghz") : "")
                          + (modelData.active ? " · " + Theme.text("netConnected") : modelData.saved ? " · " + Theme.text("networkSavedTag") : "")
                    onClicked: if (wifiGuard.settled(index)) root.tapped(modelData)
                    onPressAndHold: if (modelData.saved && wifiGuard.settled(index)) root.details(modelData.saved)
                }
            }
            TypeText {
                visible: root.state.wifiEnabled === true && !(root.state.networks || []).length
                text: Theme.text("noNetworks"); color: Theme.muted; wrapMode: Text.Wrap; Layout.fillWidth: true
            }
            TypeText {
                visible: (root.state.networks || []).some(n => n.saved)
                text: Theme.text("networkHoldHint"); color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true
            }
            ControlButton { text: Theme.text("hotspot"); Layout.fillWidth: true; onClicked: Shell.openSettingsSection("hotspot") }
            // wired links
            Repeater {
                model: (root.state.devices || []).filter(d => d.type === "ethernet")
                delegate: SettingCard {
                    required property var modelData
                    Layout.fillWidth: true
                    TypeText { text: Theme.text("wired") + " · " + modelData.id; font.bold: true; Layout.fillWidth: true }
                    TypeText {
                        text: Theme.text(modelData.state === "connected" ? "netConnected" : modelData.state === "unavailable" ? "cableUnplugged" : "netDisconnected")
                              + (modelData.connection && modelData.connection !== "--" ? " · " + modelData.connection : "")
                        color: modelData.state === "connected" ? Theme.accent : Theme.muted; font.pixelSize: Theme.small; Layout.fillWidth: true
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        ControlButton {
                            text: Theme.text(modelData.state === "connected" ? "disconnect" : "connect")
                            working: root.working(modelData.id)
                            enabled: modelData.state !== "unavailable"
                            Layout.fillWidth: true
                            onClicked: root.service.perform(modelData.state === "connected" ? "deviceDisconnect" : "deviceConnect", {device: modelData.id})
                        }
                        ControlButton {
                            text: Theme.text("networkDetails")
                            enabled: root.profileOn(modelData.id) !== null
                            onClicked: root.details(root.profileOn(modelData.id).uuid)
                        }
                    }
                }
            }
            // every saved profile but VPN and mobile (their own sections)
            SectionLabel {
                text: Theme.text("savedConnections")
                detail: String(root.profiles.filter(p => !["vpn", "wireguard", "gsm", "cdma", "loopback", "bridge"].includes(p.type)).length)
                Layout.fillWidth: true
            }
            Repeater {
                model: root.profiles.filter(p => !["vpn", "wireguard", "gsm", "cdma", "loopback", "bridge"].includes(p.type))
                delegate: ControlButton {
                    required property var modelData
                    objectName: "profile-" + modelData.uuid
                    working: root.working(modelData.uuid)
                    Layout.fillWidth: true
                    text: modelData.name + " · " + Theme.text("type_" + modelData.type) + (modelData.active ? " · " + Theme.text("netConnected") : "")
                    selected: modelData.active
                    onClicked: root.details(modelData.uuid)
                }
            }
            ControlButton { objectName: "proxyOpen"; text: Theme.text("proxy"); Layout.fillWidth: true; onClicked: { root.net.refresh(); root.page = "proxy"; } }
            ControlButton { text: "VPN"; Layout.fillWidth: true; onClicked: Shell.openSettingsSection("vpn") }
            ControlButton { text: Theme.text("advancedNetwork"); Layout.fillWidth: true; visible: root.state.advancedAvailable === true; onClicked: root.service.perform("networkAdvanced") }
            TypeText { visible: root.net.message.length > 0; text: root.messageText(root.net.message); color: Theme.accent; wrapMode: Text.Wrap; Layout.fillWidth: true }
        }
    }

    // ------------------------------------------------------------------ VPN
    Component {
        id: vpnPage
        ColumnLayout {
            spacing: 10
            TypeText { text: Theme.text("vpnImportHint"); wrapMode: Text.Wrap; color: Theme.muted; font.pixelSize: Theme.small; Layout.fillWidth: true }
            RowLayout {
                Layout.fillWidth: true
                ControlButton {
                    text: Theme.text("vpnImportWireGuard"); Layout.fillWidth: true; enabled: root.state.available === true
                    onClicked: root.choose(["WireGuard (*.conf)", Theme.text("allFiles") + " (*)"], path =>
                        root.controller.ask("vpnImport", {type: "wireguard", file: path}, "vpnImport", "vpnImportConfirm", []))
                }
                ControlButton {
                    text: Theme.text("vpnImportOpenVpn"); Layout.fillWidth: true; enabled: root.state.available === true
                    onClicked: root.choose(["OpenVPN (*.ovpn)", Theme.text("allFiles") + " (*)"], path =>
                        root.controller.ask("vpnImport", {type: "openvpn", file: path}, "vpnImport", "vpnImportConfirm", []))
                }
            }
            ControlButton { objectName: "wireguardAdd"; text: Theme.text("wireguardAdd"); Layout.fillWidth: true; onClicked: { root.net.clearMessage(); root.page = "wireguard"; } }
            SectionLabel { text: "VPN"; detail: String(root.vpns.length); Layout.fillWidth: true }
            TypeText { visible: !root.vpns.length; text: Theme.text("noProfiles"); color: Theme.muted; Layout.fillWidth: true; wrapMode: Text.Wrap }
            Repeater {
                model: root.vpns
                delegate: SettingCard {
                    required property var modelData
                    Layout.fillWidth: true
                    TypeText { text: modelData.name; font.bold: true; Layout.fillWidth: true }
                    TypeText {
                        text: Theme.text("type_" + modelData.type) + " · " + Theme.text(modelData.active ? "netConnected" : "netDisconnected")
                        color: modelData.active ? Theme.accent : Theme.muted; font.family: Theme.mono; font.pixelSize: Theme.small; Layout.fillWidth: true
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        ControlButton {
                            Layout.fillWidth: true
                            text: Theme.text(modelData.active ? "disconnect" : "connect")
                            working: root.working(modelData.uuid)
                            onClicked: root.service.perform(modelData.active ? "connectionDown" : "connectionUp", {id: modelData.uuid})
                        }
                        ControlButton { text: Theme.text("networkDetails"); onClicked: root.details(modelData.uuid) }
                    }
                }
            }
            ControlButton { text: Theme.text("advancedNetwork"); Layout.fillWidth: true; visible: root.state.advancedAvailable === true; onClicked: root.service.perform("networkAdvanced") }
            TypeText { visible: root.net.message.length > 0; text: root.messageText(root.net.message); color: Theme.accent; wrapMode: Text.Wrap; Layout.fillWidth: true }
        }
    }

    // ------------------------------------------------------------------ a profile in full
    Component {
        id: detailsPage
        ColumnLayout {
            id: profile
            spacing: 9
            readonly property var p: root.net.profile || ({})
            readonly property var s: p.settings || ({})
            readonly property var d: p.device || ({})
            readonly property string type: s["connection.type"] || ""
            readonly property bool wifi: type === "802-11-wireless"
            readonly property bool wired: type === "802-3-ethernet"
            readonly property bool vpn: type === "vpn" || type === "wireguard"
            readonly property bool enterprise: (s["802-1x.eap"] || "").length > 0
            readonly property string mgmt: s["802-11-wireless-security.key-mgmt"] || ""
            readonly property var live: (root.state.networks || []).find(n => n.active && n.device === s["GENERAL.DEVICES"]) || null
            // connected or not: the live list's word (Devices), not the moment the page opened;
            // a change of it reads the profile again (addresses, device)
            readonly property bool active: ((root.profiles.find(x => x.uuid === root.uuid) || {}).active) === true
            onActiveChanged: root.net.open(root.uuid)
            property var edits: ({})
            // nmcli writes some values with their meaning: "-1 (default)", "2 (yes)"
            function value(key) {
                if (edits[key] !== undefined) return edits[key];
                const v = String(s[key] === undefined ? "" : s[key]);
                const m = v.match(/^(-?\d+) \(([a-z-]+)\)$/);
                return key === "connection.dns-over-tls" && m ? m[2] : key === "ipv6.ip6-privacy" && m ? m[1] : v;
            }
            function edit(key, v) { const copy = Object.assign({}, edits); copy[key] = v; edits = copy; }
            readonly property bool dirty: Object.keys(edits).length > 0
            // the edits stay until the shell says they are saved (a wrong value names its key and
            // keeps what was typed)
            property bool saving: false
            function save() { saving = true; root.net.clearMessage(); root.net.set(root.uuid, edits); }
            Connections {
                target: root.net
                function onChanged() {
                    if (!profile.saving || root.net.busy || !root.net.message.length) return;
                    profile.saving = false;
                    if (root.net.message === "networkSaved") profile.edits = ({});
                }
            }
            function row(label, v) { return v && String(v).length ? label + ": " + v : ""; }

            TypeText { text: profile.s["connection.id"] || "…"; font.bold: true; font.pixelSize: Theme.title; wrapMode: Text.Wrap; Layout.fillWidth: true }
            TypeText {
                text: Theme.text("type_" + profile.type) + " · " + Theme.text(profile.active ? "netConnected" : "netDisconnected")
                      + (profile.active ? " / " + profile.s["GENERAL.DEVICES"] : "")
                color: profile.active ? Theme.accent : Theme.muted; font.family: Theme.mono; font.pixelSize: Theme.small; Layout.fillWidth: true
            }
            // what it has now
            TypeText {
                objectName: "networkLive"
                visible: profile.active === true
                text: [profile.row("IPv4", (profile.s["IP4.ADDRESS"] || []).join(", ")),
                       profile.row(Theme.text("gateway"), profile.s["IP4.GATEWAY"]),
                       profile.row("DNS", (profile.s["IP4.DNS"] || []).concat(profile.s["IP6.DNS"] || []).join(", ")),
                       profile.row("IPv6", (profile.s["IP6.ADDRESS"] || []).join(", ")),
                       profile.row("MAC", profile.d["GENERAL.HWADDR"]),
                       profile.row(Theme.text("linkSpeed"), profile.live ? profile.live.rate : profile.d["CAPABILITIES.SPEED"]),
                       profile.live ? profile.row(Theme.text("frequency"), profile.live.frequency + " MHz · " + Theme.text("channel") + " " + profile.live.channel) : "",
                       profile.live ? profile.row(Theme.text("signal"), profile.live.signal + "%") : "",
                       profile.live ? profile.row(Theme.text("security"), profile.live.security || Theme.text("openNetwork")) : ""
                      ].filter(l => l.length).join("\n")
                font.family: Theme.mono; font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true
            }
            RowLayout {
                Layout.fillWidth: true
                ControlButton {
                    Layout.fillWidth: true
                    text: Theme.text(profile.active ? "disconnect" : "connect")
                    working: root.working(root.uuid)
                    onClicked: root.service.perform(profile.active ? "connectionDown" : "connectionUp", {id: root.uuid})
                }
                ControlButton {
                    objectName: "networkForget"
                    text: Theme.text("forget"); destructive: true
                    onClicked: { root.controller.confirm("connectionDelete", {id: root.uuid}, "forget", "forgetConnectionHint"); root.back(); }
                }
            }
            // the password: shown on request, changed
            ColumnLayout {
                visible: profile.wifi && profile.mgmt.length > 0 && profile.mgmt !== "owe"
                Layout.fillWidth: true
                SectionLabel { text: Theme.text("password"); Layout.fillWidth: true }
                RowLayout {
                    Layout.fillWidth: true
                    TypeText { objectName: "networkSecret"; text: root.net.secret.length ? root.net.secret : "••••••••"; font.family: Theme.mono; Layout.fillWidth: true }
                    ControlButton { objectName: "networkReveal"; text: Theme.text("hotspotShow"); onClicked: root.net.revealSecret(root.uuid) }
                }
                RowLayout {
                    Layout.fillWidth: true
                    SettingInput { id: newSecret; echoMode: TextInput.Password; placeholderText: Theme.text("newPassword"); Layout.fillWidth: true; inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText }
                    ControlButton { text: Theme.text("save"); enabled: newSecret.text.length > 0 && !root.net.busy; onClicked: { root.net.changeSecret(root.uuid, newSecret.text); newSecret.text = ""; } }
                }
            }
            // general
            SectionLabel { text: Theme.text("networkGeneral"); Layout.fillWidth: true }
            TypeText { text: Theme.text("networkName"); color: Theme.muted; font.pixelSize: Theme.small }
            SettingInput { objectName: "profileName"; text: profile.value("connection.id"); Layout.fillWidth: true; onTextEdited: profile.edit("connection.id", text) }
            GridLayout {
                columns: 2
                columnSpacing: 8
                rowSpacing: 6
                Layout.fillWidth: true
                ControlButton {
                    objectName: "profileAutoconnect"
                    text: Theme.text("autoConnect")
                    selected: profile.value("connection.autoconnect") === "yes" || profile.value("connection.autoconnect") === true
                    Layout.fillWidth: true
                    onClicked: profile.edit("connection.autoconnect", !selected)
                }
                ControlButton {
                    visible: !profile.vpn
                    text: Theme.text("networkAllUsers")
                    selected: !String(profile.value("connection.permissions")).startsWith("user:") && profile.value("connection.permissions") !== "me"
                    Layout.fillWidth: true
                    onClicked: profile.edit("connection.permissions", selected ? "me" : "all")
                }
            }
            Choice {
                owner: profile
                visible: !profile.vpn
                label: Theme.text("metered"); key: "connection.metered"
                choices: [{label: Theme.text("meteredAuto"), value: "unknown"}, {label: Theme.text("yes"), value: "yes"}, {label: Theme.text("no"), value: "no"}]
            }
            TypeText { visible: !profile.vpn; text: Theme.text("meteredHint"); color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true }
            Choice {
                owner: profile
                visible: profile.wifi || profile.wired
                label: Theme.text("macAddress"); key: profile.wifi ? "802-11-wireless.cloned-mac-address" : "802-3-ethernet.cloned-mac-address"
                choices: [{label: Theme.text("macDefault"), value: ""}, {label: Theme.text("macPermanent"), value: "permanent"},
                          {label: Theme.text("macRandom"), value: "random"}, {label: Theme.text("macStable"), value: "stable"},
                          {label: Theme.text("macPreserve"), value: "preserve"}]
            }
            Choice {
                owner: profile
                visible: !profile.vpn
                label: Theme.text("dnsOverTls"); key: "connection.dns-over-tls"
                choices: [{label: Theme.text("macDefault"), value: "default"}, {label: Theme.text("no"), value: "no"},
                          {label: Theme.text("dotOpportunistic"), value: "opportunistic"}, {label: Theme.text("yes"), value: "yes"}]
            }
            Choice {
                owner: profile
                visible: !profile.vpn && root.vpns.length > 0
                label: Theme.text("vpnWith"); key: "connection.secondaries"
                choices: [{label: Theme.text("none"), value: ""}].concat(root.vpns.map(v => ({label: v.name, value: v.uuid})))
            }
            Field { owner: profile; visible: !profile.vpn; label: Theme.text("autoconnectPriority"); key: "connection.autoconnect-priority"; placeholder: "0" }
            // Wi-Fi
            ColumnLayout {
                visible: profile.wifi
                Layout.fillWidth: true
                spacing: 6
                SectionLabel { text: "Wi-Fi"; Layout.fillWidth: true }
                ControlButton {
                    text: Theme.text("hiddenNetwork")
                    selected: profile.value("802-11-wireless.hidden") === "yes" || profile.value("802-11-wireless.hidden") === true
                    Layout.fillWidth: true
                    onClicked: profile.edit("802-11-wireless.hidden", !selected)
                }
                Choice {
                    owner: profile
                    label: Theme.text("wifiBand"); key: "802-11-wireless.band"
                    choices: [{label: Theme.text("hotspotBandAuto"), value: ""}, {label: "5 " + Theme.text("ghz"), value: "a"}, {label: "2.4 " + Theme.text("ghz"), value: "bg"}]
                }
                Field { owner: profile; label: Theme.text("bssidLock"); key: "802-11-wireless.bssid"; placeholder: "AA:BB:CC:DD:EE:FF" }
            }
            Field { owner: profile; visible: profile.wired; label: "MTU"; key: "802-3-ethernet.mtu"; placeholder: "auto" }
            // 802.1X
            ColumnLayout {
                visible: profile.enterprise
                Layout.fillWidth: true
                spacing: 6
                SectionLabel { text: "802.1X"; Layout.fillWidth: true }
                Choice {
                    owner: profile
                    label: "EAP"; key: "802-1x.eap"
                    choices: [{label: "PEAP", value: "peap"}, {label: "TTLS", value: "ttls"}, {label: "TLS", value: "tls"}, {label: "PWD", value: "pwd"}]
                }
                Choice {
                    owner: profile
                    label: Theme.text("phase2"); key: "802-1x.phase2-auth"
                    choices: [{label: "MSCHAPv2", value: "mschapv2"}, {label: "PAP", value: "pap"}, {label: "GTC", value: "gtc"}, {label: "MSCHAP", value: "mschap"}, {label: "CHAP", value: "chap"}]
                }
                Field { owner: profile; label: Theme.text("identity"); key: "802-1x.identity" }
                Field { owner: profile; label: Theme.text("anonymousIdentity"); key: "802-1x.anonymous-identity" }
                Field { owner: profile; label: Theme.text("serverDomain"); key: "802-1x.domain-suffix-match"; placeholder: "radius.example.org" }
                Field { owner: profile; label: Theme.text("caCertificate"); key: "802-1x.ca-cert"; placeholder: Theme.text("systemCertificates") }
            }
            // IPv4
            SectionLabel { text: "IPv4"; Layout.fillWidth: true }
            Choice {
                owner: profile
                label: Theme.text("ipMethod"); key: "ipv4.method"
                choices: [{label: Theme.text("ipAuto"), value: "auto"}, {label: Theme.text("manual"), value: "manual"},
                          {label: Theme.text("ipLinkLocal"), value: "link-local"}, {label: Theme.text("ipShared"), value: "shared"},
                          {label: Theme.text("ipDisabled"), value: "disabled"}]
            }
            Field { owner: profile; visible: profile.value("ipv4.method") === "manual"; label: Theme.text("ipAddresses"); key: "ipv4.addresses"; placeholder: "192.168.1.20/24" }
            Field { owner: profile; visible: profile.value("ipv4.method") === "manual"; label: Theme.text("gateway"); key: "ipv4.gateway"; placeholder: "192.168.1.1" }
            Field { owner: profile; label: "DNS"; key: "ipv4.dns"; placeholder: "1.1.1.1, 9.9.9.9" }
            ControlButton {
                text: Theme.text("dnsOnlyThese")
                selected: profile.value("ipv4.ignore-auto-dns") === "yes" || profile.value("ipv4.ignore-auto-dns") === true
                Layout.fillWidth: true
                onClicked: profile.edit("ipv4.ignore-auto-dns", !selected)
            }
            Field { owner: profile; label: Theme.text("searchDomains"); key: "ipv4.dns-search"; placeholder: "lab.example" }
            Field { owner: profile; label: Theme.text("routes"); key: "ipv4.routes"; placeholder: "10.0.0.0/8 192.168.1.1 100" }
            ControlButton {
                objectName: "neverDefault"
                text: Theme.text("neverDefault")
                selected: profile.value("ipv4.never-default") === "yes" || profile.value("ipv4.never-default") === true
                Layout.fillWidth: true
                onClicked: profile.edit("ipv4.never-default", !selected)
            }
            // IPv6
            SectionLabel { visible: !(profile.type === "wireguard" && !profile.s["ipv6.method"]); text: "IPv6"; Layout.fillWidth: true }
            Choice {
                owner: profile
                label: Theme.text("ipMethod"); key: "ipv6.method"
                choices: [{label: Theme.text("ipAuto"), value: "auto"}, {label: "DHCPv6", value: "dhcp"}, {label: Theme.text("manual"), value: "manual"},
                          {label: Theme.text("ipLinkLocal"), value: "link-local"}, {label: Theme.text("ipIgnore"), value: "ignore"}, {label: Theme.text("ipDisabled"), value: "disabled"}]
            }
            Field { owner: profile; visible: profile.value("ipv6.method") === "manual"; label: Theme.text("ipAddresses"); key: "ipv6.addresses"; placeholder: "fd00::20/64" }
            Field { owner: profile; visible: profile.value("ipv6.method") === "manual"; label: Theme.text("gateway"); key: "ipv6.gateway" }
            Field { owner: profile; visible: !["ignore", "disabled"].includes(profile.value("ipv6.method")); label: "DNS"; key: "ipv6.dns"; placeholder: "2606:4700:4700::1111" }
            Choice {
                owner: profile
                visible: !["ignore", "disabled"].includes(profile.value("ipv6.method"))
                label: Theme.text("ipv6Privacy"); key: "ipv6.ip6-privacy"
                choices: [{label: Theme.text("macDefault"), value: "-1"}, {label: Theme.text("off"), value: "0"},
                          {label: Theme.text("ipv6PrivacyPrefer"), value: "2"}, {label: Theme.text("ipv6PrivacyPublic"), value: "1"}]
            }
            ControlButton {
                objectName: "profileSave"
                text: Theme.text(profile.active ? "networkSaveApply" : "save")
                selected: profile.dirty
                working: profile.saving
                enabled: profile.dirty && !profile.saving
                Layout.fillWidth: true
                onClicked: profile.save()
            }
            TypeText { visible: root.net.message.length > 0; text: root.messageText(root.net.message); color: root.net.message === "networkSaved" ? Theme.accent : Theme.danger; wrapMode: Text.Wrap; Layout.fillWidth: true }
            Item { Layout.preferredHeight: 12 }
        }
    }

    // ------------------------------------------------------------------ the proxy
    Component {
        id: proxyPage
        ColumnLayout {
            id: proxy
            spacing: 8
            property string mode: root.net.proxy.mode || "none"
            TypeText { text: Theme.text("proxyHint"); color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true }
            TypeText { visible: root.net.proxy.available === false; text: Theme.text("proxyUnavailable"); color: Theme.warning; wrapMode: Text.Wrap; Layout.fillWidth: true }
            RowLayout {
                Layout.fillWidth: true
                Repeater {
                    model: [{id: "none", key: "proxyNone"}, {id: "manual", key: "manual"}, {id: "auto", key: "proxyAuto"}]
                    delegate: ControlButton {
                        required property var modelData
                        objectName: "proxy-" + modelData.id
                        text: Theme.text(modelData.key); selected: proxy.mode === modelData.id; Layout.fillWidth: true
                        onClicked: proxy.mode = modelData.id
                    }
                }
            }
            TypeText { visible: proxy.mode === "auto"; text: Theme.text("proxyUrl"); color: Theme.muted; font.pixelSize: Theme.small }
            SettingInput { id: url; visible: proxy.mode === "auto"; text: root.net.proxy.url || ""; placeholderText: "http://wpad/wpad.dat"; Layout.fillWidth: true }
            Repeater {
                id: hosts
                model: proxy.mode === "manual" ? ["http", "https", "socks"] : []
                delegate: RowLayout {
                    required property string modelData
                    property alias host: hostInput.text
                    property alias port: portInput.text
                    Layout.fillWidth: true
                    TypeText { text: modelData.toUpperCase(); font.family: Theme.mono; Layout.preferredWidth: 60 }
                    SettingInput { id: hostInput; objectName: "proxy-host-" + modelData; text: root.net.proxy[modelData] || ""; placeholderText: "proxy.example"; Layout.fillWidth: true }
                    SettingInput { id: portInput; text: root.net.proxy[modelData + "Port"] > 0 ? String(root.net.proxy[modelData + "Port"]) : ""; placeholderText: "3128"; Layout.preferredWidth: 90; inputMethodHints: Qt.ImhDigitsOnly }
                }
            }
            TypeText { visible: proxy.mode === "manual"; text: Theme.text("proxyIgnore"); color: Theme.muted; font.pixelSize: Theme.small }
            SettingInput { id: ignore; visible: proxy.mode === "manual"; text: root.net.proxy.ignore || ""; placeholderText: "localhost, 127.0.0.0/8"; Layout.fillWidth: true }
            ControlButton {
                objectName: "proxySave"
                text: Theme.text("save"); selected: true
                enabled: root.net.proxy.available === true
                Layout.fillWidth: true
                onClicked: {
                    const values = {mode: proxy.mode, url: url.text, ignore: ignore.text};
                    for (let i = 0; i < hosts.count; ++i) {
                        const row = hosts.itemAt(i);
                        values[row.modelData] = row.host;
                        values[row.modelData + "Port"] = row.port;
                    }
                    root.net.setProxy(values);
                }
            }
            TypeText { text: Theme.text("proxyAppsHint"); color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true }
            TypeText { visible: root.net.message.length > 0; text: root.messageText(root.net.message); color: root.net.message === "networkSaved" ? Theme.accent : Theme.danger; wrapMode: Text.Wrap; Layout.fillWidth: true }
        }
    }

    // ------------------------------------------------------------------ 802.1X: a company login
    Component {
        id: enterprisePage
        ColumnLayout {
            id: form
            spacing: 6
            property string eap: "peap"
            property string phase2: "mschapv2"
            readonly property bool tls: eap === "tls"
            TypeText { text: Theme.text("enterpriseHint"); color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true }
            TypeText { text: "SSID"; color: Theme.muted; font.pixelSize: Theme.small }
            SettingInput { id: ssid; objectName: "enterprise-ssid"; text: root.target.ssid || ""; readOnly: !!root.target.ssid; Layout.fillWidth: true }
            RowLayout {
                Layout.fillWidth: true
                Repeater {
                    model: ["peap", "ttls", "tls", "pwd"]
                    delegate: ControlButton { required property string modelData; text: modelData.toUpperCase(); selected: form.eap === modelData; Layout.fillWidth: true; onClicked: form.eap = modelData }
                }
            }
            RowLayout {
                visible: form.eap === "peap" || form.eap === "ttls"
                Layout.fillWidth: true
                TypeText { text: Theme.text("phase2"); Layout.fillWidth: true }
                SettingChoice {
                    Layout.preferredWidth: 190
                    model: ["mschapv2", "pap", "gtc", "mschap", "chap"]
                    currentIndex: model.indexOf(form.phase2)
                    onActivated: form.phase2 = currentText
                }
            }
            TypeText { text: Theme.text("identity"); color: Theme.muted; font.pixelSize: Theme.small }
            SettingInput { id: identity; objectName: "enterprise-identity"; Layout.fillWidth: true; inputMethodHints: Qt.ImhNoAutoUppercase }
            TypeText { visible: !form.tls; text: Theme.text("password"); color: Theme.muted; font.pixelSize: Theme.small }
            SettingInput { id: password; visible: !form.tls; objectName: "enterprise-password"; echoMode: TextInput.Password; Layout.fillWidth: true; inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText }
            TypeText { text: Theme.text("anonymousIdentity"); color: Theme.muted; font.pixelSize: Theme.small }
            SettingInput { id: anonymous; Layout.fillWidth: true; inputMethodHints: Qt.ImhNoAutoUppercase }
            TypeText { text: Theme.text("serverDomain"); color: Theme.muted; font.pixelSize: Theme.small }
            SettingInput { id: domain; placeholderText: "radius.example.org"; Layout.fillWidth: true; inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhUrlCharactersOnly }
            PathField { id: ca; chooser: root.choose; label: Theme.text("caCertificate") + " · " + Theme.text("systemCertificates") }
            PathField { id: clientCert; chooser: root.choose; visible: form.tls; label: Theme.text("clientCertificate") }
            PathField { id: privateKey; chooser: root.choose; visible: form.tls; label: Theme.text("privateKey") }
            SettingInput { id: keyPassword; visible: form.tls; echoMode: TextInput.Password; placeholderText: Theme.text("privateKeyPassword"); Layout.fillWidth: true }
            ControlButton {
                objectName: "enterpriseConnect"
                text: Theme.text("connect"); selected: true
                enabled: !root.net.busy && ssid.text.length > 0 && identity.text.length > 0 && (form.tls ? clientCert.path.length > 0 && privateKey.path.length > 0 : password.text.length > 0)
                Layout.fillWidth: true
                onClicked: root.net.connectEnterprise({ssid: ssid.text, device: root.target.device || ((root.state.devices || []).find(d => d.type === "wifi") || {}).id || "",
                                                       eap: form.eap, phase2: form.phase2, identity: identity.text, password: password.text,
                                                       anonymous: anonymous.text, domain: domain.text, caCert: ca.path, clientCert: clientCert.path,
                                                       privateKey: privateKey.path, keyPassword: keyPassword.text, hidden: !root.target.ssid})
            }
            TypeText { visible: root.net.message.length > 0; text: root.messageText(root.net.message); color: root.net.message === "networkConnected" ? Theme.accent : Theme.danger; wrapMode: Text.Wrap; Layout.fillWidth: true }
        }
    }

    // ------------------------------------------------------------------ WireGuard by hand
    Component {
        id: wireguardPage
        ColumnLayout {
            id: wg
            property bool adding: false        // its own save, answered (an old message does not close it)
            spacing: 6
            Connections {
                target: root.net
                function onChanged() {
                    if (!wg.adding || root.net.busy || !root.net.message.length) return;
                    wg.adding = false;
                    if (root.net.message === "networkVpnAdded") root.page = "";
                }
            }
            TypeText { text: Theme.text("wireguardHint"); color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true }
            Line { id: name; objectName: "wg-name"; label: Theme.text("networkName"); placeholder: Theme.text("wireguardNameExample") }
            Line { id: privateKey; label: Theme.text("privateKey"); secret: true; placeholder: "base64…=" }
            Line { id: addresses; label: Theme.text("ipAddresses"); placeholder: "10.8.0.2/32, fd00::2/128" }
            Line { id: dns; label: "DNS"; placeholder: "10.8.0.1" }
            SectionLabel { text: Theme.text("wireguardPeer"); Layout.fillWidth: true }
            Line { id: publicKey; label: Theme.text("publicKey"); placeholder: "base64…=" }
            Line { id: endpoint; label: Theme.text("endpoint"); placeholder: "vpn.example.org:51820" }
            Line { id: allowed; label: Theme.text("allowedIps"); placeholder: "0.0.0.0/0, ::/0" }
            Line { id: preshared; label: Theme.text("presharedKey"); secret: true; placeholder: Theme.text("optional") }
            Line { id: keepalive; label: Theme.text("keepalive"); placeholder: "25" }
            ControlButton {
                objectName: "wireguardSave"
                text: Theme.text("save"); selected: true
                enabled: !root.net.busy && name.text.length > 0 && privateKey.text.length > 0 && publicKey.text.length > 0 && endpoint.text.length > 0 && addresses.text.length > 0
                Layout.fillWidth: true
                onClicked: { wg.adding = true; root.net.addWireGuard({name: name.text, privateKey: privateKey.text, addresses: addresses.text, dns: dns.text,
                                                  publicKey: publicKey.text, endpoint: endpoint.text, allowedIps: allowed.text,
                                                  presharedKey: preshared.text, keepalive: keepalive.text}); }
            }
            TypeText { visible: root.net.message.length > 0; text: root.messageText(root.net.message); color: Theme.danger; wrapMode: Text.Wrap; Layout.fillWidth: true }
        }
    }
}
