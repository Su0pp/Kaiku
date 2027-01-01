import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// Covers the app until the system lets it read the music folders (Android's "all files access").
Rectangle {
    id: root
    objectName: "storagePrompt"

    visible: Platform.isAndroid && !Platform.hasStorageAccess
    color: Theme.bg

    // swallow touches so nothing underneath reacts
    MouseArea {
        anchors.fill: parent
    }

    ColumnLayout {
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 420)
        spacing: 16

        Icon {
            Layout.alignment: Qt.AlignHCenter
            name: "folder"
            size: 48
            color: Theme.primary
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            text: qsTr("Allow access to your music")
            color: Theme.text
            font.pixelSize: 22
            font.weight: Font.Medium
            wrapMode: Text.WordWrap
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            text: qsTr("Kaiku reads the music files on your phone itself and can edit their tags. Android needs you to switch on \"Allow access to manage all files\" for Kaiku on the next screen, then come back.")
            color: Theme.textDim
            font.pixelSize: 14
            wrapMode: Text.WordWrap
        }
        PillButton {
            objectName: "storagePromptButton"
            Layout.alignment: Qt.AlignHCenter
            text: qsTr("Open settings")
            onClicked: Platform.requestStorageAccess()
        }
    }
}
