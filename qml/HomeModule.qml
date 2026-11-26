import QtQuick

// A home-channel module: a framed panel with a tab caption and a counter, as the sections
// of the deck, holding live content.
Item {
    id: module
    property string title: ""
    property string detail: ""
    default property alias content: body.data
    signal activated()
    Accessible.role: Accessible.Button
    Accessible.name: module.title + (module.detail.length ? " · " + module.detail : "")
    Accessible.onPressAction: module.activated()

    PanelFrame {
        anchors.fill: parent
        anchors.topMargin: 10
        role: "panel"
        ink: tap.pressed ? Theme.accent : Theme.line
        fill: Theme.surface
    }
    SectionLabel {
        x: 8
        width: parent.width - 16
        text: module.title
        detail: module.detail
    }
    Item {
        id: body
        anchors.fill: parent
        anchors.topMargin: 28
        anchors.margins: 10
    }
    TapHandler {
        id: tap
        onTapped: module.activated()
    }
}
