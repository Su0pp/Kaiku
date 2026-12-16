import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts

// Edits the tags (and cover) of one song, or of several at once. With several,
// fields that differ show "Mixed" and are only written if you type into them.
//
//   editor.edit([trackId, ...])
Popup {
    id: root
    // the cover (or the fields) above the text: only where the window is narrow (a phone held upright)
    readonly property bool narrow: platform.isMobile && (root.parent ? root.parent.width : 1000) < 600

    property var app
    property var trackIds: []
    property var info: ({count: 0, mixed: []})
    property string coverFile          // a picked image, as a file: URL
    property bool coverRemoved: false
    property string problem

    readonly property bool single: info.count === 1

    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    focus: true
    dim: true
    // A fixed size: nothing in here may grow or shrink with what is typed.
    // (If the window is too small the fields scroll.)
    width: Math.min(680, parent.width - (platform.isMobile ? 24 : 48))
    height: Math.min(640, parent.height - 48)
    padding: platform.isMobile ? 18 : 28
    closePolicy: Popup.CloseOnEscape

    function edit(ids) {
        trackIds = ids
        info = library.tagInfo(ids)
        if (info.count === 0)
            return
        coverFile = ""
        coverRemoved = false
        problem = ""
        for (const f of [fTitle, fArtist, fAlbumArtist, fAlbum, fGenre, fYear, fTrack, fDisc])
            f.reset(info)
        open()
    }

    function save() {
        const e = {}
        for (const f of [fTitle, fArtist, fAlbumArtist, fAlbum, fGenre, fYear, fTrack, fDisc]) {
            if (f.touched && f.visible)
                e[f.key] = f.text
        }
        if (coverRemoved)
            e.removeCover = true
        else if (coverFile.length > 0)
            e.coverFile = coverFile

        if (Object.keys(e).length === 0) {
            close()
            return
        }
        const r = library.saveTags(trackIds, e)
        if (r.error && r.error.length > 0) {
            problem = r.error
            return
        }
        const failed = r.failed || []
        if (r.written === 0 && failed.length > 0) {
            problem = qsTr("Could not save: %1 (%2)").arg(failed[0].path.split("/").pop()).arg(failed[0].error)
            return
        }
        close()
        if (failed.length > 0)
            app.dialog.info(qsTr("%1 of %2 files could not be saved").arg(failed.length).arg(trackIds.length),
                            failed[0].path.split("/").pop() + ": " + failed[0].error)
    }

    Overlay.modal: Rectangle {
        color: Theme.alpha("#000000", 0.55)
    }
    background: Rectangle {
        radius: Theme.radiusL
        color: Theme.card
        border.color: Theme.outline
        border.width: 1
    }

    FileDialog {
        id: imageDialog
        title: qsTr("Choose a cover image")
        nameFilters: [qsTr("Images (*.jpg *.jpeg *.png *.webp *.bmp)")]
        onAccepted: {
            root.coverFile = selectedFile.toString()
            root.coverRemoved = false
        }
    }

    // One labelled text box.
    component Field: ColumnLayout {
        id: field
        property string key
        property string label
        property bool numeric: false
        property int numericWidth: 96
        readonly property alias text: box.text
        property bool touched: false
        property bool mixed: false

        function reset(info) {
            touched = false
            mixed = info.mixed.indexOf(key) >= 0
            box.text = info[key] || ""
        }

        Layout.fillWidth: !field.numeric
        Layout.preferredWidth: field.numeric ? field.numericWidth : -1
        spacing: 4

        Label {
            Layout.fillWidth: true
            elide: Text.ElideRight
            text: field.label
            color: Theme.textMuted
            font.pixelSize: 12
            font.weight: Font.Medium
        }
        TextField {
            id: box
            objectName: "tagField_" + field.key
            Layout.fillWidth: true
            implicitWidth: 40       // the text's length must not widen the box
            clip: true
            placeholderText: field.mixed ? qsTr("Mixed") : ""
            placeholderTextColor: Theme.textMuted
            color: Theme.text
            font.pixelSize: 15
            selectByMouse: true
            inputMethodHints: field.numeric ? Qt.ImhDigitsOnly : Qt.ImhNone
            validator: field.numeric ? digits : null
            leftPadding: 16
            rightPadding: 16
            topPadding: 11
            bottomPadding: 11
            background: Rectangle {
                radius: 14
                color: Theme.surface
                border.width: 2
                border.color: box.activeFocus ? Theme.primary : "transparent"
            }
            onTextEdited: field.touched = true
            onAccepted: root.save()
        }
        IntValidator {
            id: digits
            bottom: 0
            top: 99999
        }
    }

    contentItem: ColumnLayout {
        id: content
        spacing: 16

        Label {
            Layout.fillWidth: true
            text: root.single ? qsTr("Edit tags") : qsTr("Edit %1 songs").arg(root.info.count)
            color: Theme.text
            font.pixelSize: 22
            font.weight: Font.DemiBold
        }

        Flickable {
            id: bodyFlick
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: 0
            WheelScroll { view: bodyFlick }
            contentHeight: body.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {
                policy: ScrollBar.AsNeeded
            }

            GridLayout {
                id: body
                width: parent.width
                columns: root.narrow ? 1 : 2   // a phone held upright: the cover above the fields
                columnSpacing: 24
                rowSpacing: 16

                // cover
                ColumnLayout {
                    Layout.alignment: Qt.AlignTop | (root.narrow ? Qt.AlignHCenter : Qt.AlignLeft)
                    Layout.preferredWidth: 168
                    Layout.maximumWidth: 168
                    Layout.minimumWidth: 168
                    spacing: 10

                    Item {
                        Layout.preferredWidth: 168
                        Layout.preferredHeight: 168

                        CoverImage {
                            anchors.fill: parent
                            visible: root.coverFile.length === 0 && !root.coverRemoved
                            trackId: root.info.coverTrackId || 0
                            rounding: 0.08
                            pixels: 336
                        }
                        Rectangle {
                            anchors.fill: parent
                            visible: root.coverFile.length === 0 && root.coverRemoved
                            radius: width * 0.08
                            color: Theme.cardHigh
                            Icon {
                                anchors.centerIn: parent
                                name: "album"
                                size: 64
                                color: Theme.textMuted
                            }
                        }
                        Image {
                            anchors.fill: parent
                            visible: root.coverFile.length > 0
                            source: root.coverFile
                            sourceSize: Qt.size(336, 336)
                            fillMode: Image.PreserveAspectCrop
                            asynchronous: true
                        }
                    }
                    PillButton {
                        objectName: "tagChooseCover"
                        Layout.fillWidth: true
                        implicitHeight: 40
                        filled: false
                        icon: "add"
                        text: qsTr("Choose image…")
                        onClicked: imageDialog.open()
                    }
                    PillButton {
                        objectName: "tagRemoveCover"
                        Layout.fillWidth: true
                        implicitHeight: 40
                        filled: false
                        icon: "delete"
                        text: qsTr("Remove cover")
                        enabled: !root.coverRemoved && (root.coverFile.length > 0 || !!root.info.hasCover)
                        onClicked: {
                            root.coverFile = ""
                            root.coverRemoved = true
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 36   // always reserved, so the buttons never move
                        opacity: root.coverFile.length > 0 || root.coverRemoved ? 1 : 0
                        text: root.coverRemoved ? qsTr("The cover will be removed.") : qsTr("The new cover is written when you save.")
                        color: Theme.textMuted
                        font.pixelSize: 12
                        wrapMode: Text.WordWrap
                    }
                }

                // fields
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignTop
                    spacing: 12

                    Field {
                        id: fTitle
                        key: "title"
                        label: qsTr("Title")
                        visible: root.single
                    }
                    Field {
                        id: fArtist
                        key: "artist"
                        label: qsTr("Artist  (several: separate with ;)")
                    }
                    Field {
                        id: fAlbumArtist
                        key: "albumArtist"
                        label: qsTr("Album artist")
                    }
                    Field {
                        id: fAlbum
                        key: "album"
                        label: qsTr("Album")
                    }
                    Field {
                        id: fGenre
                        key: "genre"
                        label: qsTr("Genre")
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 12

                        Field {
                            id: fYear
                            key: "year"
                            label: qsTr("Year")
                            numeric: true
                            numericWidth: 110
                        }
                        Field {
                            id: fTrack
                            key: "trackNo"
                            label: qsTr("Track")
                            numeric: true
                            visible: root.single
                        }
                        Field {
                            id: fDisc
                            key: "discNo"
                            label: qsTr("Disc")
                            numeric: true
                        }
                        Item {
                            Layout.fillWidth: true
                        }
                    }
                }
            }
        }

        // one status line, always the same height
        Label {
            Layout.fillWidth: true
            Layout.preferredHeight: 30
            verticalAlignment: Text.AlignVCenter
            text: root.problem.length > 0 ? root.problem
                  : root.info.count > 1 ? qsTr("Only the fields you change are written, to all %1 files.").arg(root.info.count)
                  : ""
            color: root.problem.length > 0 ? Theme.error : Theme.textMuted
            font.pixelSize: root.problem.length > 0 ? 13 : 12
            wrapMode: Text.WordWrap
            elide: Text.ElideRight
            maximumLineCount: 2
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 10

            Item {
                Layout.fillWidth: true
            }
            PillButton {
                objectName: "tagBulk"
                visible: !root.single
                text: qsTr("Find and replace…")
                filled: false
                onClicked: {
                    const ids = root.trackIds
                    root.close()
                    root.app.bulkTags(ids)
                }
            }
            PillButton {
                objectName: "tagCancel"
                text: qsTr("Cancel")
                filled: false
                onClicked: root.close()
            }
            PillButton {
                objectName: "tagSave"
                text: qsTr("Save")
                onClicked: root.save()
            }
        }
    }
}
