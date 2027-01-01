import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import Kaiku.Native

// Converts songs into smaller files (converter = Converter): as copies in another folder, or in place of the originals.
// Shows how far it is while it runs; closing the window does not stop it.
// (The parts are placed by hand: a layout does not notice what comes and goes while the window is closed, Qt 6.4.)
Popup {
    id: root

    property var app
    property var ids: []
    property string about: ""
    property bool replace: false
    readonly property bool phone: !!app && app.compact
    readonly property bool busy: Converter.running
    // (asks again when the settings change)
    readonly property var plan: Converter.summary.length > 0 && (Converter.lossy || true) ? Converter.plan(ids) : ({})

    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    dim: true
    focus: true
    width: Math.min(560, parent.width - (phone ? 24 : 48))
    height: Math.min((busy ? running.implicitHeight : options.implicitHeight) + head.height + buttons.height + 44 + 2 * padding, parent.height - 48)
    padding: phone ? 18 : 28
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    Overlay.modal: Rectangle {
        color: Theme.alpha("#000000", 0.55)
    }
    background: Rectangle {
        radius: Theme.radiusL
        color: Theme.card
        border.color: Theme.outline
        border.width: 1
    }

    function openFor(trackIds, title) {
        ids = trackIds
        about = title || ""
        replace = false
        Converter.check(Converter.checked && !Converter.available) // it may have been installed since
        open()
    }
    function sizeText(bytes) {
        return bytes >= 1e9 ? qsTr("%1 GB").arg((bytes / 1e9).toFixed(1)) : qsTr("%1 MB").arg(Math.max(bytes > 0 ? 1 : 0, Math.round(bytes / 1e6)))
    }
    function go() {
        if (!replace) {
            Converter.start(ids, false)
            return
        }
        const n = plan.convert
        const list = ids
        close()
        app.dialog.confirm(qsTr("Replace the originals?"),
                           (n === 1 ? qsTr("1 file goes to the trash, and the smaller one takes its place.") : qsTr("%1 files go to the trash, and the smaller ones take their place.").arg(n))
                           + " " + qsTr("The quality that is lost does not come back once the trash is emptied."),
                           qsTr("Replace"), true, () => Converter.start(list, true))
    }
    onClosed: if (!busy) ids = []

    FilePicker {
        id: folderDialog
        kind: "folder"
        title: qsTr("Choose where the copies go")
        folder: "file://" + encodeURI(Converter.folder)
        onAccepted: Converter.setFolderUrl(selected)
    }

    contentItem: Item {
        Column {
            id: head
            width: parent.width
            spacing: 4
            Label {
                width: parent.width
                text: root.busy ? qsTr("Converting") : qsTr("Convert")
                color: Theme.text
                font.pixelSize: root.phone ? 20 : 22
                font.weight: Font.Medium
            }
            Label {
                width: parent.width
                visible: text.length > 0
                text: root.busy ? "" : root.about
                color: Theme.textDim
                font.pixelSize: 14
                elide: Text.ElideRight
            }
        }

        // ---- running ----
        Column {
            id: running
            anchors.top: head.bottom
            anchors.topMargin: 20
            width: parent.width
            spacing: 12
            visible: root.busy
            Label {
                objectName: "convertProgress"
                width: parent.width
                text: qsTr("%1 of %2 songs").arg(Converter.done).arg(Converter.total)
                color: Theme.text
                font.pixelSize: 15
            }
            Rectangle {
                width: parent.width
                height: 8
                radius: 4
                color: Theme.cardHigh
                Rectangle {
                    height: parent.height
                    radius: 4
                    width: Converter.total > 0 ? Math.max(8, parent.width * Converter.done / Converter.total) : 0
                    color: Theme.primary
                }
            }
            Label {
                width: parent.width
                text: Converter.current
                color: Theme.textMuted
                font.pixelSize: 13
                elide: Text.ElideRight
            }
            Label {
                width: parent.width
                text: qsTr("You can close this window, it goes on")
                color: Theme.textMuted
                font.pixelSize: 13
                wrapMode: Text.WordWrap
            }
        }

        // ---- the choices ----
        Flickable {
            id: scroller
            anchors.top: head.bottom
            anchors.topMargin: 20
            anchors.bottom: buttons.top
            anchors.bottomMargin: 16
            width: parent.width
            visible: !root.busy
            contentHeight: options.implicitHeight
            clip: contentHeight > height
            boundsBehavior: Flickable.StopAtBounds
            interactive: contentHeight > height
            Column {
                id: options
                width: scroller.width
                spacing: 18
                ConvertChoices { width: parent.width }
                Flow {
                    width: parent.width
                    spacing: 8
                    PillButton {
                        objectName: "convertCopies"
                        text: qsTr("Copies in a folder")
                        filled: !root.replace
                        onClicked: root.replace = false
                    }
                    PillButton {
                        objectName: "convertReplace"
                        visible: !Platform.isAndroid // (there is no trash to get them back from)
                        text: qsTr("Replace the originals")
                        filled: root.replace
                        onClicked: root.replace = true
                    }
                }
                Item {
                    width: parent.width
                    height: folderButton.height
                    visible: !root.replace
                    Label {
                        objectName: "convertFolder"
                        anchors.left: parent.left
                        anchors.right: folderButton.left
                        anchors.rightMargin: 12
                        anchors.verticalCenter: parent.verticalCenter
                        text: Library.shownPath(Converter.folder)
                        color: Theme.textDim
                        font.pixelSize: 14
                        elide: Text.ElideMiddle
                    }
                    PillButton {
                        id: folderButton
                        anchors.right: parent.right
                        text: qsTr("Change…")
                        filled: false
                        onClicked: folderDialog.open()
                    }
                }
                Label {
                    width: parent.width
                    text: root.replace ? qsTr("Favorites, plays and playlists stay with the songs. The old files go to the trash")
                          : Library.folders.length > 0 && Library.coversFolder(Converter.folder) ? qsTr("This folder is in your library: the songs will be there twice")
                          : qsTr("The originals are not touched. Lyrics files and covers go along")
                    color: Theme.textMuted
                    font.pixelSize: 13
                    wrapMode: Text.WordWrap
                }
                Label {
                    objectName: "convertSummary"
                    width: parent.width
                    text: Converter.checked && !Converter.available ? Converter.hint
                          : !Converter.checked ? qsTr("Looking for the converter…")
                          : !root.plan.convert && root.plan.compressed > 0
                            ? (root.ids.length === 1 ? qsTr("This song is compressed already, so it is left out. Turn on the switch above to convert it anyway")
                                                     : qsTr("These songs are compressed already, so they are left out. Turn on the switch above to convert them anyway"))
                          : !root.plan.convert ? (root.ids.length === 1 ? qsTr("Nothing to convert: this song would not get clearly smaller")
                                                                        : qsTr("Nothing to convert: these songs would not get clearly smaller"))
                          : (root.plan.convert === 1 ? qsTr("1 song") : qsTr("%1 songs").arg(root.plan.convert))
                            + ": " + qsTr("%1 become about %2").arg(root.sizeText(root.plan.before)).arg(root.sizeText(root.plan.after))
                            + (root.plan.skip > 0 ? ". " + (root.plan.skip === 1 ? qsTr("1 stays as it is") : qsTr("%1 stay as they are").arg(root.plan.skip))
                                                        + (root.plan.compressed > 0 ? qsTr(" (compressed already)") : "") : "")
                    color: Theme.text
                    font.pixelSize: 15
                    wrapMode: Text.WordWrap
                }
            }
        }
        Row {
            id: buttons
            anchors.bottom: parent.bottom
            anchors.right: parent.right
            spacing: 8
            PillButton {
                objectName: "convertStop"
                visible: root.busy
                text: qsTr("Stop")
                filled: false
                onClicked: { Converter.stop(); root.close() }
            }
            PillButton {
                objectName: "convertClose"
                text: root.busy ? qsTr("Close") : qsTr("Cancel")
                filled: false
                onClicked: root.close()
            }
            PillButton {
                objectName: "convertGo"
                visible: !root.busy
                enabled: Converter.available && root.plan.convert > 0
                text: qsTr("Convert")
                onClicked: root.go()
            }
        }
    }
}
