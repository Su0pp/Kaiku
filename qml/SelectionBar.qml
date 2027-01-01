import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// The bar across the top while several songs are being selected (a phone: a long press on a song starts it,
// a tap on a song adds it or takes it out). It replaces the page's header and works on the selected songs.
Rectangle {
    id: root

    required property var app
    readonly property var list: app.selectionList
    readonly property int count: list ? list.selectedCount : 0
    readonly property var ids: { count; return list ? list.selectedIds() : [] }

    visible: list !== null
    color: Theme.primaryContainer
    implicitHeight: 56 + app.safeTop

    // swallows touches, so the page behind does not scroll or tap through
    MouseArea {
        anchors.fill: parent
    }

    RowLayout {
        anchors.fill: parent
        anchors.topMargin: root.app.safeTop
        anchors.leftMargin: 4
        anchors.rightMargin: 4
        spacing: 0

        IconButton {
            objectName: "selectionClose"
            icon: "close"
            onClicked: root.app.endSelection()
        }
        Label {
            objectName: "selectionCount"
            Layout.fillWidth: true
            Layout.leftMargin: 2
            text: root.count === 1 ? qsTr("1 selected") : qsTr("%1 selected").arg(root.count)
            color: Theme.text
            font.pixelSize: 16
            font.weight: Font.Medium
            elide: Text.ElideRight
        }
        IconButton {
            objectName: "selectionAll"
            icon: "doneAll"
            onClicked: root.list.selectAll()
        }
        IconButton {
            objectName: "selectionPlayNext"
            enabled: root.count > 0
            icon: "play"
            onClicked: {
                Player.playNextIds(root.ids)
                root.app.notify(root.count === 1 ? qsTr("Playing next") : qsTr("%1 songs play next").arg(root.count))
                root.app.endSelection()
            }
        }
        IconButton {
            objectName: "selectionQueue"
            enabled: root.count > 0
            icon: "addQueue"
            onClicked: {
                Player.enqueueIds(root.ids)
                root.app.notify(root.count === 1 ? qsTr("Added to the queue") : qsTr("%1 songs added to the queue").arg(root.count))
                root.app.endSelection()
            }
        }
        IconButton {
            objectName: "selectionPlaylist"
            enabled: root.count > 0
            icon: "playlist"
            onClicked: {
                const ids = root.ids
                root.app.picker.choose(width / 2, 0, (id) => {
                    Library.addToPlaylist(id, ids)
                    root.app.notify(ids.length === 1 ? qsTr("Added to the playlist") : qsTr("%1 songs added to the playlist").arg(ids.length))
                    root.app.endSelection()
                }, ids.length === 1 ? "" : qsTr("%1 songs").arg(ids.length))
            }
        }
        IconButton {
            objectName: "selectionConvert"
            visible: !Platform.canShare
            enabled: root.count > 0
            icon: "convert"
            onClicked: {
                root.app.convertSongs(root.ids, "")
                root.app.endSelection()
            }
        }
        IconButton {
            objectName: "selectionSend"
            visible: DeviceSync.hasPaired && !Platform.canShare // (a phone has no room for both)
            enabled: root.count > 0
            icon: "send"
            onClicked: {
                root.app.sendMusic(root.ids, "")
                root.app.endSelection()
            }
        }
        IconButton {
            objectName: "selectionShare"
            visible: Platform.canShare
            enabled: root.count > 0
            icon: "share"
            onClicked: {
                Platform.shareFiles(Library.pathsForIds(root.ids))
                root.app.endSelection()
            }
        }
        IconButton {
            objectName: "selectionHeart"
            enabled: root.count > 0
            // library.favoritesRevision: re-ask when the favorites change
            readonly property bool all: Library.favoritesRevision >= 0 && root.ids.length > 0 && root.ids.every(id => Library.isFavorite(id))
            icon: all ? "heartFilled" : "heart"
            onClicked: {
                const ids = root.ids
                const on = !all
                for (const id of ids)
                    Library.setFavorite(id, on)
                root.app.notify(on ? qsTr("Added to favorites") : qsTr("Removed from favorites"))
            }
        }
    }
}
