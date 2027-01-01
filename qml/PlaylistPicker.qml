import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// "Add to playlist" chooser: the existing playlists plus "New playlist…".
SheetPopup {
    id: picker

    property var done: null
    property string about

    function choose(px, py, callback, subject) {
        done = callback
        about = subject || ""
        anchorPoint = Qt.point(px, py)
        place()
        open()
    }

    contentItem: ColumnLayout {
        spacing: 0

        Label {
            Layout.leftMargin: 12
            Layout.topMargin: 6
            Layout.bottomMargin: 6
            text: picker.about.length > 0 && picker.sheet ? qsTr("Add “%1” to a playlist").arg(picker.about) : qsTr("Add to playlist")
            color: Theme.textMuted
            font.pixelSize: picker.sheet ? 14 : 12
            elide: Text.ElideRight
            Layout.fillWidth: true
            Layout.rightMargin: 12
            font.weight: Font.Medium
        }
        MenuEntry {
            objectName: "pickerNew"
            Layout.fillWidth: true
            icon: "add"
            text: qsTr("New playlist…")
            onTriggered: {
                const cb = picker.done
                picker.close()
                picker.app.dialog.ask(qsTr("New playlist"), "", qsTr("Playlist name"), qsTr("Create"), name => {
                    const id = Library.createPlaylist(name)
                    if (id > 0 && cb)
                        cb(id)
                })
            }
        }
        Flickable {
            id: listScroller
            Layout.fillWidth: true
            Layout.preferredHeight: !picker.sheet ? names.implicitHeight
                                    : Math.min(names.implicitHeight,
                                               Math.max(120, (picker.parent ? picker.parent.height : 800) * 0.7 - 120))
            contentWidth: width
            contentHeight: names.implicitHeight
            clip: picker.sheet
            boundsBehavior: Flickable.StopAtBounds
            interactive: contentHeight > height

            Column { // (a layout can crash when its rows change while hidden, Qt 6.4)
                id: names
                width: listScroller.width
                spacing: 0

                Repeater {
                    model: Library.playlists
                    delegate: MenuEntry {
                        required property var playlistId
                        required property string name
                        required property int trackCount
                        objectName: "pickerEntry"
                        width: names.width
                        icon: "playlist"
                        text: name
                        detail: trackCount
                        onTriggered: {
                            const cb = picker.done
                            picker.close()
                            if (cb)
                                cb(playlistId)
                        }
                    }
                }
            }
        }
    }
}
