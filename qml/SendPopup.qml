import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// Sends music to a paired device (deviceSync = SyncService). Shows how far it is while something is on its way; closing the
// window does not stop that.
//
//   sendPopup.openFor(ids, "Night Drive")     these songs
//   sendPopup.openChooser(deviceId)           pick albums, playlists and favorites first
// (The parts are placed with anchors: a layout does not notice what comes and goes while the window is closed, Qt 6.4.)
Popup {
    id: root

    property var app
    property bool choosing: false
    property string about: ""
    property var given: []
    property var choices: []
    property var picked: ({})        // "kind:key" -> the choice
    property string wanted: ""       // the device picked here
    readonly property var paired: DeviceSync.devices.filter(d => d.paired)
    readonly property var device: paired.find(d => d.id === wanted) || paired.find(d => d.online) || paired[0] || null
    readonly property var ids: choosing ? Library.sendTracks(Object.values(picked)) : given
    // (asks again when the settings for converting change)
    readonly property double bytes: Converter.summary.length > 0 && (Converter.lossy || Converter.whenSending || true) ? Converter.sendSize(ids) : 0
    property var transfer: DeviceSync.transfer
    readonly property bool busy: transfer.active === true
    readonly property bool phone: !!app && app.compact

    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    dim: true
    focus: true
    width: Math.min(520, parent.width - (phone ? 24 : 48))
    height: Math.min(busy ? 300 : choosing ? 720 + leftOut.space : 290 + leftOut.space + deviceFlow.height, parent.height - 48)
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
        choosing = false
        given = trackIds
        about = title || ""
        open()
    }
    function openChooser(deviceId) {
        wanted = deviceId
        picked = ({})
        filterBox.text = ""
        choices = Library.sendChoices()
        choosing = true
        open()
    }
    function toggle(choice) {
        const next = Object.assign({}, picked)
        const key = choice.kind + ":" + choice.key
        if (next[key]) delete next[key]
        else next[key] = choice
        picked = next
    }
    function sizeText(bytes) {
        return bytes >= 1e9 ? qsTr("%1 GB").arg((bytes / 1e9).toFixed(1)) : qsTr("%1 MB").arg(Math.max(bytes > 0 ? 1 : 0, Math.round(bytes / 1e6)))
    }
    function songsText(n) { return n === 1 ? qsTr("1 song") : qsTr("%1 songs").arg(n) }
    onClosed: { choices = []; given = [] }

    contentItem: Item {
        Column {
            id: head
            width: parent.width
            spacing: 4
            Label {
                width: parent.width
                text: root.busy ? (root.transfer.sending ? qsTr("Sending to %1").arg(root.transfer.name || "") : qsTr("Receiving from %1").arg(root.transfer.name || ""))
                                : root.device && root.paired.length === 1 ? qsTr("Send to %1").arg(root.device.name) : qsTr("Send to another device")
                color: Theme.text
                font.pixelSize: root.phone ? 20 : 22
                font.weight: Font.Medium
                elide: Text.ElideRight
            }
            Label {
                width: parent.width
                visible: text.length > 0
                text: root.busy ? "" : root.choosing ? qsTr("Pick what to send. Songs it has already are left out") : root.about
                color: Theme.textDim
                font.pixelSize: 14
                elide: Text.ElideRight
            }
        }

        // ---- on its way ----
        Column {
            anchors.top: head.bottom
            anchors.topMargin: 22
            width: parent.width
            spacing: 12
            visible: root.busy
            Label {
                objectName: "sendProgress"
                width: parent.width
                text: root.transfer.waiting || !root.transfer.started ? qsTr("Asking what is missing there…")
                      : qsTr("%1 of %2 songs · %3 of %4").arg(root.transfer.songsDone).arg(root.transfer.songs)
                            .arg(root.sizeText(root.transfer.bytesDone)).arg(root.sizeText(root.transfer.bytes))
                color: Theme.text
                font.pixelSize: 15
                wrapMode: Text.Wrap
            }
            Rectangle {
                width: parent.width
                height: 8
                radius: 4
                color: Theme.cardHigh
                Rectangle {
                    height: parent.height
                    radius: 4
                    width: root.transfer.bytes > 0 ? Math.max(8, parent.width * Math.min(1, root.transfer.bytesDone / root.transfer.bytes)) : 0
                    color: Theme.primary
                }
            }
            Label {
                width: parent.width
                text: (root.transfer.converting ? qsTr("Converting: %1") : "%1").arg(root.transfer.current || "")
                color: Theme.textMuted
                font.pixelSize: 13
                elide: Text.ElideRight
            }
            Label {
                width: parent.width
                text: qsTr("You can close this window. Keep Kaiku open on both devices")
                color: Theme.textMuted
                font.pixelSize: 13
                wrapMode: Text.Wrap
            }
        }

        // ---- picking ----
        TextField {
            id: filterBox
            objectName: "sendFilter"
            anchors.top: head.bottom
            anchors.topMargin: 14
            width: parent.width
            height: 40
            visible: root.choosing && !root.busy
            placeholderText: qsTr("Search")
            color: Theme.text
            placeholderTextColor: Theme.textMuted
            font.pixelSize: 14
            leftPadding: 16
            selectByMouse: true
            inputMethodHints: Qt.ImhNoPredictiveText
            background: Rectangle {
                radius: 20
                color: Theme.cardHigh
                border.width: 2
                border.color: filterBox.activeFocus ? Theme.primary : "transparent"
            }
        }
        ListView {
            id: list
            objectName: "sendList"
            anchors.top: filterBox.bottom
            anchors.topMargin: 8
            anchors.bottom: deviceFlow.top
            anchors.bottomMargin: 12
            width: parent.width
            visible: root.choosing && !root.busy
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            readonly property string words: filterBox.text.trim().toLowerCase()
            model: root.choices.filter(c => words.length === 0 || (c.title + " " + c.subtitle).toLowerCase().includes(words))
            delegate: Rectangle {
                id: row
                required property var modelData
                readonly property bool on: root.picked[modelData.kind + ":" + modelData.key] !== undefined
                objectName: "sendRow_" + modelData.title
                width: list.width
                height: 60
                radius: 14
                color: on ? Theme.primaryContainer : area.containsMouse && !root.phone ? Theme.cardHigh : "transparent"
                CoverImage {
                    id: cover
                    x: 8
                    anchors.verticalCenter: parent.verticalCenter
                    width: 44
                    height: 44
                    trackId: row.modelData.kind === "favorites" ? 0 : row.modelData.coverTrackId
                    fallbackIcon: row.modelData.kind === "favorites" ? "heartFilled" : row.modelData.kind === "album" ? "album" : "playlist"
                    pixels: 128
                }
                Column {
                    anchors.left: cover.right
                    anchors.leftMargin: 12
                    anchors.right: tick.left
                    anchors.rightMargin: 8
                    anchors.verticalCenter: parent.verticalCenter
                    Label {
                        width: parent.width
                        text: row.modelData.title
                        color: Theme.text
                        font.pixelSize: 15
                        elide: Text.ElideRight
                    }
                    Label {
                        width: parent.width
                        text: row.modelData.subtitle
                        color: Theme.textDim
                        font.pixelSize: 12
                        elide: Text.ElideRight
                    }
                }
                Icon {
                    id: tick
                    anchors.right: parent.right
                    anchors.rightMargin: 14
                    anchors.verticalCenter: parent.verticalCenter
                    name: "check"
                    size: 20
                    color: Theme.primary
                    opacity: row.on ? 1 : 0
                }
                MouseArea {
                    id: area
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.toggle(row.modelData)
                }
            }
        }

        // ---- which device ----
        Flow {
            id: deviceFlow
            anchors.bottom: convertRow.top
            anchors.bottomMargin: 12
            width: parent.width
            spacing: 8
            visible: !root.busy
            Repeater {
                model: root.paired.length > 1 && !root.busy ? root.paired : []
                delegate: PillButton {
                    required property var modelData
                    objectName: "sendDevice"
                    text: modelData.name
                    filled: !!root.device && root.device.id === modelData.id
                    onClicked: root.wanted = modelData.id
                }
            }
        }
        Item {
            id: convertRow
            anchors.bottom: leftOut.top
            anchors.bottomMargin: 12
            width: parent.width
            height: 40
            visible: !root.busy
            Label {
                anchors.left: parent.left
                anchors.right: convertSwitch.left
                anchors.rightMargin: 12
                anchors.verticalCenter: parent.verticalCenter
                text: Converter.whenSending && Converter.checked && !Converter.available ? Converter.hint
                      : qsTr("Convert on the way (%1)").arg(Converter.summary)
                color: Theme.text
                font.pixelSize: 14
                wrapMode: Text.WordWrap
            }
            ToggleSwitch {
                id: convertSwitch
                objectName: "sendConvert"
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                checked: Converter.whenSending
                onToggled: {
                    Converter.whenSending = checked
                    if (checked) Converter.check(true)
                }
            }
        }
        // converting is on, but some songs would go as they are: say so before, with the way out
        Item {
            id: leftOut
            objectName: "sendLeftOut"
            readonly property var plan: Converter.whenSending && Converter.available && root.ids.length > 0 && Converter.summary.length > 0 && !Converter.lossy
                                        ? Converter.plan(root.ids) : ({})
            readonly property int n: plan.compressed || 0
            readonly property real space: n > 0 && !root.busy ? leftText.implicitHeight + anyway.height + 8 + 12 : 0
            anchors.bottom: summary.top
            anchors.bottomMargin: space > 0 ? 12 : 0
            width: parent.width
            height: Math.max(0, space - 12)
            visible: space > 0
            Label {
                id: leftText
                objectName: "sendLeftOutText"
                width: parent.width
                text: leftOut.n === 1 ? (root.ids.length === 1 ? qsTr("This song is compressed already (MP3, AAC…) and goes as it is")
                                                               : qsTr("1 song is compressed already (MP3, AAC…) and goes as it is"))
                                      : qsTr("%1 songs are compressed already (MP3, AAC…) and go as they are").arg(leftOut.n)
                color: Theme.primary
                font.pixelSize: 13
                wrapMode: Text.WordWrap
            }
            PillButton {
                id: anyway
                objectName: "sendAnyway"
                anchors.top: leftText.bottom
                anchors.topMargin: 8
                filled: false
                text: leftOut.n === 1 ? qsTr("Convert it anyway") : qsTr("Convert them anyway")
                onClicked: Converter.lossy = true
            }
        }
        Label {
            id: summary
            objectName: "sendSummary"
            anchors.bottom: buttons.top
            anchors.bottomMargin: 14
            width: parent.width
            visible: !root.busy
            text: !root.device ? qsTr("No device is paired. Settings, Sync")
                  : !root.device.online ? qsTr("%1 is not in reach. Open Kaiku there, in the same network").arg(root.device.name)
                  : root.ids.length === 0 ? qsTr("Nothing picked yet")
                  : root.songsText(root.ids.length) + " · " + (Converter.whenSending ? qsTr("about %1").arg(root.sizeText(root.bytes)) : root.sizeText(root.bytes))
                    + (root.choosing ? "" : ". " + qsTr("Lyrics files and covers go with them. Songs it has already are left out"))
            color: root.device && root.device.online ? Theme.textDim : Theme.text
            font.pixelSize: 14
            wrapMode: Text.Wrap
        }
        Row {
            id: buttons
            anchors.bottom: parent.bottom
            anchors.right: parent.right
            spacing: 8
            PillButton {
                objectName: "sendStop"
                visible: root.busy
                text: qsTr("Stop")
                filled: false
                onClicked: { DeviceSync.stopTransfer(); root.close() }
            }
            PillButton {
                objectName: "sendClose"
                text: root.busy ? qsTr("Close") : qsTr("Cancel")
                filled: false
                onClicked: root.close()
            }
            PillButton {
                objectName: "sendGo"
                visible: !root.busy
                enabled: root.ids.length > 0 && !!root.device && root.device.online
                icon: "send"
                text: qsTr("Send")
                onClicked: DeviceSync.sendMusic(root.device.id, root.ids)
            }
        }
    }
}
