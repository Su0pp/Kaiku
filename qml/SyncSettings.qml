import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Settings, "Sync": plays, favorites, playlists and more on your devices, and sending music (deviceSync = SyncService).
SettingsSection {
    id: root

    property var app
    property string pairId: ""   // the device whose code is being typed
    property string pairName: ""
    property string message: ""  // what went wrong with it
    property int clock: 0        // makes "5 minutes ago" move on

    title: qsTr("Sync")

    function ago(ms) {
        const min = Math.floor((Date.now() - ms) / 60000)
        if (min < 1) return qsTr("just now")
        if (min < 60) return min === 1 ? qsTr("a minute ago") : qsTr("%1 minutes ago").arg(min)
        const h = Math.floor(min / 60)
        if (h < 24) return h === 1 ? qsTr("an hour ago") : qsTr("%1 hours ago").arg(h)
        return new Date(ms).toLocaleDateString(Qt.locale(), Locale.ShortFormat)
    }
    function status(d) {
        if (d.syncing) return qsTr("Syncing…")
        if (d.error.length > 0) return d.error
        if (!d.paired) return qsTr("Not paired")
        const when = d.last > 0 ? qsTr("Synced %1").arg(ago(d.last)) : qsTr("Not synced yet")
        const what = d.last > 0 && d.summary.length > 0 ? "\n" + d.summary : ""
        return (d.online ? when : qsTr("Not in reach") + " · " + when) + what
    }
    function startPairing(id, name) {
        pairId = id
        pairName = name
        message = ""
        codeBox.text = ""
        codeBox.forceActiveFocus()
    }
    function pairNow() {
        message = ""
        deviceSync.pair(pairId, codeBox.text)
    }

    Timer {
        interval: 30000
        repeat: true
        running: root.visible && deviceSync.enabled
        onTriggered: root.clock++
    }
    Connections {
        target: deviceSync
        function onPairingFailed(text) { root.message = text }
        function onPaired(name) { root.pairId = "" }
    }

    component Box: TextField {
        id: box
        implicitHeight: 40
        color: Theme.text
        placeholderTextColor: Theme.textMuted
        font.pixelSize: 14
        leftPadding: 14
        selectByMouse: true
        inputMethodHints: Qt.ImhNoPredictiveText
        background: Rectangle {
            radius: 20
            color: Theme.cardHigh
            border.width: 2
            border.color: box.activeFocus ? Theme.primary : "transparent"
        }
    }

    SettingsRow {
        text: qsTr("Sync with your other devices")
        hint: qsTr("Plays, favorites, playlists, smart playlists, instrumental marks and corrected romanization stay the same on your computer and your phone while both have Kaiku open in the same home network. Directly between them: no account, no server. Music is only copied when you send it")
        ToggleSwitch {
            objectName: "setting_sync"
            checked: deviceSync.enabled
            onToggled: deviceSync.enabled = checked
        }
    }
    Label {
        Layout.fillWidth: true
        visible: deviceSync.problem.length > 0
        text: deviceSync.problem
        color: Theme.error
        font.pixelSize: 13
        wrapMode: Text.Wrap
    }

    // the devices
    Column { // (not straight in the layout: rows that change while the page is hidden can crash it, Qt 6.4)
        Layout.fillWidth: true
        visible: deviceRows.count > 0
        spacing: 16
        Repeater {
            id: deviceRows
            model: deviceSync.enabled ? deviceSync.devices : []
            delegate: SettingsRow {
                id: row
                width: parent ? parent.width : 0
                required property var modelData
                objectName: "syncDevice"
                text: modelData.name
                hint: root.clock >= 0 ? root.status(modelData) : ""
                PillButton {
                    objectName: "syncNow"
                    visible: row.modelData.paired
                    enabled: !row.modelData.syncing
                    icon: row.narrow ? "" : "refresh"
                    text: row.narrow ? qsTr("Sync") : qsTr("Sync now")
                    filled: false
                    onClicked: deviceSync.syncNow(row.modelData.id)
                }
                PillButton {
                    objectName: "syncCompare"
                    visible: row.modelData.paired
                    enabled: row.modelData.online
                    text: qsTr("Compare")
                    filled: false
                    onClicked: root.app.compareLibraries(row.modelData.id)
                }
                PillButton {
                    objectName: "syncSend"
                    visible: row.modelData.paired
                    enabled: row.modelData.online || deviceSync.transfer.active === true
                    icon: row.narrow ? "" : "send"
                    text: deviceSync.transfer.active === true ? qsTr("Progress") : row.narrow ? qsTr("Send") : qsTr("Send music")
                    filled: false
                    onClicked: root.app.chooseMusicToSend(row.modelData.id)
                }
                PillButton {
                    objectName: "syncForget"
                    visible: row.modelData.paired && !row.narrow
                    text: qsTr("Forget")
                    filled: false
                    onClicked: deviceSync.forget(row.modelData.id)
                }
                IconButton { // (three words do not fit beside each other on a phone)
                    objectName: "syncForgetIcon"
                    visible: row.modelData.paired && row.narrow
                    implicitWidth: 40
                    implicitHeight: 40
                    icon: "delete"
                    iconSize: 20
                    onClicked: {
                        const id = row.modelData.id
                        root.app.dialog.confirm(qsTr("Forget %1?").arg(row.modelData.name), qsTr("To sync with it again you have to pair it again."),
                                                qsTr("Forget"), true, () => deviceSync.forget(id))
                    }
                }
                PillButton {
                    objectName: "syncPair"
                    visible: !row.modelData.paired
                    icon: "link"
                    text: qsTr("Pair")
                    filled: false
                    onClicked: root.startPairing(row.modelData.id, row.modelData.name)
                }
            }
        }
    }

    SettingsRow {
        visible: deviceSync.hasPaired
        text: qsTr("Music from other devices goes to")
        hint: deviceSync.musicFolder.length > 0 ? library.shownPath(deviceSync.musicFolder) : qsTr("Add a music folder first")
        PillButton {
            objectName: "syncFolder"
            visible: library.folders.length > 1
            text: qsTr("Use the next folder")
            filled: false
            onClicked: deviceSync.musicFolder = library.folders[(library.folders.indexOf(deviceSync.musicFolder) + 1) % library.folders.length]
        }
    }

    SettingsRow {
        visible: deviceSync.hasPaired
        text: qsTr("Convert music on its way")
        hint: converter.whenSending && converter.checked && !converter.available ? converter.hint
              : qsTr("Songs you send or get from here arrive as smaller files. The device that sends them does the work; its own files stay as they are")
        ToggleSwitch {
            objectName: "setting_convertSending"
            checked: converter.whenSending
            onToggled: {
                converter.whenSending = checked
                if (checked) converter.check(true)
            }
        }
    }
    ConvertChoices {
        objectName: "syncConvertChoices"
        namePrefix: "sync_"
        Layout.fillWidth: true
        visible: deviceSync.hasPaired && converter.whenSending
    }
    SettingsRow {
        visible: deviceSync.hasPaired
        text: qsTr("Control from other devices")
        hint: qsTr("Paired devices can see what plays here, control it and move the music here or there")
        ToggleSwitch {
            objectName: "setting_remote"
            checked: deviceSync.remoteAllowed
            onToggled: deviceSync.remoteAllowed = checked
        }
    }
    Component.onCompleted: if (converter.whenSending) converter.check()

    // typing the code of the other one (outside the list: that is made anew whenever a device answers)
    SettingsRow {
        visible: deviceSync.enabled && root.pairId.length > 0
        text: qsTr("Code of %1").arg(root.pairName)
        hint: root.message.length > 0 ? root.message
              : deviceSync.pairingWith.length > 0 ? qsTr("Pairing…")
              : qsTr("On %1, open Settings, Sync, and press “Show a code”").arg(root.pairName)
        Box {
            id: codeBox
            objectName: "syncCode"
            Layout.preferredWidth: 180
            Layout.fillWidth: true
            placeholderText: "XXXX-XXXX-XXXX"
            inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhUppercaseOnly
            onAccepted: root.pairNow()
        }
        PillButton {
            objectName: "syncPairNow"
            enabled: codeBox.text.trim().length > 0 && deviceSync.pairingWith.length === 0
            text: qsTr("Pair")
            onClicked: root.pairNow()
        }
        IconButton {
            objectName: "syncPairCancel"
            implicitWidth: 36
            implicitHeight: 36
            icon: "close"
            iconSize: 18
            onClicked: root.pairId = ""
        }
    }

    SettingsRow {
        visible: deviceSync.enabled
        text: qsTr("Pair another device")
        hint: deviceSync.code.length > 0 ? qsTr("On the other device: Settings, Sync, “Pair” next to %1, then type this code").arg(deviceSync.deviceName)
              : qsTr("Turn on Sync on both. One device shows a code, you type it on the other")
        Label {
            objectName: "syncShownCode"
            visible: deviceSync.code.length > 0
            text: deviceSync.code
            color: Theme.primary
            font.pixelSize: 20
            font.weight: Font.Medium
            font.letterSpacing: 1
        }
        PillButton {
            objectName: "syncShowCode"
            text: deviceSync.code.length > 0 ? qsTr("Hide") : qsTr("Show a code")
            filled: false
            onClicked: deviceSync.code.length > 0 ? deviceSync.hideCode() : deviceSync.showCode()
        }
        PillButton {
            objectName: "syncLook"
            visible: deviceSync.code.length === 0
            icon: "search"
            text: qsTr("Look again")
            filled: false
            onClicked: deviceSync.look()
        }
    }
    SettingsRow {
        visible: deviceSync.enabled
        text: qsTr("The other device does not show up?")
        hint: qsTr("Each device shows its address here: type the other one's. This one: %1. If the computer has a firewall, let port 47817 in (TCP and UDP), or type the phone's address on the computer")
                  .arg(deviceSync.addresses.length > 0 ? deviceSync.addresses.join(", ") : qsTr("not in a network"))
        Box {
            id: addressBox
            objectName: "syncAddress"
            Layout.preferredWidth: 180
            Layout.fillWidth: true
            placeholderText: "192.168.1.20"
            inputMethodHints: Qt.ImhPreferNumbers | Qt.ImhNoPredictiveText
            onAccepted: askButton.clicked()
        }
        PillButton {
            id: askButton
            objectName: "syncAsk"
            text: qsTr("Find")
            filled: false
            enabled: addressBox.text.trim().length > 0
            onClicked: {
                if (deviceSync.askAddress(addressBox.text)) addressBox.text = ""
                else root.app.notify(qsTr("That is not an address like 192.168.1.20"))
            }
        }
    }
    SettingsRow {
        visible: deviceSync.enabled
        text: qsTr("Name of this device")
        hint: qsTr("What the other devices call it")
        Box {
            objectName: "syncName"
            Layout.preferredWidth: 240
            text: deviceSync.deviceName
            onEditingFinished: { deviceSync.deviceName = text; text = Qt.binding(() => deviceSync.deviceName) }
        }
    }
}
