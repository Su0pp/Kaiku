import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// What to do about an artist's picture. A small menu, on the phone a sheet.
//
//   artistPicturePopup.openFor(name, button)
SheetPopup {
    id: root

    property string artist
    property var picture: ({})
    signal chooseRequested(string name)

    function openFor(name, item) {
        artist = name
        picture = ArtistPictures.info(name)
        anchorPoint = item.mapToItem(Overlay.overlay, 0, item.height + 6)
        place()
        open()
    }

    contentItem: ColumnLayout {
        spacing: 0
        Label {
            visible: root.sheet
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Layout.bottomMargin: 10
            text: root.artist
            color: Theme.text
            font.pixelSize: 18
            font.weight: Font.Medium
            elide: Text.ElideRight
        }
        MenuEntry {
            objectName: "pictureChoose"
            Layout.fillWidth: true
            icon: "image"
            text: qsTr("Choose a picture…")
            onTriggered: {
                root.close()
                root.chooseRequested(root.artist)
            }
        }
        MenuEntry {
            objectName: "pictureLook"
            Layout.fillWidth: true
            visible: root.picture.source !== "chosen" && root.picture.source !== "folder"
            icon: "search"
            text: root.picture.looked ? qsTr("Look online again") : qsTr("Look online")
            onTriggered: {
                root.close()
                ArtistPictures.look(root.artist)
            }
        }
        MenuEntry {
            objectName: "pictureRemove"
            Layout.fillWidth: true
            visible: (root.picture.source || "").length > 0
            icon: "album"
            text: qsTr("Use an album cover")
            onTriggered: {
                root.close()
                ArtistPictures.remove(root.artist)
            }
        }
    }
}
