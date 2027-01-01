import QtQuick
import QtQuick.Controls.Basic
import Kaiku.Native

// Files and folders dragged in from the file manager: their songs go to the end of the queue (and start
// by themselves when nothing is playing).
DropArea {
    id: root

    enabled: !Platform.isMobile
    onDropped: (drop) => {
        if (drop.hasUrls)
            FileOpener.addToQueue(drop.urls.map(u => u.toString()))
        drop.accepted = drop.hasUrls
    }
    Rectangle {
        objectName: "fileDropHint"
        anchors.fill: parent
        anchors.margins: 6
        visible: root.containsDrag
        radius: Theme.radiusL
        color: Theme.alpha(Theme.primary, 0.12)
        border.color: Theme.primary
        border.width: 2
        Label {
            anchors.centerIn: parent
            text: qsTr("Drop songs or folders to add them to the queue")
            color: Theme.text
            font.pixelSize: 20
            font.weight: Font.Medium
        }
    }
}
