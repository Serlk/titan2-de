import QtQuick
import QtQuick.Layouts

// A new notification, under the panel (a layer-shell window of the shell, main.cpp):
// it arrives through the scan beam; sideways swipes dismiss it, a swipe up puts it away into
// the shade (it stays there), a tap runs its default action — or opens its picture (a
// screenshot) — or opens the shade. A screenshot shows its thumbnail.
Window {
    id: banner
    objectName: "bannerWindow"
    color: "transparent"
    width: 720
    height: 104
    readonly property var item: Shell.notifications.bannerItem
    property var shown: ({})                  // what is on screen (it stays while it leaves)
    visible: !!shown.id || leaving.running
    onItemChanged: {
        if (item.id && !Shell.shadeOpen) {
            leaving.stop();
            const fresh = item.id !== shown.id;
            shown = item;
            card.x = 0; card.y = 0; card.opacity = 1;
            if (fresh) { arrive.enter(); title.play(); }
        } else if (shown.id && !leaving.running) {
            leaving.out(0, -height);           // timed out or read elsewhere: up and away
        }
    }
    Connections {
        target: Shell
        function onShadeChanged() { if (Shell.shadeOpen && banner.shown.id) leaving.out(0, -banner.height); }
    }

    // out of the way: sideways (dismissed) or up (put away), then gone
    ParallelAnimation {
        id: leaving
        property real toX: 0
        property real toY: 0
        function out(x, y) { toX = x; toY = y; restart(); }
        NumberAnimation { target: card; property: "x"; to: leaving.toX; duration: Shell.motion ? 160 : 0; easing.type: Easing.InQuad }
        NumberAnimation { target: card; property: "y"; to: leaving.toY; duration: Shell.motion ? 160 : 0; easing.type: Easing.InQuad }
        NumberAnimation { target: card; property: "opacity"; to: 0; duration: Shell.motion ? 160 : 0 }
        onFinished: banner.shown = ({})
    }

    // the gestures live on a layer that stays put: the card follows the finger above it
    Item {
        anchors.fill: parent
        Accessible.role: Accessible.AlertMessage
        Accessible.name: (banner.shown.app || "") + ": " + (banner.shown.summary || "")
        Accessible.description: banner.shown.body || ""
        TapHandler {
            onTapped: {
                const n = banner.shown;
                const preferred = (n.actions || []).find(a => a.id === "default");
                if (preferred) Shell.notifications.invoke(n.id, preferred.id);
                else if (n.image) Qt.openUrlExternally(n.image);
                else Shell.shadeOpen = true;
                Shell.notifications.hideBanner();
            }
        }
        // follows the finger; let go far enough sideways — dismissed, up — put away
        DragHandler {
            id: drag
            target: null
            dragThreshold: 10
            onActiveTranslationChanged: if (active) {
                card.x = activeTranslation.x;
                card.y = Math.min(0, activeTranslation.y);
                card.opacity = 1 - Math.min(0.7, Math.abs(activeTranslation.x) / card.width + Math.max(0, -activeTranslation.y) / card.height * 0.5);
            }
            onActiveChanged: {
                if (active) return;
                const id = banner.shown.id;
                if (Math.abs(card.x) > card.width * 0.25) {
                    leaving.out(card.x > 0 ? card.width : -card.width, 0);
                    Shell.notifications.dismiss(id);
                } else if (card.y < -24) {
                    leaving.out(0, -banner.height);
                    Shell.notifications.hideBanner();
                } else {
                    snap.restart();
                }
            }
        }
    }

    Item {
        id: card
        objectName: "bannerCard"
        width: parent.width
        height: parent.height - 8
        Glitch { id: arrive; event: true; target: card; duration: 360 }
        PanelFrame { anchors.fill: parent; role: "focus"; ink: Theme.accent; fill: Theme.bg }
        // a starred contact: three heartbeats of the frame, recognisable without reading
        PanelFrame {
            id: favoritePulse
            anchors.fill: parent
            anchors.margins: -3
            role: "panel"
            ink: Theme.accent
            opacity: 0
            visible: banner.shown.favorite === true
            SequentialAnimation on opacity {
                running: favoritePulse.visible && Shell.motion && Shell.infoEffects !== false
                loops: 3
                NumberAnimation { to: 1; duration: 110 }
                NumberAnimation { to: 0.2; duration: 140 }
                NumberAnimation { to: 1; duration: 110 }
                NumberAnimation { to: 0; duration: 420 }
            }
        }
        Rectangle { x: 0; y: 0; width: 3; height: parent.height; color: Theme.accent }   // the signal bar
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 14
            anchors.rightMargin: 10
            anchors.topMargin: 8
            anchors.bottomMargin: 8
            spacing: 12
            ColumnLayout {
                spacing: 2
                Layout.fillWidth: true
                RowLayout {
                    spacing: 8
                    Layout.fillWidth: true
                    TypeText { text: Theme.heading(banner.shown.app || ""); font.family: Theme.mono; font.pixelSize: Theme.small; color: Theme.accent; elide: Text.ElideRight; Layout.maximumWidth: 260 }
                    TypeText { text: banner.shown.time || ""; font.family: Theme.mono; font.pixelSize: Theme.small; color: Theme.muted }
                    Item { Layout.fillWidth: true }
                }
                Decode {
                    id: title
                    source: banner.shown.summary || ""
                    font.family: Theme.display
                    color: Theme.ink
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
                TypeText {
                    text: banner.shown.body || ""
                    visible: text.length > 0
                    color: Theme.muted
                    font.pixelSize: Theme.small
                    elide: Text.ElideRight
                    maximumLineCount: 1
                    Layout.fillWidth: true
                }
            }
            // the picture: a screenshot's thumbnail
            Item {
                visible: !!banner.shown.image
                Layout.preferredWidth: 72
                Layout.preferredHeight: 72
                Image {
                    anchors.fill: parent
                    anchors.margins: 2
                    source: banner.shown.image || ""
                    sourceSize: Qt.size(144, 144)
                    fillMode: Image.PreserveAspectCrop
                    asynchronous: true
                }
                Rectangle { anchors.fill: parent; color: "transparent"; border.color: Theme.accent; border.width: 1 }
            }
        }
        ParallelAnimation {
            id: snap
            NumberAnimation { target: card; property: "x"; to: 0; duration: 140; easing.type: Easing.OutExpo }
            NumberAnimation { target: card; property: "y"; to: 0; duration: 140; easing.type: Easing.OutExpo }
            NumberAnimation { target: card; property: "opacity"; to: 1; duration: 140 }
        }
    }
}
