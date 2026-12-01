import QtQuick
import QtCore as QtCore
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs

// Lock & fingerprint (LOCK-AUTH-spec.md §5), laid out as Android's "Security": the screen lock
// (none / PIN / password) and the fingerprints. Nothing secret is kept by the shell: a PIN is
// the account password made of digits, changed through PAM (passwd); switching the lock off
// asks the current PIN first; fingerprints are fprintd's, enrolled after the PIN opens them.
FocusScope {
    id: root
    objectName: "securityRoot"
    property string page: ""            // "" | pinOn | pin | password | none | enroll
    property string confirmDelete: ""
    readonly property var power: Shell.powerManager
    readonly property var fp: Shell.fingerprint
    readonly property bool modalOpen: removeDialog.opened
    function closeDialogs() { if (removeDialog.opened) { removeDialog.close(); return true; } return false; }
    function back() {
        if (page === "enroll" && (fp.state === "enrolling" || fp.state === "unlocking")) { fp.cancel(); return true; }
        if (page.length) { page = ""; power.clearProtectionMessage(); fp.reset(); return true; }
        return false;
    }
    function said(message) { return message ? Theme.text(message) : ""; }
    // a section left in a failed enrollment comes back usable
    Component.onCompleted: { if (fp.state === "failed" || fp.state === "done") fp.reset(); fp.refresh(); }
    Connections {
        target: root.power
        function onProtectionDone(ok) { if (ok && ["pinOn", "pin", "password", "none"].includes(root.page)) root.page = ""; }
    }

    Loader {
        anchors.fill: parent
        sourceComponent: root.page === "enroll" ? enrollPage : root.page.length ? lockPage : mainPage
    }

    // ---------------------------------------------------------------- the overview
    Component {
        id: mainPage
        ScrollView {
            contentWidth: availableWidth
            clip: true
            ColumnLayout {
                width: parent.width - 4
                spacing: 9
                // the old PIN of the previous version: set it again, once (§2)
                SettingCard {
                    visible: root.power.legacyPin
                    Layout.fillWidth: true
                    TypeText { text: Theme.text("pinLegacyTitle"); font.family: Theme.display; font.bold: true; color: Theme.warning; wrapMode: Text.Wrap; Layout.fillWidth: true }
                    TypeText { text: Theme.text("pinLegacyHint"); color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true }
                    ControlButton { objectName: "pinLegacySet"; text: Theme.text("pinSet"); selected: true; Layout.fillWidth: true; onClicked: root.page = "pin" }
                }

                SectionLabel { text: Theme.text("screenLock"); detail: Theme.text("protection_" + root.power.protection); Layout.fillWidth: true }
                Repeater {
                    model: [{id: "none", hint: "lockNoneHint"}, {id: "pin", hint: "lockPinHint"}, {id: "password", hint: "lockPasswordHint"}]
                    delegate: ControlButton {
                        required property var modelData
                        objectName: "lock-" + modelData.id
                        selected: root.power.protection === modelData.id
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.max(Theme.touchTarget + 12, lockText.implicitHeight + 16)
                        // PIN: switched on with the PIN the account already has; changing it is its own button
                        onClicked: if (modelData.id === "pin") root.page = root.power.protection === "pin" && !root.power.legacyPin ? "pin" : "pinOn";
                                   else if (!selected) root.page = modelData.id
                        contentItem: ColumnLayout {
                            id: lockText
                            spacing: 1
                            TypeText {
                                text: Theme.text(modelData.id === "pin" && root.power.protection === "pin" ? "pinChange" : "protection_" + modelData.id)
                                font.family: Theme.display; font.bold: true
                                color: parent.parent.selected ? Theme.selectionInk : Theme.ink
                                Layout.fillWidth: true
                            }
                            TypeText {
                                text: Theme.text(modelData.hint)
                                font.pixelSize: Theme.small
                                color: parent.parent.selected ? Theme.selectionInk : Theme.muted
                                wrapMode: Text.Wrap
                                Layout.fillWidth: true
                            }
                        }
                    }
                }
                ControlButton {
                    objectName: "pinChangeButton"
                    visible: root.power.protection !== "pin" || root.power.legacyPin
                    text: Theme.text(root.power.legacyPin ? "pinSet" : "pinSetNew") + "  ›"
                    enabled: root.power.canChangePin
                    Layout.fillWidth: true
                    onClicked: root.page = "pin"
                }
                TypeText {
                    visible: !root.power.canCheck
                    text: Theme.text("lockNoPam")
                    color: Theme.warning; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }

                // fingerprints: Android's list, the add button, each finger removable
                SectionLabel { text: Theme.text("fingerprints"); detail: String(root.fp.enrolled.length).padStart(2, "0"); Layout.fillWidth: true; Layout.topMargin: 6 }
                TypeText {
                    // no sensor; or a removal that did not happen (the reason)
                    visible: !root.fp.available || (root.fp.state === "idle" && root.fp.error.length > 0)
                    text: Theme.text(root.fp.error || "fpNoService")
                    color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                Repeater {
                    model: root.fp.available ? root.fp.enrolled : []
                    delegate: Item {
                        required property string modelData
                        Layout.fillWidth: true
                        implicitHeight: Theme.touchTarget + 8
                        PanelFrame { anchors.fill: parent; fill: Theme.surface; ink: Theme.line }
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 12
                            anchors.rightMargin: 6
                            spacing: 10
                            Glyph { name: "fingerprint"; color: Theme.accent }
                            TypeText { text: (root.fp.fingerNames[modelData] || modelData); font.family: Theme.display; Layout.fillWidth: true }
                            ControlButton {
                                objectName: "fpRemove-" + modelData
                                text: Theme.text("fpRemove")
                                destructive: true
                                enabled: root.fp.state === "idle"
                                onClicked: { root.confirmDelete = modelData; removeDialog.open(); }
                            }
                        }
                    }
                }
                ControlButton {
                    objectName: "fpAdd"
                    visible: root.fp.available
                    enabled: root.power.protection !== "none" && root.fp.state === "idle" && root.fp.enrolled.length < 10
                    text: "+  " + Theme.text("fpAdd")
                    Layout.fillWidth: true
                    onClicked: { root.fp.reset(); root.page = "enroll"; }
                }
                TypeText {
                    objectName: "fpAddHint"
                    visible: root.fp.available && root.power.protection === "none"
                    text: Theme.text("fpNeedsLock")
                    color: Theme.warning; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                TypeText {
                    visible: root.fp.available
                    text: Theme.text("fpHint")
                    color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }

                // how the PIN is typed: after a swipe up or any key (the lock screen shows no PIN
                // until then): the keyboard alone (just the field), the screen alone, or both
                SectionLabel { text: Theme.text("lockPinInput"); Layout.fillWidth: true; Layout.topMargin: 6 }
                RowLayout {
                    Layout.fillWidth: true
                    Repeater {
                        model: ["keyboard", "screen", "both"]
                        delegate: ControlButton {
                            required property string modelData
                            objectName: "pinInput-" + modelData
                            text: Theme.text("lockPinInput_" + modelData)
                            selected: lockSaved.pinInput === modelData
                            Layout.fillWidth: true
                            onClicked: lockSaved.pinInput = modelData
                        }
                    }
                }
                TypeText { text: Theme.text("lockPinInputHint"); color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true }
                QtCore.Settings { id: lockSaved; category: "lock"; property string pinInput: "both" }

                // the lock screen's look: the desktops' own settings (another desktop keeps them)
                SectionLabel { text: Theme.text("lockLook"); Layout.fillWidth: true; Layout.topMargin: 6 }
                TypeText {
                    visible: root.power.lockLook.available === false
                    text: Theme.text("lockLookUnavailable")
                    color: Theme.warning; font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true
                }
                GridLayout {
                    visible: root.power.lockLook.available === true
                    columns: 2
                    columnSpacing: 8
                    rowSpacing: 6
                    Layout.fillWidth: true
                    Repeater {
                        model: [{key: "clock24", label: "lockClock24"}, {key: "showDate", label: "lockShowDate"},
                                {key: "showWeekday", label: "lockShowWeekday"}, {key: "notifications", label: "lockNotifications"}]
                        delegate: ControlButton {
                            required property var modelData
                            objectName: "lockLook-" + modelData.key
                            text: Theme.text(modelData.label)
                            selected: root.power.lockLook[modelData.key] === true
                            Layout.fillWidth: true
                            onClicked: root.power.setLockLook(modelData.key, !selected)
                        }
                    }
                }
                RowLayout {
                    visible: root.power.lockLook.available === true
                    Layout.fillWidth: true
                    ControlButton {
                        objectName: "lockPictureLook"
                        text: Theme.text("lockPictureLook")
                        selected: !(root.power.lockLook.picture || "").length
                        Layout.fillWidth: true
                        onClicked: root.power.setLockLook("picture", "")
                    }
                    ControlButton {
                        objectName: "lockPictureOwn"
                        text: (root.power.lockLook.picture || "").length ? Theme.text("lockPictureOwn") + " · " + root.power.lockLook.picture.split("/").pop()
                                                                         : Theme.text("lockPictureOwn") + "…"
                        selected: (root.power.lockLook.picture || "").length > 0
                        Layout.fillWidth: true
                        onClicked: lockPicture.open()
                    }
                }
                FileDialog {
                    id: lockPicture
                    title: Theme.text("lockPictureOwn")
                    nameFilters: [Theme.text("pictures") + " (*.png *.jpg *.jpeg *.webp)"]
                    onAccepted: root.power.setLockLook("picture", decodeURIComponent(selectedFile.toString().replace(/^file:\/\//, "")))
                }

                // what the lock screen shows of notifications and music (lock.toml, shared with Titan's lock screen)
                SectionLabel { text: Theme.text("lockScreenShows"); Layout.fillWidth: true; Layout.topMargin: 6 }
                Repeater {
                    model: [{key: "privacy", label: "lockNotificationText", on: !root.power.lockPrivacy},
                            {key: "show_media", label: "lockMedia", on: root.power.lockShowMedia}]
                    delegate: ControlButton {
                        required property var modelData
                        objectName: "lockOption-" + modelData.key
                        text: Theme.text(modelData.label) + " · " + Theme.text(modelData.on ? "on" : "off")
                        selected: modelData.on
                        Layout.fillWidth: true
                        onClicked: root.power.setLockOption(modelData.key, modelData.key === "privacy" ? modelData.on : !modelData.on)
                    }
                }
                ControlButton {
                    text: Theme.text("lockTimingLink")
                    Layout.fillWidth: true
                    Layout.bottomMargin: 4
                    onClicked: Shell.openSettingsSection("power")
                }
            }
        }
    }

    // ---------------------------------------------------------------- PIN / password / off
    Component {
        id: lockPage
        ScrollView {
            contentWidth: availableWidth
            clip: true
            ColumnLayout {
                width: parent.width - 4
                spacing: 9
                readonly property string what: root.page
                RowLayout {
                    Layout.fillWidth: true
                    IconButton { glyph: "back"; text: Theme.text("back"); onClicked: root.back() }
                    TypeText {
                        text: Theme.heading(Theme.text(parent.parent.what === "pinOn" ? "pinOnTitle"
                                                      : parent.parent.what === "pin" ? (root.power.protection === "pin" && !root.power.legacyPin ? "pinChange" : "pinSet")
                                                      : parent.parent.what === "password" ? "protection_password" : "lockOff"))
                        font.family: Theme.display; font.bold: true; font.letterSpacing: Theme.headingSpacing
                        Layout.fillWidth: true
                    }
                }
                TypeText {
                    text: Theme.text(parent.what === "pinOn" ? "pinOnHint" : parent.what === "pin" ? "pinFlowHint" : parent.what === "password" ? "passwordFlowHint" : "lockOffHint")
                    color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                // the current secret: the PIN when there is one (digits), else the account password
                PinField {
                    id: current
                    objectName: "pinCurrent"
                    // switching the PIN on: the account password is the PIN, digits only
                    digits: parent.what === "pinOn" || (root.power.protection === "pin" && !root.power.legacyPin)
                    placeholderText: Theme.text(parent.what === "pinOn" ? "pinAccount" : digits ? "pinCurrent" : "passwordCurrent")
                    Layout.fillWidth: true
                    Component.onCompleted: forceActiveFocus()
                    onAccepted: if (parent.what !== "pin") go.clicked()
                }
                PinField {
                    id: fresh
                    objectName: "pinNew"
                    visible: parent.what === "pin"
                    placeholderText: Theme.text("pinNew")
                    Layout.fillWidth: true
                }
                PinField {
                    id: again
                    objectName: "pinAgain"
                    visible: parent.what === "pin"
                    placeholderText: Theme.text("pinAgain")
                    Layout.fillWidth: true
                    onAccepted: go.clicked()
                }
                // what the new PIN still lacks, as it is typed
                TypeText {
                    readonly property string problem: parent.what !== "pin" || !fresh.text.length ? ""
                        : fresh.text.length < 4 ? "pinTooShort"
                        : again.text.length && again.text !== fresh.text ? "pinMismatch" : ""
                    visible: problem.length > 0
                    text: Theme.text(problem)
                    color: Theme.warning; font.pixelSize: Theme.small
                    Layout.fillWidth: true
                }
                TypeText {
                    visible: root.power.protectionMessage.length > 0
                    text: root.said(root.power.protectionMessage)
                    color: ["pinChanged", "protectionOff", "protectionPasswordOn", "protectionPinOn"].includes(root.power.protectionMessage) ? Theme.success : Theme.danger
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                // what the system said about the sensor's PIN ("changed with the password" / why not)
                TypeText {
                    visible: root.power.protectionDetail.length > 0
                    text: root.power.protectionDetail
                    color: Theme.muted
                    font.pixelSize: Theme.small
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                TypeText {
                    visible: parent.what === "pin" && !root.power.canChangePin
                    text: Theme.text("pinNoPasswd")
                    color: Theme.warning; font.pixelSize: Theme.small; wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
                ControlButton {
                    id: go
                    objectName: "pinApply"
                    text: Theme.text(root.power.protectionBusy ? "settingsWorking" : parent.what === "none" ? "lockOffConfirm" : parent.what === "pinOn" ? "pinOnConfirm" : "apply")
                    selected: parent.what !== "none"
                    destructive: parent.what === "none"
                    enabled: !root.power.protectionBusy && root.power.canCheck
                             && (current.text.length > 0 || (parent.what === "none" && root.power.protection === "none"))
                             && (parent.what !== "pinOn" || current.text.length >= 4)
                             && (parent.what !== "pin" || (fresh.text.length >= 4 && fresh.text === again.text && root.power.canChangePin))
                    Layout.fillWidth: true
                    onClicked: {
                        if (parent.what === "pinOn") root.power.enablePin(current.text);
                        else if (parent.what === "pin") root.power.changePin(current.text, fresh.text);
                        else if (parent.what === "password") root.power.usePassword(current.text);
                        else root.power.removeProtection(current.text);
                        current.text = ""; fresh.text = ""; again.text = "";
                    }
                }
                ControlButton {
                    visible: parent.what === "pinOn"
                    text: Theme.text("pinSetNew") + "  ›"
                    enabled: root.power.canChangePin && !root.power.protectionBusy
                    Layout.fillWidth: true
                    onClicked: { root.power.clearProtectionMessage(); root.page = "pin"; }
                }
            }
        }
    }

    // ---------------------------------------------------------------- enrolling a finger
    Component {
        id: enrollPage
        ColumnLayout {
            spacing: 8
            property string chosen: root.fp.finger.length && root.fp.state !== "idle" ? root.fp.finger
                                  : root.fp.fingers.find(f => !root.fp.enrolled.includes(f)) || ""
            readonly property bool running: root.fp.state === "enrolling" || root.fp.state === "unlocking"
            readonly property bool picking: root.fp.state === "idle"
            RowLayout {
                Layout.fillWidth: true
                IconButton { glyph: "back"; text: Theme.text("back"); onClicked: root.back() }
                TypeText {
                    text: Theme.heading(Theme.text("fpAdd"))
                    font.family: Theme.display; font.bold: true; font.letterSpacing: Theme.headingSpacing
                    Layout.fillWidth: true
                }
                TypeText {
                    visible: root.fp.stages > 0 && !parent.parent.picking
                    text: String(root.fp.stage).padStart(2, "0") + " / " + String(root.fp.stages).padStart(2, "0")
                    font.family: Theme.mono; color: Theme.muted
                }
            }
            // which finger, and the PIN that opens the enrollment
            ColumnLayout {
                visible: parent.picking
                Layout.fillWidth: true
                spacing: 8
                TypeText { text: Theme.text("fpChooseFinger"); color: Theme.muted; font.pixelSize: Theme.small; wrapMode: Text.Wrap; Layout.fillWidth: true }
                Flow {
                    Layout.fillWidth: true
                    spacing: 6
                    Repeater {
                        model: root.fp.fingers.filter(f => !root.fp.enrolled.includes(f))
                        delegate: ControlButton {
                            required property string modelData
                            objectName: "fpFinger-" + modelData
                            text: (root.fp.fingerNames[modelData] || modelData)
                            selected: parent.parent.parent.chosen === modelData
                            onClicked: parent.parent.parent.chosen = modelData
                        }
                    }
                }
                PinField {
                    id: enrollPin
                    objectName: "fpPin"
                    visible: root.fp.needsUnlock
                    digits: root.power.protection === "pin" && !root.power.legacyPin
                    placeholderText: Theme.text(digits ? "pinCurrent" : "passwordCurrent")
                    Layout.fillWidth: true
                    onAccepted: start.clicked()
                }
                ControlButton {
                    id: start
                    objectName: "fpStart"
                    text: Theme.text("fpStart")
                    selected: true
                    enabled: parent.parent.chosen.length > 0 && (!root.fp.needsUnlock || enrollPin.text.length > 0)
                    Layout.fillWidth: true
                    onClicked: { root.fp.enroll(parent.parent.chosen, enrollPin.text); enrollPin.text = ""; }
                }
            }
            // the print fills as the sensor takes it
            FingerprintArt {
                id: art
                objectName: "fpArt"
                visible: !parent.picking
                Layout.alignment: Qt.AlignHCenter
                Layout.fillHeight: true
                Layout.preferredWidth: Math.min(parent.width, 220)
                Layout.preferredHeight: 240
                progress: root.fp.stages > 0 ? Math.min(1, root.fp.stage / root.fp.stages) : 0
                mode: root.fp.state === "done" ? "done" : parent.running ? "waiting" : "idle"
            }
            TypeText {
                id: line
                objectName: "fpLine"
                visible: !parent.picking
                readonly property string key: root.fp.state === "unlocking" ? "fpUnlocking"
                    : root.fp.state === "done" ? "fpCompleted"
                    : root.fp.state === "failed" ? (root.fp.error || "fpEnrollFailed")
                    : root.fp.status || "fpTouch"
                text: { const t = Theme.text(key); return t.indexOf("%1") >= 0 ? t.replace("%1", (root.fp.fingerNames[root.fp.finger] || root.fp.finger)) : t; }
                color: root.fp.state === "failed" ? Theme.danger : root.fp.state === "done" ? Theme.success : Theme.ink
                font.family: Theme.display
                font.pixelSize: Theme.title
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                Layout.fillWidth: true
                // a retry status shakes the print
                onKeyChanged: if (["fpRetry", "fpTooShort", "fpNotCentered", "fpRemoveRetry"].includes(key)) art.miss()
            }
            TypeText {
                visible: parent.running
                text: Theme.text("fpLiftHint")
                color: Theme.muted; font.pixelSize: Theme.small
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            RowLayout {
                visible: !parent.picking
                Layout.fillWidth: true
                spacing: 6
                ControlButton {
                    visible: parent.parent.running
                    objectName: "fpCancel"
                    text: Theme.text("cancel")
                    Layout.fillWidth: true
                    onClicked: root.fp.cancel()
                }
                ControlButton {
                    visible: root.fp.state === "done" || root.fp.state === "failed"
                    objectName: "fpAgain"
                    text: Theme.text(root.fp.state === "done" ? "fpAddAnother" : "fpTryAgain")
                    Layout.fillWidth: true
                    onClicked: root.fp.reset()
                }
                ControlButton {
                    visible: root.fp.state === "done" || root.fp.state === "failed"
                    objectName: "fpDone"
                    text: Theme.text("shadeDone")
                    selected: true
                    Layout.fillWidth: true
                    onClicked: { root.fp.reset(); root.page = ""; }
                }
            }
        }
    }

    // removing a finger: asked once, as Android does
    GlitchPopup {
        id: removeDialog
        objectName: "fpRemoveDialog"
        parent: root
        anchors.centerIn: parent
        width: Math.min(360, root.width - 20)
        height: removeColumn.implicitHeight + padding * 2
        modal: true
        focus: true
        padding: 16
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        Column {
            id: removeColumn
            width: parent.width
            spacing: 10
            TypeText { text: Theme.text("fpRemoveAsk").replace("%1", (root.fp.fingerNames[root.confirmDelete] || root.confirmDelete)); width: parent.width; wrapMode: Text.Wrap; font.family: Theme.display }
            Row {
                width: parent.width
                spacing: 6
                ControlButton { text: Theme.text("cancel"); width: (parent.width - 6) / 2; onClicked: removeDialog.close() }
                ControlButton {
                    objectName: "fpRemoveConfirm"
                    text: Theme.text("fpRemove"); destructive: true; width: (parent.width - 6) / 2
                    onClicked: { root.fp.remove(root.confirmDelete); removeDialog.close(); }
                }
            }
        }
        background: PanelFrame { ink: Theme.accent; fill: Theme.bg }
    }
}
