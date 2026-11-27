import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs

Item {
    id: root
    readonly property bool modalOpen: vpnFile.visible
    function closeDialogs() { if (vpnFile.visible) { vpnFile.close(); return true; } return false; }
    property string section: "network"
    property var controller
    readonly property var service: Shell.devices
    readonly property var state: service.data[section === "vpn" ? "network" : section] || ({})
    function action(name, args) { service.perform(name, args || {}); }
    function wifiForm(network) {
        const devices = (service.data.network.devices || []).filter(d => d.type === "wifi");
        if (!devices.length) return;
        const security = network ? network.security : "";
        if (security.includes("802.1X") || security.includes("WEP") || security.includes("OWE")) {
            controller.ask("networkAdvanced", {}, "advancedNetwork", "enterpriseHint", []);
            return;
        }
        const mode = security.includes("WPA3") ? "sae" : security.includes("WPA") ? "wpa-psk" : "open";
        controller.ask("wifiConnect", {device: network ? network.device : devices[0].id, hidden: !network}, "connectWifi", "wifiPasswordHint", [
            {key: "ssid", label: "SSID", value: network ? network.ssid : ""},
            {key: "security", label: Theme.text("security"), kind: "choice", value: network ? mode : "wpa-psk", choices: [{label: "WPA / WPA2", value: "wpa-psk"}, {label: "WPA3", value: "sae"}, {label: Theme.text("openNetwork"), value: "open"}]},
            {key: "password", label: Theme.text("password"), secret: true},
            {key: "remember", label: Theme.text("rememberNetwork"), kind: "toggle", value: true}
        ]);
    }
    ScrollView {
        id: scroll
        objectName: "deviceScroll"
        anchors.fill: parent
        contentWidth: availableWidth
        clip: true
        ColumnLayout {
            width: scroll.availableWidth
            spacing: 10
            TypeText {
                visible: !Shell.deviceSession          // on the phone it is plainly the phone's hardware
                text: Theme.text("hostSettingsHint")
                font.pixelSize: Theme.small
                color: Theme.muted
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            TypeText {
                text: Theme.text(root.state.loading ? "loading" : root.state.status || "settingsUnavailable") + (!root.state.available && root.state.service ? " · " + root.state.service : "")
                // the mobile page is the phone layer's (Shell.modem), not this ModemManager snapshot
                visible: root.section !== "notifications" && !(root.section === "mobile" && Shell.modem.service) && (root.state.loading || root.state.status !== "settingsReady")
                color: root.state.loading ? Theme.accent : Theme.muted
                font.pixelSize: Theme.small
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            Loader {
                id: body
                Layout.fillWidth: true
                Layout.preferredHeight: item ? item.implicitHeight : 0
                sourceComponent: {
                    switch (root.section) {
                    case "network": return networkPage;
                    case "mobile": return mobilePage;
                    case "vpn": return vpnPage;
                    case "bluetooth": return bluetoothPage;
                    case "audio": return audioPage;
                    case "notifications": return notificationsPage;
                    case "display": return displayPage;
                    case "power": return powerPage;
                    case "locale": return localePage;
                    case "storage": return storagePage;
                    case "defaults": return defaultsPage;
                    default: return sessionPage;
                    }
                }
            }
        }
    }
    Component {
        id: networkPage
        ColumnLayout {
            spacing: 10
            SettingCard {
                Layout.fillWidth: true
                RowLayout {
                    Layout.fillWidth: true
                    Glyph { name: "wifi"; color: Theme.accent }
                    TypeText { text: "Wi-Fi"; Layout.fillWidth: true; font.bold: true }
                    ControlButton {
                        objectName: "wifiPower"
                        text: Theme.text((root.state.wifiEnabled === true) ? "on" : "off")
                        selected: (root.state.wifiEnabled === true) || false
                        enabled: root.state.available === true && root.state.wifiHardware === true && !service.busy
                        onClicked: root.action("wifiPower", {enabled: !(root.state.wifiEnabled === true)})
                    }
                }
                TypeText {
                    text: Theme.text(root.state.wifiHardware ? "wifiHint" : "wifiHardwareUnavailable")
                    color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true
                }
                RowLayout {
                    Layout.fillWidth: true
                    ControlButton { text: Theme.text("scan"); Layout.fillWidth: true; enabled: (root.state.wifiEnabled === true) && !service.busy; onClicked: root.action("scanWifi") }
                    ControlButton { text: Theme.text("hiddenNetwork"); Layout.fillWidth: true; enabled: (root.state.wifiEnabled === true) && !service.busy; onClicked: root.wifiForm(null) }
                }
            }
            ControlButton {
                text: Theme.text("hotspot")
                Layout.fillWidth: true
                onClicked: Shell.openSettingsSection("hotspot")
            }
            Repeater {
                model: root.state.networks || []
                delegate: ControlButton {
                    required property var modelData
                    Layout.fillWidth: true
                    implicitHeight: 56
                    enabled: !service.busy
                    text: modelData.ssid + " · " + modelData.signal + "% · " + (modelData.security || Theme.text("openNetwork"))
                    selected: modelData.active
                    onClicked: {
                        if (modelData.active) root.controller.confirm("deviceDisconnect", {device: modelData.device}, "disconnect", "disconnectHint");
                        else root.wifiForm(modelData);
                    }
                }
            }
            TypeText { visible: (root.state.wifiEnabled === true) && !(root.state.networks || []).length; text: Theme.text("noNetworks"); color: Theme.muted; wrapMode: Text.Wrap; Layout.fillWidth: true }
            SectionLabel { text: Theme.text("interfaces"); Layout.fillWidth: true }
            Repeater {
                model: (service.data.network || {}).devices || []
                delegate: SettingCard {
                    required property var modelData
                    Layout.fillWidth: true
                    TypeText { text: modelData.id + " / " + modelData.type; font.family: Theme.mono; Layout.fillWidth: true }
                    TypeText { text: modelData.connection + " · " + modelData.state; font.pixelSize: Theme.small; color: Theme.muted; Layout.fillWidth: true }
                    ControlButton {
                        text: Theme.text(modelData.state === "connected" ? "disconnect" : "connect")
                        enabled: !service.busy && ["wifi", "ethernet", "gsm"].includes(modelData.type)
                        Layout.fillWidth: true
                        onClicked: root.controller.confirm(modelData.state === "connected" ? "deviceDisconnect" : "deviceConnect", {device: modelData.id}, "networkSettings", "disconnectHint")
                    }
                }
            }
            NetworkProfiles { controller: root.controller; Layout.fillWidth: true }
            ControlButton { text: Theme.text("advancedNetwork"); Layout.fillWidth: true; enabled: root.state.advancedAvailable || false; onClicked: root.action("networkAdvanced") }
        }
    }
    Component {
        id: mobilePage
        // Two SIMs = two modems (modemmanager-frontend.md): a card per SIM, live from the phone
        // layer (Shell.modem, ModemManager signals); mobile data is SIM 1's NetworkManager profile
        ColumnLayout {
            id: mobile
            spacing: 10
            readonly property var net: service.data.network || ({})
            readonly property var dataProfile: net.mobileData || ({})
            readonly property var sig: Shell.signalStatus || ({})
            readonly property bool dual: Shell.modem.dual || Shell.modem.lines.length > 2
            readonly property var simChoices: [{label: Theme.text("simAsk"), value: "ask"}, {label: "SIM 1", value: "1"}, {label: "SIM 2", value: "2"}]
            TypeText {
                visible: !Shell.phoneEnabled || !Shell.modem.service
                text: Theme.text(Shell.phoneEnabled ? "mmUnavailable" : "phoneOffSession")
                color: Theme.danger; wrapMode: Text.Wrap; Layout.fillWidth: true
            }
            // mobile data: SIM 1 only (§7), its profile by uuid; on/off, the reason, retry
            SettingCard {
                objectName: "mobileDataCard"
                Layout.fillWidth: true
                RowLayout {
                    Layout.fillWidth: true
                    Glyph { name: "sim"; color: Theme.accent }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 1
                        TypeText { text: Theme.text("mobileData") + " · SIM 1"; font.bold: true; Layout.fillWidth: true }
                        TypeText {
                            text: !mobile.dataProfile.uuid ? Theme.text("noDataProfile")
                                  : (mobile.dataProfile.name + " · " + Theme.text(mobile.sig.data ? "dataConnected" : mobile.dataProfile.active ? "dataConnecting" : "dataOff"))
                            color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true
                        }
                    }
                    ControlButton {
                        objectName: "mobileData"
                        text: Theme.text(mobile.dataProfile.active ? "on" : "off")
                        selected: mobile.dataProfile.active === true
                        enabled: !!mobile.dataProfile.uuid && !service.busy
                        onClicked: root.action("mobileData", {enabled: !mobile.dataProfile.active})
                    }
                }
                RowLayout {
                    visible: mobile.sig.dataStalled === true
                    Layout.fillWidth: true
                    TypeText { text: Theme.text("dataStalled"); color: Theme.danger; wrapMode: Text.Wrap; Layout.fillWidth: true }
                    ControlButton { text: Theme.text("retry"); enabled: !service.busy; onClicked: Shell.retryData() }
                }
                TypeText {
                    text: Theme.text("dataSim1Hint")
                    color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true
                }
            }
            SettingCard {
                Layout.fillWidth: true
                visible: Shell.phoneEnabled
                RowLayout {
                    Layout.fillWidth: true
                    Glyph { name: "airplane"; color: Theme.accent }
                    TypeText { text: Theme.text("shadeAirplane"); font.bold: true; Layout.fillWidth: true }
                    ControlButton {
                        objectName: "airplane"
                        text: Theme.text(Shell.modem.airplane ? "on" : "off")
                        selected: Shell.modem.airplane
                        enabled: Shell.modem.available
                        onClicked: Shell.modem.setAirplane(!Shell.modem.airplane)
                    }
                }
                TypeText { text: Theme.text("airplaneHint"); color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true }
            }
            // which SIM calls and texts (§4.1, §5.1)
            SettingCard {
                Layout.fillWidth: true
                visible: mobile.dual
                GridLayout {
                    columns: 2
                    Layout.fillWidth: true
                    TypeText { text: Theme.text("callSim"); Layout.fillWidth: true }
                    SettingChoice {
                        objectName: "callSimChoice"
                        Layout.preferredWidth: 170
                        model: mobile.simChoices
                        textRole: "label"; valueRole: "value"
                        currentIndex: mobile.simChoices.findIndex(c => c.value === Shell.telephony.callSim)
                        onActivated: Shell.telephony.setPreference("callSim", currentValue)
                    }
                    TypeText { text: Theme.text("smsSim"); Layout.fillWidth: true }
                    SettingChoice {
                        objectName: "smsSimChoice"
                        Layout.preferredWidth: 170
                        model: mobile.simChoices
                        textRole: "label"; valueRole: "value"
                        currentIndex: mobile.simChoices.findIndex(c => c.value === Shell.telephony.smsSim)
                        onActivated: Shell.telephony.setPreference("smsSim", currentValue)
                    }
                    TypeText { text: Theme.text("rememberSim"); Layout.fillWidth: true; wrapMode: Text.Wrap }
                    ControlButton {
                        text: Theme.text(Shell.telephony.rememberSim ? "on" : "off")
                        selected: Shell.telephony.rememberSim
                        onClicked: Shell.telephony.setPreference("rememberSim", !Shell.telephony.rememberSim)
                    }
                }
            }
            Repeater {
                model: Shell.phoneEnabled ? Shell.modem.lines : []
                delegate: SettingCard {
                    id: simCard
                    required property var modelData
                    readonly property var line: modelData
                    property bool network: false
                    property bool about: false
                    property bool confirmActivate: false
                    property string ussdReply: ""
                    objectName: "simCard" + line.slot
                    visible: line.present || line.slot <= 2
                    Layout.fillWidth: true
                    onNetworkChanged: line.watchSignal(network)
                    Component.onDestruction: if (network) line.watchSignal(false)
                    Connections {
                        target: simCard.line
                        function onUssdReply(ok, text) { simCard.ussdReply = (ok ? "" : "✕ ") + text; }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        SimBadge { line: simCard.line; filled: simCard.line.registered }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            TypeText { text: simCard.line.title; font.bold: true; Layout.fillWidth: true; elide: Text.ElideRight }
                            TypeText {
                                text: Theme.text("sim_" + simCard.line.indicator)
                                      + (simCard.line.technology ? " · " + simCard.line.technology : "")
                                      + (simCard.line.signal >= 0 && simCard.line.present ? " · " + simCard.line.signal + "%" : "")
                                      + (simCard.line.data ? " · " + Theme.text("dataSim") : "")
                                color: simCard.line.registered ? Theme.accent : Theme.muted
                                font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true
                            }
                        }
                        SignalBars { line: simCard.line; visible: simCard.line.present }
                        // this SIM's radio only (SetPowerState); the other one stays on (§6.3)
                        ControlButton {
                            objectName: "simPower" + simCard.line.slot
                            visible: simCard.line.present
                            text: Theme.text(simCard.line.powered ? "on" : "off")
                            selected: simCard.line.powered
                            enabled: simCard.line.present && !(Shell.modem.busySlot === simCard.line.slot)
                            onClicked: simCard.line.setPowered(!simCard.line.powered)
                        }
                    }
                    TypeText {
                        visible: !simCard.line.present && simCard.line.slot === 2 && !simCard.line.standby
                        text: Theme.text("sim2NoData")
                        color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true
                    }
                    // single-modem fallback: the other slot only after the modem switches to it
                    ColumnLayout {
                        visible: simCard.line.standby
                        Layout.fillWidth: true
                        TypeText { text: Theme.text(simCard.confirmActivate ? "simSwitchHint" : "simStandbyHint"); color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true }
                        ControlButton {
                            text: Theme.text(simCard.confirmActivate ? "confirm" : "useSim")
                            destructive: simCard.confirmActivate
                            enabled: !Shell.modem.busy
                            Layout.fillWidth: true
                            onClicked: { if (simCard.confirmActivate) { simCard.line.activate(); simCard.confirmActivate = false; } else simCard.confirmActivate = true; }
                        }
                    }
                    // PIN / PUK of this SIM (not verified on the phone: the error is shown)
                    ColumnLayout {
                        visible: simCard.line.unlock.length > 0
                        Layout.fillWidth: true
                        TypeText {
                            text: Theme.text(simCard.line.unlock.indexOf("puk") >= 0 ? "enterPuk" : "enterPin") + (simCard.line.unlockRetries >= 0 ? " · " + Theme.text("attemptsLeft") + ": " + simCard.line.unlockRetries : "")
                            color: Theme.danger; font.pixelSize: Theme.small; Layout.fillWidth: true
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            SettingInput { id: puk; visible: simCard.line.unlock.indexOf("puk") >= 0; placeholderText: "PUK"; echoMode: TextInput.Password; inputMethodHints: Qt.ImhDigitsOnly; Layout.fillWidth: true }
                            SettingInput { id: pin; objectName: "simPin" + simCard.line.slot; placeholderText: puk.visible ? Theme.text("newPin") : "PIN"; echoMode: TextInput.Password; inputMethodHints: Qt.ImhDigitsOnly; Layout.fillWidth: true; onAccepted: unlockButton.clicked() }
                            ControlButton {
                                id: unlockButton
                                text: Theme.text("unlockSim")
                                enabled: /^[0-9]{4,8}$/.test(pin.text) && (!puk.visible || /^[0-9]{8}$/.test(puk.text))
                                onClicked: { if (puk.visible) simCard.line.sendPuk(puk.text, pin.text); else simCard.line.sendPin(pin.text); pin.clear(); puk.clear(); }
                            }
                        }
                    }
                    TypeText {
                        visible: text.length > 0
                        text: Theme.message(simCard.line.lastError)
                        color: Theme.danger; font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true
                    }
                    // the user's name and color for this card (kept by slot; a new card resets them)
                    RowLayout {
                        visible: simCard.line.slot <= 2
                        Layout.fillWidth: true
                        SettingInput {
                            objectName: "simName" + simCard.line.slot
                            Layout.fillWidth: true
                            text: simCard.line.name
                            placeholderText: simCard.line.operatorName || Theme.text("simName")
                            onEditingFinished: if (text !== simCard.line.name) simCard.line.rename(text)
                        }
                        Repeater {
                            model: Theme.simColors
                            delegate: Rectangle {
                                required property string modelData
                                width: 22; height: 22
                                color: Theme.simColor(modelData)
                                border.width: simCard.line.color === modelData ? 3 : 1
                                border.color: simCard.line.color === modelData ? Theme.ink : Theme.line
                                Accessible.name: Theme.text("simColor") + " " + (modelData || Theme.text("simColorDefault"))
                                TapHandler { onTapped: simCard.line.setColor(modelData) }
                            }
                        }
                    }
                    // network modes of this modem (§6.2): kept, applied once per modem object
                    RowLayout {
                        visible: simCard.line.modes.length > 0
                        Layout.fillWidth: true
                        TypeText { text: Theme.text("networkMode"); Layout.fillWidth: true }
                        SettingChoice {
                            objectName: "simMode" + simCard.line.slot
                            Layout.preferredWidth: 190
                            model: simCard.line.modes.map(m => ({key: m.key, label: m.label + (m.preferredLabel ? " ▸" + m.preferredLabel : "")}))
                            textRole: "label"; valueRole: "key"
                            currentIndex: simCard.line.modes.findIndex(m => m.key === simCard.line.mode)
                            enabled: simCard.line.present && !Shell.modem.busy
                            onActivated: simCard.line.setMode(currentValue)
                        }
                    }
                    RowLayout {
                        visible: simCard.line.present
                        Layout.fillWidth: true
                        ControlButton { text: Theme.text("aboutNetwork"); selected: simCard.network; Layout.fillWidth: true; onClicked: simCard.network = !simCard.network }
                        ControlButton { text: Theme.text("aboutSim"); selected: simCard.about; Layout.fillWidth: true; onClicked: simCard.about = !simCard.about }
                    }
                    // details only while open: Signal.Setup(10), then Setup(0) (§6.1)
                    TypeText {
                        visible: simCard.network
                        readonly property var d: simCard.line.signalDetails
                        text: !d.technology ? Theme.text(simCard.line.lastError.indexOf("errUnauthorized") === 0 ? "signalUnavailable" : "signalWaiting")
                              : [d.technology].concat(["rsrp", "rsrq", "snr", "rssi", "rscp", "ecio"].filter(k => d[k] !== undefined)
                                   .map(k => (k === "snr" ? "SINR" : k.toUpperCase()) + " " + Number(d[k]).toFixed(1))).join(" · ")
                              + (simCard.line.operatorCode ? " · PLMN " + simCard.line.operatorCode : "")
                        font.family: Theme.mono; font.pixelSize: Theme.small; color: Theme.ink; wrapMode: Text.Wrap; Layout.fillWidth: true
                    }
                    TypeText {
                        visible: simCard.about
                        text: "ICCID " + (simCard.line.iccid || "—") + "\nIMSI " + (simCard.line.imsi || "—") + "\n" + Theme.text("modemDevice") + " " + simCard.line.device
                        font.family: Theme.mono; font.pixelSize: Theme.small; color: Theme.muted; wrapMode: Text.WrapAnywhere; Layout.fillWidth: true
                    }
                    // USSD (balance) on this SIM's modem; not verified on the phone
                    RowLayout {
                        visible: simCard.line.registered
                        Layout.fillWidth: true
                        SettingInput { id: ussd; Layout.fillWidth: true; placeholderText: "USSD · *100#"; inputMethodHints: Qt.ImhDialableCharactersOnly; onAccepted: ussdSend.clicked() }
                        ControlButton { id: ussdSend; text: Theme.text("send"); enabled: /^[*#0-9]+#$/.test(ussd.text); onClicked: { simCard.ussdReply = "…"; simCard.line.ussd(ussd.text); } }
                    }
                    TypeText { visible: simCard.ussdReply.length > 0; text: simCard.ussdReply; wrapMode: Text.Wrap; Layout.fillWidth: true; font.pixelSize: Theme.small }
                    ControlButton {
                        visible: simCard.line.data
                        text: Theme.text("addApn")
                        Layout.fillWidth: true
                        enabled: simCard.line.iccid.length > 0 && !service.busy && mobile.net.available === true
                        onClicked: root.controller.ask("mobileCreate", {iccid: simCard.line.iccid}, "addApn", "apnHint", [
                            {key: "name", label: Theme.text("profileName"), value: "mobile"},
                            {key: "apn", label: "APN", placeholder: simCard.line.operatorCode === "25020" ? "internet.tele2.ru" : "internet"},
                            {key: "username", label: Theme.text("username")},
                            {key: "password", label: Theme.text("password"), secret: true},
                            {key: "roaming", label: Theme.text("dataRoaming"), kind: "toggle", value: false},
                            {key: "autoconnect", label: Theme.text("autoConnect"), kind: "toggle", value: true}
                        ])
                    }
                }
            }
            NetworkProfiles { controller: root.controller; kind: "mobile"; Layout.fillWidth: true }
        }
    }
    Component {
        id: vpnPage
        ColumnLayout {
            spacing: 10
            TypeText { text: Theme.text("vpnImportHint"); wrapMode: Text.Wrap; color: Theme.muted; font.pixelSize: Theme.small; Layout.fillWidth: true }
            RowLayout {
                Layout.fillWidth: true
                ControlButton { text: "WireGuard +"; Layout.fillWidth: true; enabled: root.state.available === true && !service.busy; onClicked: { vpnFile.vpnType = "wireguard"; vpnFile.open(); } }
                ControlButton { text: "OpenVPN +"; Layout.fillWidth: true; enabled: root.state.available === true && !service.busy; onClicked: { vpnFile.vpnType = "openvpn"; vpnFile.open(); } }
            }
            NetworkProfiles { controller: root.controller; kind: "vpn"; Layout.fillWidth: true }
            ControlButton { text: Theme.text("advancedNetwork"); Layout.fillWidth: true; enabled: root.state.advancedAvailable || false; onClicked: root.action("networkAdvanced") }
        }
    }
    FileDialog {
        id: vpnFile
        property string vpnType: "wireguard"
        title: Theme.text("vpnImport")
        nameFilters: vpnType === "wireguard" ? ["WireGuard (*.conf)", "All files (*)"] : ["OpenVPN (*.ovpn)", "All files (*)"]
        onAccepted: root.controller.ask("vpnImport", {type: vpnType, file: decodeURIComponent(selectedFile.toString().replace(/^file:\/\//, ""))}, "vpnImport", "vpnImportConfirm", [])
    }
    Component {
        id: bluetoothPage
        ColumnLayout {
            spacing: 10
            Repeater {
                model: (service.data.bluetooth || {}).adapters || []
                delegate: SettingCard {
                    required property var modelData
                    Layout.fillWidth: true
                    TypeText { text: modelData.name; font.bold: true; Layout.fillWidth: true }
                    RowLayout {
                        Layout.fillWidth: true
                        ControlButton { text: Theme.text(modelData.powered ? "on" : "off"); selected: modelData.powered; enabled: !service.busy; Layout.fillWidth: true; onClicked: root.action("bluetoothPower", {id: modelData.path, enabled: !modelData.powered}) }
                        ControlButton { text: Theme.text(modelData.discovering ? "scanning" : "scan"); enabled: modelData.powered && !modelData.discovering && !service.busy; Layout.fillWidth: true; onClicked: root.action("bluetoothScan", {id: modelData.path}) }
                        ControlButton { text: Theme.text("discoverable"); selected: modelData.discoverable; enabled: modelData.powered && !service.busy; onClicked: root.action("bluetoothVisible", {id: modelData.path, enabled: !modelData.discoverable}) }
                    }
                }
            }
            Repeater {
                // The shared section state can change before the Loader replaces
                // this page. Never bind Bluetooth delegates to network devices.
                model: (service.data.bluetooth || {}).devices || []
                delegate: SettingCard {
                    required property var modelData
                    Layout.fillWidth: true
                    TypeText { text: modelData.name; font.bold: true; Layout.fillWidth: true }
                    TypeText { text: modelData.address + " · " + Theme.text(modelData.connected ? "netConnected" : modelData.paired ? "paired" : "notPaired") + (modelData.battery >= 0 ? " · " + modelData.battery + "%" : ""); color: Theme.muted; font.pixelSize: Theme.small; Layout.fillWidth: true }
                    RowLayout {
                        Layout.fillWidth: true
                        ControlButton { text: Theme.text(modelData.paired ? modelData.connected ? "disconnect" : "connect" : "pair"); Layout.fillWidth: true; enabled: !service.busy; onClicked: root.action(modelData.paired ? modelData.connected ? "bluetoothDisconnect" : "bluetoothConnect" : "bluetoothPair", {id: modelData.path}) }
                        ControlButton { text: Theme.text("trusted"); selected: modelData.trusted; enabled: modelData.paired && !service.busy; onClicked: root.action("bluetoothTrust", {id: modelData.path, enabled: !modelData.trusted}) }
                        ControlButton { text: Theme.text("forget"); destructive: true; enabled: !service.busy; onClicked: root.controller.confirm("bluetoothForget", {id: modelData.path}, "forget", "forgetBluetoothHint") }
                    }
                }
            }
            TypeText { visible: root.state.available === true && !(root.state.devices || []).length; text: Theme.text((root.state.adapters || []).some(a => a.powered) ? ((root.state.adapters || []).some(a => a.discovering) ? "bluetoothSearching" : "noBluetoothDevicesOn") : "noBluetoothDevices"); wrapMode: Text.Wrap; Layout.fillWidth: true; color: Theme.muted }
        }
    }
    Component {
        id: notificationsPage
        ColumnLayout {
            spacing: 10
            TypeText {
                visible: !Shell.notifications.available
                text: Theme.text("notificationsUnavailable")
                wrapMode: Text.Wrap; color: Theme.muted; Layout.fillWidth: true
            }
            ControlButton {
                text: Theme.text("doNotDisturb")
                selected: Shell.notifications.quiet
                Layout.fillWidth: true
                onClicked: Shell.notifications.quiet = !Shell.notifications.quiet
            }
            // quiet hours: do not disturb switches itself on and off at these times
            RowLayout {
                Layout.fillWidth: true
                spacing: 6
                readonly property var hours: Array.from({length: 48}, (_, i) => String(Math.floor(i / 2)).padStart(2, "0") + (i % 2 ? ":30" : ":00"))
                ControlButton {
                    objectName: "dndSchedule"
                    text: Theme.text("quietHours") + " · " + Theme.text(Shell.dndSchedule.on ? "on" : "off")
                    selected: Shell.dndSchedule.on === true
                    Layout.fillWidth: true
                    onClicked: Shell.setDndSchedule("on", !Shell.dndSchedule.on)
                }
                SettingChoice {
                    objectName: "dndFrom"
                    enabled: Shell.dndSchedule.on === true
                    model: parent.hours
                    currentIndex: parent.hours.indexOf(Shell.dndSchedule.from)
                    Layout.preferredWidth: 96
                    Accessible.name: Theme.text("quietFrom")
                    onActivated: index => Shell.setDndSchedule("from", parent.hours[index])
                }
                TypeText { text: "—"; color: Theme.muted }
                SettingChoice {
                    objectName: "dndTo"
                    enabled: Shell.dndSchedule.on === true
                    model: parent.hours
                    currentIndex: parent.hours.indexOf(Shell.dndSchedule.to)
                    Layout.preferredWidth: 96
                    Accessible.name: Theme.text("quietTo")
                    onActivated: index => Shell.setDndSchedule("to", parent.hours[index])
                }
            }
            RowLayout {
                Layout.fillWidth: true
                ControlButton { objectName: "notify-banners"; text: Theme.text("notifyBanners"); selected: Shell.notifications.banners; Layout.fillWidth: true; onClicked: Shell.notifications.setPreference("banners", !selected) }
                ControlButton { objectName: "notify-sound"; text: Theme.text("notifySound"); selected: Shell.notifications.sound; Layout.fillWidth: true; onClicked: Shell.notifications.setPreference("sound", !selected) }
            }
            SectionLabel { text: Theme.text("ringerMode"); Layout.fillWidth: true }
            RowLayout {
                Layout.fillWidth: true
                Repeater {
                    model: ["sound", "vibrate", "silent"]
                    delegate: ControlButton {
                        required property string modelData
                        objectName: "ringer-" + modelData
                        text: Theme.text("ringer_" + modelData)
                        selected: Shell.notifications.ringer === modelData
                        Layout.fillWidth: true
                        onClicked: Shell.notifications.setPreference("ringer", modelData)
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                ControlButton { text: Theme.text("markRead"); Layout.fillWidth: true; onClicked: Shell.notifications.markRead() }
                ControlButton { text: Theme.text("clearHistory"); Layout.fillWidth: true; onClicked: Shell.notifications.clear() }
            }
            TypeText { text: Theme.text("notificationPrivacy"); wrapMode: Text.Wrap; color: Theme.muted; font.pixelSize: Theme.small; Layout.fillWidth: true }
            Repeater {
                model: Shell.notifications.history
                delegate: SettingCard {
                    id: notificationCard
                    required property var modelData
                    Layout.fillWidth: true
                    TypeText { text: modelData.app + " / " + modelData.time; font.family: Theme.mono; font.pixelSize: Theme.small; color: Theme.accent; Layout.fillWidth: true }
                    TypeText { text: modelData.summary; font.bold: true; wrapMode: Text.Wrap; Layout.fillWidth: true }
                    TypeText { text: modelData.body; visible: text.length > 0; wrapMode: Text.Wrap; font.pixelSize: Theme.small; Layout.fillWidth: true }
                    Repeater {
                        model: notificationCard.modelData.active ? notificationCard.modelData.actions : []
                        delegate: ControlButton {
                            required property var modelData
                            text: modelData.label
                            Layout.fillWidth: true
                            onClicked: Shell.notifications.invoke(notificationCard.modelData.id, modelData.id)
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        ControlButton {
                            text: Theme.text("muteApp")
                            selected: Shell.notifications.blocked.includes(modelData.app)
                            Layout.fillWidth: true
                            onClicked: Shell.notifications.setBlocked(modelData.app, !selected)
                        }
                        ControlButton { text: Theme.text("close"); Layout.fillWidth: true; onClicked: Shell.notifications.dismiss(modelData.id) }
                    }
                }
            }
            Repeater {
                model: Shell.notifications.blocked
                delegate: ControlButton {
                    required property string modelData
                    text: Theme.text("unmuteApp") + " / " + modelData
                    Layout.fillWidth: true
                    onClicked: Shell.notifications.setBlocked(modelData, false)
                }
            }
        }
    }
    Component {
        id: audioPage
        ColumnLayout {
            spacing: 10
            Repeater {
                model: [{label: "audioOutput", key: "sinks", input: false}, {label: "audioInput", key: "sources", input: true}]
                delegate: ColumnLayout {
                    id: audioGroup
                    required property var modelData
                    Layout.fillWidth: true
                    SectionLabel { text: Theme.text(audioGroup.modelData.label); Layout.fillWidth: true }
                    Repeater {
                        model: root.state[audioGroup.modelData.key] || []
                        delegate: SettingCard {
                            required property var modelData
                            Layout.fillWidth: true
                            TypeText { text: modelData.description || modelData.name; font.bold: true; Layout.fillWidth: true }
                            RowLayout {
                                Layout.fillWidth: true
                                SettingSlider {
                                    id: volume
                                    from: 0; to: 100; stepSize: 1
                                    value: modelData.volume
                                    Layout.fillWidth: true
                                    implicitHeight: Theme.touchTarget
                                    enabled: !service.busy
                                    Accessible.name: Theme.text("volume")
                                    onPressedChanged: if (!pressed) root.action("audioVolume", {id: modelData.name, input: audioGroup.modelData.input, value: Math.round(value)})
                                    Keys.onReleased: event => { if ([Qt.Key_Left, Qt.Key_Right, Qt.Key_Home, Qt.Key_End].includes(event.key)) root.action("audioVolume", {id: modelData.name, input: audioGroup.modelData.input, value: Math.round(value)}); }
                                }
                                TypeText { text: Math.round(volume.value) + "%"; font.family: Theme.mono }
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                ControlButton { text: Theme.text("mute"); selected: modelData.mute; Layout.fillWidth: true; enabled: !service.busy; onClicked: root.action("audioMute", {id: modelData.name, input: audioGroup.modelData.input, enabled: !modelData.mute}) }
                                ControlButton { text: Theme.text("defaultDevice"); selected: modelData.default; Layout.fillWidth: true; enabled: !service.busy; onClicked: root.action("audioDefault", {id: modelData.name, input: audioGroup.modelData.input}) }
                            }
                            SettingChoice {
                                Layout.fillWidth: true
                                visible: modelData.ports.length > 1
                                model: modelData.ports
                                textRole: "description"; valueRole: "name"
                                currentIndex: modelData.ports.findIndex(p => p.name === modelData.activePort)
                                enabled: !service.busy
                                onActivated: root.action("audioPort", {id: modelData.name, input: audioGroup.modelData.input, port: currentValue})
                            }
                        }
                    }
                }
            }
            SectionLabel { text: Theme.text("applicationAudio"); Layout.fillWidth: true }
            Repeater {
                model: root.state.streams || []
                delegate: ControlButton {
                    required property var modelData
                    Layout.fillWidth: true
                    text: modelData.name + " · " + Theme.text(modelData.mute ? "muted" : "audible")
                    selected: !modelData.mute
                    enabled: !service.busy
                    onClicked: root.action("streamMute", {id: String(modelData.index), enabled: !modelData.mute})
                }
            }
        }
    }
    Component {
        id: displayPage
        ColumnLayout {
            spacing: 10
            // the light sensor drives the backlight; the slider then sets the offset to its curve
            SettingCard {
                visible: Shell.powerManager.autoBrightnessAvailable
                Layout.fillWidth: true
                RowLayout {
                    Layout.fillWidth: true
                    ColumnLayout {
                        spacing: 2
                        Layout.fillWidth: true
                        TypeText { text: Theme.text("shadeAutoBright"); font.bold: true; Layout.fillWidth: true }
                        TypeText { text: Theme.text("autoBrightnessHint"); color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true }
                    }
                    ControlButton {
                        objectName: "autoBrightness"
                        text: Theme.text(Shell.powerManager.autoBrightness ? "on" : "off")
                        highlighted: Shell.powerManager.autoBrightness
                        onClicked: Shell.powerManager.setAutoBrightness(!Shell.powerManager.autoBrightness)
                    }
                }
            }
            Repeater {
                model: root.state.backlights || []
                delegate: SettingCard {
                    required property var modelData
                    Layout.fillWidth: true
                    // the kernel's name (backlight, amdgpu_bl1) only when there are several panels to tell apart
                    TypeText { text: Theme.text("brightness") + ((root.state.backlights || []).length > 1 ? " / " + modelData.name : ""); Layout.fillWidth: true }
                    RowLayout {
                        Layout.fillWidth: true
                        SettingSlider {
                            id: brightness
                            from: 5; to: 100; stepSize: 1; value: modelData.value
                            Layout.fillWidth: true; implicitHeight: Theme.touchTarget
                            enabled: modelData.controllable && !service.busy
                            Accessible.name: Theme.text("brightness")
                            onPressedChanged: if (!pressed) root.action("brightness", {id: modelData.name, value: Math.round(value)})
                            Keys.onReleased: event => { if ([Qt.Key_Left, Qt.Key_Right, Qt.Key_Home, Qt.Key_End].includes(event.key)) root.action("brightness", {id: modelData.name, value: Math.round(value)}); }
                        }
                        TypeText { text: Math.round(brightness.value) + "%"; font.family: Theme.mono }
                    }
                }
            }
            TypeText { visible: !(root.state.backlights || []).length; text: Theme.text("noBacklight"); color: Theme.muted; Layout.fillWidth: true; wrapMode: Text.Wrap }
            SectionLabel { text: Theme.text("outputs"); Layout.fillWidth: true }
            Repeater {
                model: root.state.outputs || []
                delegate: SettingCard {
                    required property var modelData
                    Layout.fillWidth: true
                    TypeText { text: modelData.name + " / " + modelData.model; Layout.fillWidth: true }
                    RowLayout {
                        Layout.fillWidth: true
                        ControlButton {
                            text: Theme.text("resolution")
                            Layout.fillWidth: true; enabled: !service.busy
                            onClicked: root.controller.ask("outputChange", {id: modelData.name, setting: "mode"}, "resolution", "displaySessionHint", [{key: "value", label: Theme.text("resolution"), kind: "choice", value: "", choices: modelData.modes.map(m => ({label: m.width + " × " + m.height + " / " + (m.refresh_rate / 1000).toFixed(2) + " Hz", value: m.width + "x" + m.height + "@" + (m.refresh_rate / 1000).toFixed(3)}))}])
                        }
                        ControlButton {
                            text: Theme.text("scale")
                            Layout.fillWidth: true; enabled: !service.busy
                            onClicked: root.controller.ask("outputChange", {id: modelData.name, setting: "scale"}, "scale", "displaySessionHint", [{key: "value", label: Theme.text("scale"), kind: "choice", value: String(modelData.logical ? modelData.logical.scale : 1), choices: ["1", "1.25", "1.5", "1.75", "2", "2.5", "3"].map(v => ({label: "×" + v, value: v}))}])
                        }
                        ControlButton {
                            text: Theme.text("rotation")
                            Layout.fillWidth: true; enabled: !service.busy
                            onClicked: root.controller.ask("outputChange", {id: modelData.name, setting: "transform"}, "rotation", "displaySessionHint", [{key: "value", label: Theme.text("rotation"), kind: "choice", value: "normal", choices: ["normal", "90", "180", "270"].map(v => ({label: v, value: v}))}])
                        }
                    }
                    TypeText { text: modelData.logical ? modelData.logical.width + " × " + modelData.logical.height + " · ×" + modelData.logical.scale : Theme.text("off"); font.pixelSize: Theme.small; color: Theme.muted; Layout.fillWidth: true }
                }
            }
            TypeText { text: Theme.text("outputHint"); color: Theme.muted; font.pixelSize: Theme.small; Layout.fillWidth: true; wrapMode: Text.Wrap }
            ControlButton { text: Theme.text("appearance"); Layout.fillWidth: true; onClicked: root.controller.navigate("appearance") }
        }
    }
    Component {
        id: powerPage
        ColumnLayout {
            spacing: 10
            Repeater {
                model: root.state.batteries || []
                delegate: SettingCard {
                    id: batteryCard
                    required property var modelData
                    Layout.fillWidth: true
                    // sysfs words (Charging, Good …) in the user's language; "Good" and "Unknown" say nothing
                    function word(prefix, value) {
                        if (!value) return "";
                        const t = Theme.text(prefix + value);
                        return t === prefix + value ? value : t;
                    }
                    readonly property string stateLine: [word("batteryState_", modelData.state), word("batteryHealth_", modelData.health)].filter(x => x.length).join(" · ")
                    TypeText {
                        text: ((root.state.batteries || []).length > 1 ? modelData.name : Theme.text("batteryName")) + " / " + modelData.capacity + "%"
                        font.family: Theme.display; font.pixelSize: Theme.title; Layout.fillWidth: true
                    }
                    TypeText { visible: text.length > 0; text: batteryCard.stateLine; color: Theme.muted; Layout.fillWidth: true }
                    TypeText { visible: !!modelData.cycles; text: Theme.text("batteryCycles") + ": " + modelData.cycles; font.pixelSize: Theme.small; Layout.fillWidth: true }
                }
            }
            // the level over the last two days: discharge in ink, charging in the accent
            SectionLabel {
                visible: Shell.hardware.batteryHistory.length > 1
                text: Theme.text("batteryHistory"); detail: "48 h"
                Layout.fillWidth: true
            }
            Canvas {
                id: history
                objectName: "batteryChart"
                visible: Shell.hardware.batteryHistory.length > 1
                Layout.fillWidth: true
                Layout.preferredHeight: 110
                readonly property var points: Shell.hardware.batteryHistory
                onPointsChanged: requestPaint()
                onWidthChanged: requestPaint()
                Accessible.role: Accessible.Chart
                Accessible.name: Theme.text("batteryHistory")
                onPaint: {
                    const ctx = getContext("2d");
                    ctx.reset();
                    const now = Date.now() / 1000, span = 48 * 3600;
                    const x = t => Math.max(0, (t - (now - span)) / span) * width;
                    const y = level => height - 4 - (level / 100) * (height - 8);
                    ctx.strokeStyle = Theme.line;
                    ctx.lineWidth = 1;
                    for (const g of [0, 50, 100]) { ctx.beginPath(); ctx.moveTo(0, y(g)); ctx.lineTo(width, y(g)); ctx.stroke(); }
                    ctx.lineWidth = 2;
                    for (let i = 1; i < points.length; ++i) {
                        const a = points[i - 1], b = points[i];
                        if (b.t - a.t > 3 * 3600) continue;   // a gap: the phone was off
                        ctx.strokeStyle = b.charging ? Theme.accent : Theme.ink;
                        ctx.beginPath(); ctx.moveTo(x(a.t), y(a.level)); ctx.lineTo(x(b.t), y(b.level)); ctx.stroke();
                    }
                }
            }
            // the charge limit: a battery kept below full lasts longer (charge_control_end_threshold)
            SectionLabel { visible: Shell.hardware.chargeLimitAvailable; text: Theme.text("chargeLimit"); detail: Shell.hardware.chargeLimit + "%"; Layout.fillWidth: true }
            RowLayout {
                visible: Shell.hardware.chargeLimitAvailable
                Layout.fillWidth: true
                Repeater {
                    model: [80, 90, 100]
                    delegate: ControlButton {
                        required property int modelData
                        objectName: "charge-limit-" + modelData
                        text: modelData + "%"
                        selected: Shell.hardware.chargeLimit === modelData
                        enabled: Shell.hardware.chargeLimitWritable
                        Layout.fillWidth: true
                        onClicked: Shell.hardware.setChargeLimit(modelData)
                    }
                }
            }
            TypeText {
                visible: Shell.hardware.chargeLimitAvailable
                text: Theme.text(Shell.hardware.chargeLimitWritable ? "chargeLimitHint" : "chargeLimitLocked")
                color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            SectionLabel { text: Theme.text("powerProfile"); Layout.fillWidth: true }
            Repeater {
                model: root.state.profiles || []
                delegate: ControlButton {
                    required property string modelData
                    text: Theme.text(modelData)
                    selected: root.state.activeProfile === modelData
                    Layout.fillWidth: true; enabled: !service.busy
                    onClicked: root.action("powerProfile", {id: modelData})
                }
            }
            TypeText { visible: !root.state.profileAvailable; text: Theme.text("noPowerProfiles"); color: Theme.muted; wrapMode: Text.Wrap; Layout.fillWidth: true }
            TypeText { visible: !!root.state.degraded; text: root.state.degraded || ""; color: Theme.danger; wrapMode: Text.Wrap; Layout.fillWidth: true }
            // Screen timeout and lock: the same power.toml / lock.toml as the Titan lock screen
            SectionLabel { text: Theme.text("screenOffAfter"); Layout.fillWidth: true; Layout.topMargin: 5 }
            Flow {
                Layout.fillWidth: true
                spacing: 6
                Repeater {
                    model: [30, 60, 120, 300, 600, 0]
                    delegate: ControlButton {
                        required property int modelData
                        objectName: "screen-off-" + modelData
                        text: modelData === 0 ? Theme.text("never") : modelData < 60 ? modelData + " " + Theme.text("secondsShort") : modelData / 60 + " " + Theme.text("minutesShort")
                        selected: Shell.powerManager.screenOff === modelData
                        onClicked: Shell.powerManager.setScreenOff(modelData)
                    }
                }
            }
            // a key pressed in the pocket must not light the screen: only Alt by default
            // (titan-gestured holds the keyboard and reads wake_keys from power.toml)
            SectionLabel {
                visible: wakeKeysRow.visible
                text: Theme.text("wakeKeys"); Layout.fillWidth: true; Layout.topMargin: 5
            }
            Flow {
                id: wakeKeysRow
                visible: !!(Shell.device.keyboard && Shell.device.keyboard.physical)
                Layout.fillWidth: true
                spacing: 6
                Repeater {
                    model: ["alt", "any", "power"]
                    delegate: ControlButton {
                        required property string modelData
                        objectName: "wake-keys-" + modelData
                        text: Theme.text("wakeKeys_" + modelData)
                        selected: Shell.powerManager.wakeKeys === modelData
                        onClicked: Shell.powerManager.setWakeKeys(modelData)
                    }
                }
            }
            TypeText {
                visible: wakeKeysRow.visible
                text: Theme.text("wakeKeysHint_" + Shell.powerManager.wakeKeys)
                color: Theme.muted; wrapMode: Text.Wrap; Layout.fillWidth: true
            }
            SectionLabel { text: Theme.text("lockAfter"); Layout.fillWidth: true; Layout.topMargin: 5 }
            Flow {
                Layout.fillWidth: true
                spacing: 6
                Repeater {
                    model: [0, 30, 60, 300, -1]
                    delegate: ControlButton {
                        required property int modelData
                        objectName: "lock-after-" + modelData
                        text: modelData === 0 ? Theme.text("withScreen") : modelData < 0 ? Theme.text("never") : modelData < 60 ? modelData + " " + Theme.text("secondsShort") : modelData / 60 + " " + Theme.text("minutesShort")
                        selected: Shell.powerManager.lockAfter === modelData
                        onClicked: Shell.powerManager.setLockAfter(modelData)
                    }
                }
            }
            // the PIN, the password and the fingerprints have their own section (LOCK-AUTH-spec)
            ControlButton {
                objectName: "openSecurity"
                text: Theme.text("securitySettings") + " · " + Theme.text("protection_" + Shell.powerManager.protection) + "  ›"
                Layout.fillWidth: true
                Layout.topMargin: 5
                onClicked: root.controller.navigate("security")
            }
            ControlButton { text: Theme.text("sessionSettings"); Layout.fillWidth: true; onClicked: root.controller.navigate("session") }
        }
    }
    Component {
        id: localePage
        ColumnLayout {
            spacing: 10
            SettingCard {
                Layout.fillWidth: true
                TypeText { text: Theme.text("timezone") + " / " + (root.state.timezone || "—"); Layout.fillWidth: true }
                ControlButton {
                    text: Theme.text("changeTimezone"); Layout.fillWidth: true; enabled: root.state.available === true && !service.busy
                    onClicked: root.controller.ask("timezone", {}, "timezone", "timezoneHint", [{key: "id", label: Theme.text("timezone"), value: root.state.timezone || "", placeholder: "Europe/Moscow"}])
                }
                ControlButton { text: Theme.text("automaticTime"); selected: root.state.ntp || false; Layout.fillWidth: true; enabled: (root.state.canNtp === true) && !service.busy; onClicked: root.action("ntp", {enabled: !root.state.ntp}) }
                TypeText { text: Theme.text(root.state.synchronized ? "timeSynchronized" : "timeNotSynchronized"); font.pixelSize: Theme.small; color: Theme.muted; Layout.fillWidth: true }
            }
            SectionLabel { text: Theme.text("weatherCity"); Layout.fillWidth: true }
            RowLayout {
                Layout.fillWidth: true
                SettingInput {
                    id: city
                    objectName: "weatherCity"
                    text: Shell.weather.city
                    placeholderText: Theme.text("weatherCityHint")
                    Layout.fillWidth: true
                    onAccepted: Shell.weather.setCity(text)
                }
                ControlButton { text: Theme.text("setCity"); enabled: city.text.trim().length > 0 && !Shell.weather.busy; onClicked: Shell.weather.setCity(city.text) }
            }
            TypeText {
                visible: Shell.weather.error.length > 0
                text: Theme.text(Shell.weather.error)
                color: Theme.danger; font.pixelSize: Theme.small; Layout.fillWidth: true; wrapMode: Text.Wrap
            }
            SectionLabel { text: Theme.text("keyboardLayout"); Layout.fillWidth: true }
            ControlButton {
                visible: Shell.keyboard.available
                text: Theme.text("keyboardSettings") + " · " + Shell.keyboard.layouts.filter(l => l.enabled).map(l => l.name).join(", ")
                Layout.fillWidth: true
                onClicked: root.controller.navigate("keyboard")
            }
            Repeater {
                model: !Shell.keyboard.available && root.state.keyboard ? root.state.keyboard.names || [] : []
                delegate: ControlButton {
                    required property string modelData
                    required property int index
                    Layout.fillWidth: true
                    text: modelData
                    selected: root.state.keyboard.current_idx === index
                    enabled: !service.busy
                    onClicked: root.action("keyboardLayout", {id: String(index)})
                }
            }
            TypeText { visible: !Shell.keyboard.available; text: Theme.text("keyboardSettingsHint"); color: Theme.muted; font.pixelSize: Theme.small; Layout.fillWidth: true; wrapMode: Text.Wrap }
            ControlButton { text: Theme.text("language"); Layout.fillWidth: true; onClicked: root.controller.navigate("appearance") }
        }
    }
    Component {
        id: storagePage
        ColumnLayout {
            spacing: 10
            Repeater {
                model: root.state.disks || []
                delegate: SettingCard {
                    required property var modelData
                    Layout.fillWidth: true
                    TypeText {
                        text: modelData.internal ? Theme.text("internalStorage") : (modelData.name || modelData.path)
                        font.family: Theme.display; font.pixelSize: Theme.title; Layout.fillWidth: true; elide: Text.ElideRight
                    }
                    TypeText {
                        text: Theme.text("storageFree").arg((modelData.free / 1e9).toFixed(1)).arg((modelData.total / 1e9).toFixed(1))
                              + (modelData.internal ? "" : " · " + modelData.path)
                        color: Theme.muted; font.pixelSize: Theme.small; Layout.fillWidth: true; elide: Text.ElideMiddle
                    }
                    Rectangle {
                        Layout.fillWidth: true
                        height: 3
                        color: Theme.line
                        Rectangle { width: parent.width * (1 - modelData.free / modelData.total); height: parent.height; color: Theme.accent }
                    }
                    ControlButton { text: Theme.text("open"); Layout.fillWidth: true; onClicked: { Shell.browse(modelData.internal ? "~" : modelData.path); Shell.openTask("files"); } }
                }
            }
        }
    }
    Component {
        id: defaultsPage
        ColumnLayout {
            spacing: 10
            TypeText { visible: !Shell.deviceSession; text: Theme.text("defaultsScope"); wrapMode: Text.Wrap; font.pixelSize: Theme.small; color: Theme.muted; Layout.fillWidth: true }
            Repeater {
                model: root.state.types || []
                delegate: SettingCard {
                    required property var modelData
                    Layout.fillWidth: true
                    TypeText { text: Theme.text(modelData.label); font.bold: true; Layout.fillWidth: true }
                    SettingChoice {
                        visible: modelData.apps.length > 0
                        Layout.fillWidth: true
                        displayText: currentIndex < 0 ? Theme.text("notChosen") : currentText
                        model: modelData.apps
                        textRole: "name"; valueRole: "id"
                        currentIndex: modelData.apps.findIndex(a => a.id === modelData.current)
                        enabled: modelData.apps.length > 0 && !service.busy
                        onActivated: root.action("defaultApp", {id: currentValue, mime: modelData.mime})
                    }
                    TypeText {
                        visible: modelData.apps.length === 0
                        text: Theme.text("noAppsForType")
                        color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true
                    }
                }
            }
        }
    }
    Component {
        id: sessionPage
        ColumnLayout {
            spacing: 10
            TypeText { text: Theme.text("userAccount") + " / " + (root.state.user || "—"); font.family: Theme.mono; Layout.fillWidth: true }
            TypeText { text: Theme.text("sessionPowerHint"); wrapMode: Text.Wrap; color: Theme.muted; Layout.fillWidth: true }
            Repeater {
                model: [{id: "lock", title: "lockScreen", enabled: root.state.lockAvailable}, {id: "logout", title: "logout", enabled: root.state.compositorAvailable}, {id: "Suspend", title: "suspend", enabled: ["yes", "challenge"].includes(root.state.Suspend)}, {id: "Reboot", title: "reboot", enabled: ["yes", "challenge"].includes(root.state.Reboot)}, {id: "PowerOff", title: "shutdown", enabled: ["yes", "challenge"].includes(root.state.PowerOff)}]
                delegate: ControlButton {
                    required property var modelData
                    text: Theme.text(modelData.title)
                    Layout.fillWidth: true
                    enabled: modelData.enabled === true && !service.busy
                    destructive: ["logout", "Reboot", "PowerOff"].includes(modelData.id)
                    onClicked: root.controller.confirm(modelData.id, {}, modelData.title, modelData.id === "logout" ? "logoutHint" : "sessionPowerHint")
                }
            }
            ControlButton { text: Theme.text("system"); Layout.fillWidth: true; onClicked: Shell.openTask("system") }
            ControlButton { objectName: "welcomeAgain"; text: Theme.text("welcomeAgain"); Layout.fillWidth: true; onClicked: Shell.showWelcome() }
        }
    }
}
