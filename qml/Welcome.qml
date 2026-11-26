import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The first start: language, a theme, the network, the SIM's PIN, how the screen locks, and
// how this device is driven (its keys and gestures, from the device profile). Every step can
// be skipped and everything is in Settings later; the guide can be run again from Session.
FocusScope {
    id: root
    objectName: "welcome"
    readonly property bool hasKeys: !!(Shell.device.keys && Shell.device.keys.back)
    readonly property bool hasKeyboard: !!(Shell.device.keyboard && Shell.device.keyboard.physical)
    readonly property bool simLocked: Shell.phoneEnabled && Shell.modem.available
                                      && Shell.modem.lines.some(l => l && l.present && l.unlock.length > 0)
    readonly property var steps: ["hello", "look", "network"].concat(simLocked ? ["sim"] : []).concat(["lock", "keys", "done"])
    property int step: 0
    readonly property string current: steps[Math.min(step, steps.length - 1)]
    function next() { if (step < steps.length - 1) { step++; tear.enter(); } else Shell.finishSetup(); }
    function previous() { if (step > 0) { step--; tear.enter(); } }
    Keys.onEscapePressed: previous()

    Rectangle { anchors.fill: parent; color: Theme.bg }
    Glitch { id: tear; target: body; duration: 320 }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 16
        spacing: 10

        // where we are: one mark per step
        RowLayout {
            Layout.fillWidth: true
            spacing: 4
            Repeater {
                model: root.steps.length
                delegate: Rectangle {
                    required property int index
                    Layout.fillWidth: true
                    height: 4
                    color: index <= root.step ? Theme.accent : Theme.line
                }
            }
        }
        TypeText {
            text: Theme.heading(Theme.text("welcome_" + root.current))
            font.family: Theme.display
            font.pixelSize: Theme.title * 1.6
            font.bold: true
            font.letterSpacing: Theme.headingSpacing
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
        TypeText {
            text: Theme.text("welcomeHint_" + root.current)
            color: Theme.muted
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }

        Loader {
            id: body
            Layout.fillWidth: true
            Layout.fillHeight: true
            sourceComponent: ({hello: hello, look: look, network: network, sim: sim, lock: lockStep, keys: keys, done: done})[root.current]
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            ControlButton {
                objectName: "welcomeBack"
                visible: root.step > 0
                text: Theme.text("back")
                Layout.fillWidth: true
                onClicked: root.previous()
            }
            ControlButton {
                objectName: "welcomeSkip"
                visible: root.current !== "done" && root.current !== "hello"
                text: Theme.text("welcomeSkip")
                Layout.fillWidth: true
                onClicked: root.next()
            }
            ControlButton {
                objectName: "welcomeNext"
                text: Theme.text(root.current === "done" ? "welcomeStart" : "welcomeNext")
                selected: true
                Layout.fillWidth: true
                onClicked: root.next()
            }
        }
    }

    Component {
        id: hello
        ColumnLayout {
            spacing: 10
            Item { Layout.fillHeight: true }
            TypeText {
                text: Shell.device.name ? Shell.device.name : ""
                visible: text.length > 0
                color: Theme.accent
                font.family: Theme.mono
                Layout.alignment: Qt.AlignHCenter
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                ControlButton { objectName: "welcome-en"; text: "English"; selected: Shell.language === "en"; Layout.fillWidth: true; Layout.preferredHeight: 64; onClicked: Shell.language = "en" }
                ControlButton { objectName: "welcome-ru"; text: "Русский"; selected: Shell.language === "ru"; Layout.fillWidth: true; Layout.preferredHeight: 64; onClicked: Shell.language = "ru" }
            }
            Item { Layout.fillHeight: true }
        }
    }

    Component {
        id: look
        ScrollView {
            contentWidth: availableWidth
            clip: true
            GridLayout {
                width: parent.width - 4
                columns: 2
                columnSpacing: 6
                rowSpacing: 6
                Repeater {
                    model: Shell.looks.all.filter(l => ["everyday", "sun", "terminal", "clear"].includes(l.id))
                    delegate: LookCard {
                        required property var modelData
                        objectName: "welcomeLook-" + modelData.id
                        look: modelData
                        Layout.fillWidth: true
                        Layout.preferredWidth: 10
                        onPicked: Shell.applyLook(modelData.id)
                    }
                }
            }
        }
    }

    Component { id: network; Settings { fixedSection: "network" } }
    Component { id: sim; Settings { fixedSection: "mobile" } }

    Component {
        id: lockStep
        ColumnLayout {
            spacing: 8
            property string method: Shell.powerManager.protection
            Repeater {
                model: ["none", "pin", "password"]
                delegate: ControlButton {
                    required property string modelData
                    objectName: "welcomeLock-" + modelData
                    text: Theme.text("protection_" + modelData) + " · " + Theme.text("welcomeLock_" + modelData)
                    selected: parent.method === modelData
                    Layout.fillWidth: true
                    onClicked: parent.method = modelData
                }
            }
            // a PIN is the account password of digits: the account password confirms the change
            PinField {
                id: account
                objectName: "welcomeAccount"
                visible: parent.method !== Shell.powerManager.protection
                digits: Shell.powerManager.protection === "pin" && !Shell.powerManager.legacyPin
                placeholderText: Theme.text(digits ? "pinCurrent" : "passwordCurrent")
                Layout.fillWidth: true
            }
            PinField {
                id: pin
                objectName: "welcomePin"
                visible: parent.method === "pin" && parent.method !== Shell.powerManager.protection
                placeholderText: Theme.text("welcomePinHint")
                Layout.fillWidth: true
            }
            ControlButton {
                visible: parent.method !== Shell.powerManager.protection
                text: Theme.text(Shell.powerManager.protectionBusy ? "settingsWorking" : "apply")
                selected: true
                enabled: !Shell.powerManager.protectionBusy && (Shell.powerManager.protection === "none" ? true : account.text.length > 0)
                         && (parent.method !== "pin" || pin.text.length === 0 || pin.text.length >= 4)
                Layout.fillWidth: true
                onClicked: {
                    if (parent.method === "pin" && !pin.text.length) Shell.powerManager.enablePin(account.text);
                    else if (parent.method === "pin") Shell.powerManager.changePin(account.text, pin.text);
                    else if (parent.method === "password") Shell.powerManager.usePassword(account.text);
                    else Shell.powerManager.removeProtection(account.text);
                    account.text = ""; pin.text = "";
                }
            }
            TypeText {
                visible: Shell.powerManager.protectionMessage.length > 0
                text: Theme.text(Shell.powerManager.protectionMessage)
                color: ["pinChanged", "protectionOff", "protectionPasswordOn", "protectionPinOn"].includes(Shell.powerManager.protectionMessage) ? Theme.success : Theme.danger
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            TypeText {
                visible: root.hasKeyboard && !!(Shell.device.keyboard && Shell.device.keyboard.pinLetters)
                text: Theme.text("welcomePinLetters")
                color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            Item { Layout.fillHeight: true }
        }
    }

    // how this device is driven: its own keys first, then what works everywhere
    Component {
        id: keys
        ScrollView {
            contentWidth: availableWidth
            clip: true
            ColumnLayout {
                width: parent.width - 4
                spacing: 6
                Repeater {
                    model: (root.hasKeys ? [
                        {sign: Shell.device.keys.back, key: "welcomeKeyBack"},
                        {sign: Shell.device.keys.home, key: "welcomeKeyHome"}] : []).concat([
                        {sign: "⏻", key: "welcomeKeyPower"},
                        {sign: "↓", key: "welcomeGestureShade"},
                        {sign: "⇤", key: "welcomeGestureBack"},
                        {sign: "↑", key: "welcomeGestureHome"}]).concat(root.hasKeyboard ? [
                        {sign: "abc", key: "welcomeTypeSearch"},
                        {sign: "=", key: "welcomeTypeCommands"}] : []).concat(
                        Shell.device.gestures && Shell.device.gestures.keyboardSurface ? [{sign: "⌨", key: "welcomeKeyboardSurface"}] : [])
                    delegate: Item {
                        required property var modelData
                        Layout.fillWidth: true
                        implicitHeight: Math.max(48, row.implicitHeight + 12)
                        PanelFrame { anchors.fill: parent; fill: Theme.surface; ink: Theme.line }
                        RowLayout {
                            id: row
                            x: 10
                            width: parent.width - 20
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 12
                            TypeText {
                                text: modelData.sign
                                color: Theme.accent
                                font.family: Theme.mono
                                font.bold: true
                                horizontalAlignment: Text.AlignHCenter
                                Layout.preferredWidth: 44
                            }
                            TypeText {
                                text: Theme.text(modelData.key)
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                        }
                    }
                }
            }
        }
    }

    Component {
        id: done
        ColumnLayout {
            spacing: 8
            Item { Layout.fillHeight: true }
            TypeText {
                text: Theme.text("welcomeDoneHint2")
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
                Layout.fillWidth: true
            }
            Item { Layout.fillHeight: true }
        }
    }
}
