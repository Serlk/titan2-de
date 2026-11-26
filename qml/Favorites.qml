import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

FocusScope {
    id: root

    property int selection: 0
    readonly property var current: Shell.favorites[Shell.favoriteSlot]

    function focusSearch() {
        search.forceActiveFocus();
    }

    function move(delta) {
        selection = Math.max(0, Math.min(Shell.results.length - 1, selection + delta));
        catalog.positionViewAtIndex(selection, ListView.Contain);
    }

    function assign() {
        if (selection >= 0 && selection < Shell.results.length)
            Shell.assignFavorite(Shell.favoriteSlot, Shell.results[selection].id);

    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 8

        SectionLabel {
            Layout.fillWidth: true
            text: Theme.text("selectSlot")
            detail: "Ctrl+1…6"
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 4

            Repeater {
                model: Shell.favorites

                delegate: ControlButton {
                    required property var modelData
                    required property int index

                    objectName: "favoriteSlot-" + index
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    implicitHeight: 52
                    selected: Shell.favoriteSlot === index
                    Accessible.name: String(index + 1) + " · " + modelData.name
                    onClicked: {
                        Shell.favoriteSlot = index;
                        root.focusSearch();
                    }

                    contentItem: Column {
                        spacing: 5

                        TypeText {
                            width: parent.width
                            horizontalAlignment: Text.AlignHCenter
                            text: String(index + 1).padStart(2, "0")
                            font.family: Theme.mono
                            font.pixelSize: Theme.small
                            color: Shell.favoriteSlot === index ? Theme.selectionInk : Theme.accent
                        }

                        TypeText {
                            width: parent.width
                            horizontalAlignment: Text.AlignHCenter
                            text: modelData.name
                            font.pixelSize: Theme.small
                            color: Shell.favoriteSlot === index ? Theme.selectionInk : Theme.ink
                        }

                    }

                }

            }

        }

        RowLayout {
            Layout.fillWidth: true

            TypeText {
                Layout.fillWidth: true
                text: Theme.text("currentSlot") + " / " + root.current.name
                color: root.current.available ? Theme.muted : Theme.danger
                font.family: Theme.mono
                font.pixelSize: Theme.small
            }

            ControlButton {
                objectName: "restoreFavorite"
                text: Theme.text("restoreSlot")
                onClicked: Shell.resetFavorite(Shell.favoriteSlot)
            }

        }

        TypeText {
            Layout.fillWidth: true
            text: Theme.text("favoriteHelp")
            wrapMode: Text.Wrap
            color: Theme.muted
            font.pixelSize: Theme.small
        }

        TextField {
            id: search

            objectName: "favoriteSearch"
            Layout.fillWidth: true
            implicitHeight: 36
            text: Shell.query
            placeholderText: Theme.text("search")
            placeholderTextColor: Theme.muted
            color: Theme.ink
            selectedTextColor: Theme.selectionInk
            selectionColor: Theme.selected
            font.family: Theme.mono
            font.pixelSize: Theme.normal
            selectByMouse: true
            onTextEdited: {
                root.selection = 0;
                Shell.query = text;
            }
            Keys.onDownPressed: root.move(1)
            Keys.onUpPressed: root.move(-1)
            onAccepted: root.assign()
            Accessible.name: Theme.text("search")

            background: PanelFrame {
                role: search.activeFocus ? "focus" : "panel"
                ink: search.activeFocus ? Theme.accent : Theme.line
            }

        }

        SectionLabel {
            Layout.fillWidth: true
            text: Theme.text("chooseFavorite").arg(Shell.favoriteSlot + 1)
        }

        ListView {
            id: catalog

            objectName: "favoriteCatalog"
            Layout.fillWidth: true
            Layout.fillHeight: true
            model: Shell.results
            clip: true
            reuseItems: true
            boundsBehavior: Flickable.StopAtBounds

            TypeText {
                anchors.centerIn: parent
                text: Shell.appsLoading ? Theme.text("loadingApps") : Theme.text("noResults")
                color: Theme.muted
                visible: catalog.count === 0
            }

            ScrollBar.vertical: ScrollBar {
                policy: ScrollBar.AsNeeded
            }

            delegate: Item {
                required property var modelData
                required property int index
                readonly property bool highlighted: root.selection === index
                readonly property bool assigned: root.current.id === modelData.id

                width: catalog.width
                height: 48

                PanelFrame {
                    anchors.fill: parent
                    anchors.bottomMargin: 2
                    visible: parent.highlighted
                    role: "focus"
                    fill: Theme.selected
                    ink: Theme.accent
                }

                Glyph {
                    x: 10
                    anchors.verticalCenter: parent.verticalCenter
                    name: modelData.icon
                    color: parent.highlighted ? Theme.selectionInk : Theme.ink
                }

                Column {
                    x: 42
                    width: parent.width - 65
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 3

                    TypeText {
                        width: parent.width
                        text: modelData.name + (parent.parent.assigned ? " · " + Theme.text("assigned") : "")
                        font.family: Theme.display
                        color: parent.parent.highlighted ? Theme.selectionInk : Theme.ink
                    }

                    TypeText {
                        width: parent.width
                        text: modelData.kind === "external" ? Theme.text(Shell.sessionMode ? "sessionWindow" : "externalWindow") : modelData.detail
                        font.pixelSize: Theme.small
                        color: parent.parent.highlighted ? Theme.selectionInk : Theme.muted
                    }

                }

                TapHandler {
                    onTapped: {
                        root.selection = index;
                        root.assign();
                    }
                }

            }

        }

    }

    Connections {
        function onSearchChanged() {
            root.selection = Math.max(0, Math.min(root.selection, Shell.results.length - 1));
        }

        target: Shell
    }

}
