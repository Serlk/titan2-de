import QtQuick
import QtQuick.Layouts

Item {
    id: card
    default property alias contents: column.data
    implicitHeight: column.implicitHeight + 24
    implicitWidth: 300
    PanelFrame { anchors.fill: parent; fill: Theme.surface; ink: Theme.line }
    ColumnLayout {
        id: column
        x: 12
        y: 12
        width: parent.width - 24
        spacing: 8
    }
}
