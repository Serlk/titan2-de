import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

GlitchPopup {
    id: panel
    objectName: "fieldControls"
    property var previousFocus: null
    readonly property bool everyday: !Shell.texture && !Shell.motion
    readonly property bool signal: Shell.texture && Shell.motion
    signal settingsRequested()

    width: Math.min(520, parent.width - 24)
    height: Math.min(parent.height - 24, contents.implicitHeight + padding * 2)
    x: (parent.width - width) / 2
    y: parent.height - height - 12
    padding: 16
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    onAboutToShow: previousFocus = panel.parent.Window.window.activeFocusItem
    onOpened: closeButton.forceActiveFocus()
    onClosed: {
        if (previousFocus)
            previousFocus.forceActiveFocus();
        previousFocus = null;
    }

    background: PanelFrame {
        fill: Theme.bg
        ink: Theme.accent
        role: "focus"
    }

    contentItem: ScrollView {
        id: controlsScroll
        clip: true
        contentWidth: availableWidth

        ColumnLayout {
            id: contents
            width: controlsScroll.availableWidth
            spacing: 10

            RowLayout {
                Layout.fillWidth: true
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 3
                    TypeText {
                        text: Theme.text("fieldControls")
                        font.family: Theme.display
                        font.pixelSize: Theme.title
                        font.bold: true
                        Layout.fillWidth: true
                    }
                    TypeText {
                        text: Shell.power + " · " + Theme.text(Shell.sessionMode ? Shell.compositorState : "localSession")
                        font.family: Theme.mono
                        font.pixelSize: Theme.small
                        color: Theme.muted
                        Layout.fillWidth: true
                    }
                }
                IconButton {
                    id: closeButton
                    objectName: "closeFieldControls"
                    glyph: "close"
                    text: Theme.text("close")
                    onClicked: panel.close()
                }
            }

            SectionLabel {
                text: Theme.text("displayMode")
                detail: "01"
                Layout.fillWidth: true
            }

            RowLayout {
                Layout.fillWidth: true
                ControlButton {
                    objectName: "everydayMode"
                    text: Theme.text("everydayMode")
                    selected: panel.everyday
                    Layout.fillWidth: true
                    onClicked: {
                        Shell.texture = false;
                        Shell.motion = false;
                    }
                }
                ControlButton {
                    objectName: "signalMode"
                    text: Theme.text("signalMode")
                    selected: panel.signal
                    Layout.fillWidth: true
                    onClicked: {
                        Shell.texture = true;
                        Shell.motion = true;
                    }
                }
            }

            TypeText {
                text: Theme.text(panel.everyday ? "everydayHint" : panel.signal ? "signalHint" : "customModeHint")
                color: Theme.muted
                font.pixelSize: Theme.small
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }

            RowLayout {
                Layout.fillWidth: true
                ControlButton {
                    objectName: "quickTexture"
                    text: Theme.text("texture") + " · " + Theme.text(Shell.texture ? "on" : "off")
                    selected: Shell.texture
                    Layout.fillWidth: true
                    onClicked: Shell.texture = !Shell.texture
                }
                ControlButton {
                    objectName: "quickMotion"
                    text: Theme.text("motion") + " · " + Theme.text(Shell.motion ? "on" : "off")
                    selected: Shell.motion
                    Layout.fillWidth: true
                    onClicked: Shell.motion = !Shell.motion
                }
            }

            SectionLabel {
                text: Theme.heading(Theme.text("fontSize"))
                detail: "02"
                Layout.fillWidth: true
            }

            RowLayout {
                Layout.fillWidth: true
                Repeater {
                    model: [0.85, 1, 1.2]
                    delegate: ControlButton {
                        required property real modelData
                        objectName: "quickText-" + Math.round(modelData * 100)
                        text: Math.round(modelData * 100) + "%"
                        selected: Math.abs(Shell.textScale - modelData) < 0.01
                        Layout.fillWidth: true
                        onClicked: Shell.textScale = modelData
                    }
                }
            }

            ControlButton {
                objectName: "fieldPower"
                text: Theme.text("powerMenu") + " ⏻"
                Layout.fillWidth: true
                onClicked: {
                    panel.close();
                    Shell.powerManager.openMenu();
                }
            }
            ControlButton {
                objectName: "fieldAllSettings"
                text: Theme.text("allSettings") + " →"
                Layout.fillWidth: true
                onClicked: {
                    panel.close();
                    panel.settingsRequested();
                }
            }
        }
    }
}
