import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// Songs that exist more than once: pick the copy to keep in each group, and the others go to the trash.
//
//   duplicatesPopup.openIt()
//
// The best copy (lossless, then bitrate, cover, size) is already chosen. Favorites, plays and playlist
// places of the removed copies move over to the kept one.
Popup {
    id: root

    property var app
    property var groups: []
    property var keeps: []             // for each group, the index of the copy to keep
    property string outcome
    readonly property int toRemove: {
        let n = 0
        for (const g of groups)
            n += g.tracks.length - 1
        return n
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    dim: true
    focus: true
    width: Math.min(940, parent.width - 48)
    height: Math.min(720, parent.height - 48)
    padding: 28
    closePolicy: Popup.CloseOnEscape

    Overlay.modal: Rectangle {
        color: Theme.alpha("#000000", 0.55)
    }
    background: Rectangle {
        radius: Theme.radiusL
        color: Theme.card
        border.color: Theme.outline
        border.width: 1
    }

    function openIt() {
        outcome = ""
        reloadGroups()
        open()
    }
    function reloadGroups() {
        groups = Library.duplicateGroups()
        keeps = groups.map(g => Math.max(0, g.tracks.findIndex(t => t.keep)))
    }
    function choose(group, copy) {
        const k = keeps.slice()
        k[group] = copy
        keeps = k
    }
    function apply() {
        const plan = []
        for (let gi = 0; gi < groups.length; ++gi) {
            const tracks = groups[gi].tracks
            const keep = tracks[keeps[gi]]
            plan.push({keep: keep.id, remove: tracks.filter((t, i) => i !== keeps[gi]).map(t => t.id)})
        }
        const r = Library.removeDuplicates(plan)
        if (r.error) {
            outcome = r.error
            return
        }
        if (r.failed.length > 0) {
            outcome = qsTr("%1 moved to the trash, %2 failed: %3").arg(r.removed).arg(r.failed.length).arg(r.failed[0].error)
            reloadGroups()
            return
        }
        close()
    }
    function sizeText(bytes) {
        return (bytes / 1048576).toFixed(1) + " MB"
    }

    contentItem: ColumnLayout {
        spacing: 14

        Label {
            Layout.fillWidth: true
            text: qsTr("Duplicate songs")
            color: Theme.text
            font.pixelSize: 22
            font.weight: Font.Medium
        }
        Label {
            Layout.fillWidth: true
            text: qsTr("Click the copy to keep in each group. The others are moved to the trash (you can still get them back from there); their favorites, plays and playlist places go to the copy you keep.")
            color: Theme.textMuted
            font.pixelSize: 13
            wrapMode: Text.Wrap
        }

        Label {
            objectName: "dupEmpty"
            Layout.fillWidth: true
            Layout.topMargin: 20
            visible: root.groups.length === 0
            horizontalAlignment: Text.AlignHCenter
            text: qsTr("No duplicates found.")
            color: Theme.textMuted
            font.pixelSize: 15
        }

        ListView {
            id: list
            objectName: "dupList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: root.groups.length > 0
            clip: true
            spacing: 10
            // a count, so choosing a copy does not rebuild the delegates
            model: root.groups.length
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}

            delegate: Rectangle {
                id: card
                required property int index
                readonly property var group: root.groups[index] || ({tracks: []})
                objectName: "dupGroup"
                width: ListView.view.width - 12
                height: groupCol.implicitHeight + 24
                radius: 14
                color: Theme.alpha(Theme.text, 0.04)

                ColumnLayout {
                    id: groupCol
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.margins: 14
                    spacing: 6

                    Label {
                        Layout.fillWidth: true
                        text: card.group.title + (card.group.artist ? " — " + card.group.artist : "")
                        color: Theme.text
                        font.pixelSize: 15
                        font.weight: Font.Medium
                        elide: Text.ElideRight
                    }
                    Repeater {
                        model: card.group.tracks.length
                        delegate: Rectangle {
                            id: copy
                            required property int index
                            readonly property var track: card.group.tracks[index]
                            readonly property bool kept: root.keeps[card.index] === index
                            objectName: "dupCopy"
                            property bool keeping: kept
                            Layout.fillWidth: true
                            implicitHeight: 52
                            radius: 10
                            color: kept ? Theme.alpha(Theme.primary, 0.16) : (copyArea.containsMouse ? Theme.alpha(Theme.text, 0.06) : "transparent")
                            border.width: kept ? 1 : 0
                            border.color: Theme.primary

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 12
                                anchors.rightMargin: 12
                                spacing: 12
                                Icon {
                                    name: copy.kept ? "check" : "close"
                                    size: 20
                                    color: copy.kept ? Theme.primary : Theme.textMuted
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 0
                                    Label {
                                        Layout.fillWidth: true
                                        text: copy.track.folder + "/" + copy.track.name
                                        color: copy.kept ? Theme.text : Theme.textDim
                                        font.pixelSize: 13
                                        elide: Text.ElideMiddle
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        text: copy.track.format
                                              + (copy.track.bitrate > 0 ? " · " + Math.round(copy.track.bitrate / 1000) + " kbps" : "")
                                              + " · " + root.sizeText(copy.track.size) + " · " + Theme.fmt(copy.track.durationMs)
                                              + (copy.track.hasCover ? " · " + qsTr("cover") : "")
                                              + (copy.track.favorite ? " · " + qsTr("favorite") : "")
                                              + (copy.track.plays > 0 ? " · " + qsTr("%1 plays").arg(copy.track.plays) : "")
                                        color: Theme.textMuted
                                        font.pixelSize: 12
                                        elide: Text.ElideRight
                                    }
                                }
                                Label {
                                    text: copy.kept ? qsTr("Keep") : qsTr("Trash")
                                    color: copy.kept ? Theme.primary : Theme.error
                                    font.pixelSize: 12
                                    font.weight: Font.Medium
                                }
                            }
                            // a MouseArea, not a TapHandler: a handler lets the click go on to the page behind the popup
                            MouseArea {
                                id: copyArea
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: root.choose(card.index, copy.index)
                            }
                        }
                    }
                }
            }
        }

        Label {
            objectName: "dupStatus"
            Layout.fillWidth: true
            text: root.outcome.length > 0 ? root.outcome
                  : root.groups.length > 0 ? qsTr("%1 files from %2 groups will be moved to the trash").arg(root.toRemove).arg(root.groups.length)
                  : ""
            color: root.outcome.length > 0 ? Theme.error : Theme.textDim
            font.pixelSize: 13
            wrapMode: Text.Wrap
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            Item { Layout.fillWidth: true }
            PillButton {
                objectName: "dupCancel"
                text: root.groups.length > 0 ? qsTr("Cancel") : qsTr("Close")
                filled: false
                onClicked: root.close()
            }
            PillButton {
                objectName: "dupApply"
                visible: root.groups.length > 0
                text: qsTr("Move %1 to the trash").arg(root.toRemove)
                danger: true
                onClicked: root.apply()
            }
        }
    }
}
