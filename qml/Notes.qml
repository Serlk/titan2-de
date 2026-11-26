import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

FocusScope {
    ColumnLayout {
        anchors.fill: parent
        spacing: 8
        RowLayout {
            Layout.fillWidth: true
            TypeText {
                text: Theme.text("localNotes")
                font.family: Theme.mono
                font.pixelSize: Theme.small
                Layout.fillWidth: true
            }
            TypeText {
                text: Theme.text(Shell.noteStatus)
                color: Shell.noteStatus === "saveFailed" ? Theme.danger : Theme.muted
                font.pixelSize: Theme.small
            }
        }
        PanelFrame {
            Layout.fillWidth: true
            Layout.fillHeight: true
            ScrollView {
                anchors.fill: parent
                anchors.margins: 10
                TextArea {
                    id: editor
                    objectName: "noteEditor"
                    focus: true
                    text: Shell.note
                    placeholderText: Theme.text("notePlaceholder")
                    placeholderTextColor: Theme.muted
                    color: Theme.ink
                    selectedTextColor: Theme.selectionInk
                    selectionColor: Theme.selected
                    font.family: Theme.mono
                    font.pixelSize: Theme.normal
                    wrapMode: TextEdit.Wrap
                    selectByMouse: true
                    background: Item {}
                    onTextChanged: if (text !== Shell.note)
                        Shell.note = text
                    Component.onCompleted: forceActiveFocus()
                    Accessible.name: Theme.text("notes")
                }
            }
        }
    }
}
