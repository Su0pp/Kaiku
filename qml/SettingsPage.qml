import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Everything you can change in one place.
Item {
    id: root

    property var app
    readonly property alias flick: flick

    Flickable {
        id: flick
        anchors.fill: parent
        clip: true
        contentWidth: width
        contentHeight: column.implicitHeight + (root.app ? root.app.barSpace : 12)
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
        WheelScroll { view: flick }

        ColumnLayout {
            id: column
            x: 0
            width: Math.min(flick.width - 12, 760)
            spacing: 12

            // ---- library -----------------------------------------------------------
            SettingsSection {
                Layout.fillWidth: true
                title: qsTr("Library")

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    Label {
                        text: qsTr("Music folders")
                        color: Theme.text
                        font.pixelSize: 15
                    }
                    Column { // (not straight in the layout: rows that change while hidden can crash it, Qt 6.4)
                        Layout.fillWidth: true
                        visible: folderRows.count > 0
                        spacing: 6
                        Repeater {
                            id: folderRows
                            model: library.folders
                            delegate: RowLayout {
                                id: folderRow
                                required property int index
                                required property string modelData
                                width: parent ? parent.width : 0
                                spacing: 10
                                Icon {
                                    name: "folder"
                                    size: 20
                                    color: Theme.textDim
                                }
                                Label {
                                    objectName: "settingsFolder"
                                    Layout.fillWidth: true
                                    text: library.shownPath(folderRow.modelData)
                                    color: Theme.textDim
                                    font.pixelSize: 13
                                    elide: Text.ElideMiddle
                                }
                                IconButton {
                                    objectName: "removeFolder"
                                    implicitWidth: 36
                                    implicitHeight: 36
                                    icon: "close"
                                    iconSize: 18
                                    onClicked: library.removeFolder(folderRow.modelData)
                                }
                            }
                        }
                    }
                    Label {
                        visible: library.folders.length === 0
                        text: qsTr("No folders yet.")
                        color: Theme.textMuted
                        font.pixelSize: 13
                    }
                    RowLayout {
                        Layout.topMargin: 4
                        spacing: 10
                        PillButton {
                            objectName: "settingsAddFolder"
                            icon: "add"
                            text: qsTr("Add folder")
                            filled: false
                            onClicked: root.app.chooseFolder()
                        }
                        PillButton {
                            objectName: "settingsScan"
                            icon: "refresh"
                            text: qsTr("Scan now")
                            filled: false
                            enabled: !library.scanning && library.folders.length > 0
                            onClicked: library.rescan()
                        }
                        Label {
                            Layout.fillWidth: true
                            text: library.scanning ? (library.scanTotal > 0 ? qsTr("Scanning… %1 / %2").arg(library.scanDone).arg(library.scanTotal)
                                                                           : qsTr("Looking for music…"))
                                                   : library.lastScanSummary
                            color: Theme.textMuted
                            font.pixelSize: 12
                            elide: Text.ElideRight
                        }
                    }
                }
                SettingsRow {
                    visible: !platform.isMobile // a phone has no keyboard to speak of
                    text: qsTr("Keyboard shortcuts")
                    hint: qsTr("See every shortcut and change the keys (Ctrl+/ opens this list anywhere)")
                    PillButton {
                        objectName: "settingsShortcuts"
                        icon: "tune"
                        text: qsTr("Show shortcuts")
                        filled: false
                        onClicked: root.app.goTo("shortcuts")
                    }
                }
                SettingsRow {
                    text: qsTr("Match tags on MusicBrainz")
                    hint: qsTr("Adds “Match on MusicBrainz…” to the song menu. Only the artist, album and title you search for are sent, and only when you search")
                    ToggleSwitch {
                        objectName: "setting_musicBrainz"
                        checked: appSettings.musicBrainz
                        onToggled: appSettings.musicBrainz = checked
                    }
                }
                SettingsRow {
                    text: qsTr("AcoustID key")
                    hint: musicbrainz.soundHint.length > 0 ? musicbrainz.soundHint
                          : qsTr("Songs can be identified by their sound in the MusicBrainz window. Free keys: acoustid.org/new-application")
                    TextField {
                        id: keyBox
                        objectName: "setting_acoustidKey"
                        Layout.preferredWidth: 240
                        implicitHeight: 40
                        text: appSettings.acoustidKey
                        placeholderText: qsTr("application key")
                        placeholderTextColor: Theme.textMuted
                        color: Theme.text
                        font.pixelSize: 14
                        leftPadding: 14
                        selectByMouse: true
                        background: Rectangle {
                            radius: 20
                            color: Theme.cardHigh
                            border.width: 2
                            border.color: keyBox.activeFocus ? Theme.primary : "transparent"
                        }
                        onEditingFinished: appSettings.acoustidKey = text
                    }
                }
                SettingsRow {
                    visible: platform.isAndroid
                    text: qsTr("Show lyrics on the widget")
                    hint: qsTr("The line being sung shows on the home-screen widget, for songs with synced lyrics")
                    ToggleSwitch {
                        objectName: "setting_widgetLyrics"
                        checked: appSettings.widgetLyrics
                        onToggled: appSettings.widgetLyrics = checked
                    }
                }
                SettingsRow {
                    visible: platform.isAndroid
                    text: qsTr("Resume when headphones connect")
                    hint: qsTr("Music that stopped because the headphones or Bluetooth speaker were unplugged or went out of range carries on when they are connected again (within 10 minutes)")
                    ToggleSwitch {
                        objectName: "setting_resumeOnHeadphones"
                        checked: appSettings.resumeOnHeadphones
                        onToggled: appSettings.resumeOnHeadphones = checked
                    }
                }
                SettingsRow {
                    text: qsTr("Watch folders for changes")
                    hint: platform.isMobile ? qsTr("New, changed and removed music files are picked up when you come back to Kaiku, and every few minutes while it is open")
                                            : qsTr("New, changed and removed music files are picked up by themselves, a moment after they appear")
                    ToggleSwitch {
                        objectName: "setting_watchLibrary"
                        checked: appSettings.watchLibrary
                        onToggled: appSettings.watchLibrary = checked
                    }
                }
            }

            // ---- playback ----------------------------------------------------------
            SettingsSection {
                Layout.fillWidth: true
                title: qsTr("Playback")

                SettingsRow {
                    text: qsTr("Resume where you left off")
                    hint: qsTr("Bring back the last queue and song, paused at the point you reached, when Kaiku starts")
                    ToggleSwitch {
                        objectName: "setting_resumeSession"
                        checked: appSettings.resumeSession
                        onToggled: appSettings.resumeSession = checked
                    }
                }
                SettingsRow {
                    text: qsTr("Volume levelling (ReplayGain)")
                    hint: qsTr("Plays songs at an even loudness, using the ReplayGain tags in the files")
                    Repeater {
                        model: [{key: "no", label: qsTr("Off")}, {key: "track", label: qsTr("Track")}, {key: "album", label: qsTr("Album")}]
                        delegate: Rectangle {
                            id: gainChip
                            required property var modelData
                            readonly property bool selected: player.replayGain === modelData.key
                            objectName: "replayGain_" + modelData.key
                            implicitWidth: gainLabel.implicitWidth + 28
                            implicitHeight: 36
                            radius: 18
                            color: selected ? Theme.primaryContainer : Theme.cardHigh
                            border.color: selected ? Theme.primary : "transparent"
                            Label {
                                id: gainLabel
                                anchors.centerIn: parent
                                text: gainChip.modelData.label
                                color: gainChip.selected ? Theme.text : Theme.textDim
                                font.pixelSize: 13
                            }
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: player.replayGain = gainChip.modelData.key
                            }
                        }
                    }
                }
                SettingsRow {
                    visible: !platform.isMobile // Android decides by itself
                    text: qsTr("Audio output")
                    hint: qsTr("Also opens with a right click on the volume button. An output that is not connected is used again when it is back")
                    onVisibleChanged: if (visible) player.refreshAudioDevices()
                    Component.onCompleted: if (visible) player.refreshAudioDevices()
                    PillButton {
                        id: outputButton
                        objectName: "setting_output"
                        Layout.maximumWidth: 260
                        filled: false
                        text: {
                            for (const d of player.audioDevices)
                                if (d.name === player.audioDevice)
                                    return d.missing ? qsTr("%1 (not connected)").arg(d.label) : d.label
                            return qsTr("System default")
                        }
                        onClicked: root.app.openOutputs(outputButton)
                    }
                }
                SettingsRow {
                    text: qsTr("Keep playing when the queue ends")
                    hint: qsTr("Goes on with songs from your library that fit: the same artists and genres, and songs you often play together")
                    ToggleSwitch {
                        objectName: "setting_autoplay"
                        checked: appSettings.autoplay
                        onToggled: appSettings.autoplay = checked
                    }
                }
                SettingsRow {
                    text: qsTr("Crossfade")
                    hint: qsTr("The end of a song fades out while the next one fades in. Without it, songs follow each other gaplessly")
                    Repeater {
                        model: [0, 2, 4, 6, 8, 12]
                        delegate: Rectangle {
                            id: fadeChip
                            required property int modelData
                            readonly property bool selected: player.crossfadeSeconds === modelData
                            objectName: "crossfade_" + modelData
                            implicitWidth: fadeLabel.implicitWidth + 28
                            implicitHeight: 36
                            radius: 18
                            color: selected ? Theme.primaryContainer : Theme.cardHigh
                            border.color: selected ? Theme.primary : "transparent"
                            Label {
                                id: fadeLabel
                                anchors.centerIn: parent
                                text: fadeChip.modelData === 0 ? qsTr("Off") : qsTr("%1 s").arg(fadeChip.modelData)
                                color: fadeChip.selected ? Theme.text : Theme.textDim
                                font.pixelSize: 13
                            }
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: player.crossfadeSeconds = fadeChip.modelData
                            }
                        }
                    }
                }
                SettingsRow {
                    enabled: player.crossfadeSeconds > 0
                    text: qsTr("Keep albums gapless")
                    hint: qsTr("No fade between songs that follow each other on the same album (live albums, concept albums)")
                    ToggleSwitch {
                        objectName: "setting_crossfadeKeepAlbums"
                        checked: player.crossfadeKeepAlbums
                        onToggled: player.crossfadeKeepAlbums = checked
                    }
                }
                SettingsRow {
                    text: qsTr("Measure loudness")
                    hint: gainScanner.status === "running" ? qsTr("Measuring… %1 / %2").arg(gainScanner.done).arg(gainScanner.total)
                          : gainScanner.message.length > 0 ? gainScanner.message
                          : !gainScanner.available ? gainScanner.hint
                          : qsTr("Writes ReplayGain tags into songs that have none, so volume levelling works. The songs' files are changed (tags only)")
                    PillButton {
                        objectName: "gainMissing"
                        text: qsTr("Songs without tags")
                        filled: false
                        enabled: gainScanner.available && gainScanner.status !== "running" && library.tracks.totalCount > 0
                        onClicked: gainScanner.startAll(true)
                    }
                    PillButton {
                        objectName: "gainStop"
                        visible: gainScanner.status === "running"
                        text: qsTr("Stop")
                        filled: false
                        onClicked: gainScanner.cancel()
                    }
                }
                SettingsRow {
                    text: qsTr("Fetch missing lyrics online")
                    hint: qsTr("Songs without lyrics of their own are looked up on LRCLIB")
                    ToggleSwitch {
                        objectName: "setting_onlineLyrics"
                        checked: lyrics.onlineEnabled
                        onToggled: lyrics.onlineEnabled = checked
                    }
                }
                SettingsRow {
                    text: qsTr("Show lyrics in Latin letters")
                    hint: qsTr("Japanese, Chinese, Korean and Cyrillic lyrics get their romanization under each line")
                    ToggleSwitch {
                        objectName: "setting_romanize"
                        checked: lyrics.romanize
                        onToggled: lyrics.romanize = checked
                    }
                }
            }

            // ---- sound -------------------------------------------------------------
            SettingsSection {
                Layout.fillWidth: true
                title: qsTr("Equalizer")

                SettingsRow {
                    text: qsTr("Equalizer")
                    hint: qsTr("Ten bands and a preamp, with presets of your own. The same as the button beside the volume.")
                    ToggleSwitch {
                        objectName: "setting_equalizer"
                        checked: equalizer.enabled
                        onToggled: equalizer.enabled = checked
                    }
                    PillButton {
                        objectName: "settingsEqualizer"
                        icon: "tune"
                        text: qsTr("Adjust")
                        filled: false
                        onClicked: root.app.openEqualizer()
                    }
                }
            }

            // ---- mini player -------------------------------------------------------
            SettingsSection {
                Layout.fillWidth: true
                visible: !platform.isMobile
                title: qsTr("Mini player")

                SettingsRow {
                    text: qsTr("Keep above other windows")
                    hint: qsTr("The small player stays on top. Some Wayland compositors ignore this: with Hyprland, add a window rule for the title \"Kaiku Mini\" instead.")
                    ToggleSwitch {
                        objectName: "setting_miniOnTop"
                        checked: appSettings.miniOnTop
                        onToggled: appSettings.miniOnTop = checked
                    }
                }
            }

            // ---- appearance ---------------------------------------------------------
            SettingsSection {
                Layout.fillWidth: true
                title: qsTr("Appearance")

                SettingsRow {
                    text: qsTr("Colours follow the cover")
                    hint: qsTr("The accent colours (buttons, highlights, the playing song) take their tone from the cover of the song that plays. The dark Tokyo Night surfaces stay. Covers without colour keep the standard blue and purple.")
                    ToggleSwitch {
                        objectName: "setting_coverTheme"
                        checked: appSettings.coverTheme
                        onToggled: appSettings.coverTheme = checked
                    }
                }
            }

            // ---- visualizer ---------------------------------------------------------
            SettingsSection {
                Layout.fillWidth: true
                title: qsTr("Visualizer")

                SettingsRow {
                    text: qsTr("Waveform seek bar")
                    hint: qsTr("The full-screen player shows how loud the song is over its length, instead of a plain line")
                    ToggleSwitch {
                        objectName: "setting_waveform"
                        checked: appSettings.waveformSeek
                        onToggled: appSettings.waveformSeek = checked
                    }
                }
                SettingsRow {
                    text: qsTr("Spectrum")
                    hint: qsTr("How the full-screen player draws the sound, and in which colours. The same choices are in the chart button there.")
                    VisualizerChoices {
                        objectName: "settingsVisualizer"
                        Layout.preferredWidth: 360
                    }
                }
            }

            // ---- backup ------------------------------------------------------------
            SettingsSection {
                Layout.fillWidth: true
                title: qsTr("Backup")

                SettingsRow {
                    text: qsTr("Your data")
                    hint: qsTr("Playlists, hearts, listening history, instrumental marks and smart playlists go into one file. Restoring finds the songs again even if your music folder moved, and only adds what is missing.")
                    PillButton {
                        objectName: "settingsBackup"
                        icon: "download"
                        text: qsTr("Back up")
                        filled: false
                        onClicked: root.app.backupData()
                    }
                    PillButton {
                        objectName: "settingsRestore"
                        icon: "folder"
                        text: qsTr("Restore")
                        filled: false
                        onClicked: root.app.restoreData()
                    }
                }
            }

            // ---- artist pictures ---------------------------------------------------
            SettingsSection {
                Layout.fillWidth: true
                title: qsTr("Artist pictures")

                SettingsRow {
                    text: qsTr("Look for pictures online")
                    hint: qsTr("When you open an artist. The name goes to MusicBrainz, which leads to a photo on Wikimedia Commons. Without a picture there is an album cover, as always")
                    ToggleSwitch {
                        objectName: "setting_artistPictures"
                        checked: artistPictures.online
                        onToggled: artistPictures.online = checked
                    }
                }
                SettingsRow {
                    visible: artistPictures.online
                    text: qsTr("fanart.tv key")
                    hint: artistPictures.keyProblem.length > 0 ? artistPictures.keyProblem
                          : qsTr("Optional: finds more artists. Make an account on fanart.tv and ask for a project key at fanart.tv/get-an-api-key (a personal key does not work by itself)")
                    TextField {
                        id: fanartKey
                        objectName: "setting_fanartKey"
                        Layout.preferredWidth: 240
                        Layout.fillWidth: platform.isMobile
                        implicitHeight: 40
                        text: artistPictures.fanartKey
                        placeholderText: qsTr("Project key")
                        color: Theme.text
                        placeholderTextColor: Theme.textMuted
                        font.pixelSize: 14
                        leftPadding: 14
                        selectByMouse: true
                        inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                        onEditingFinished: artistPictures.fanartKey = text
                        background: Rectangle {
                            radius: 20
                            color: Theme.cardHigh
                            border.width: 2
                            border.color: fanartKey.activeFocus ? Theme.primary : "transparent"
                        }
                    }
                }
                SettingsRow {
                    visible: artistPictures.online
                    text: qsTr("All artists")
                    hint: artistPictures.running ? qsTr("%1 of %2 looked up, %3 found: %4").arg(artistPictures.done).arg(artistPictures.total).arg(artistPictures.found).arg(artistPictures.current)
                          : artistPictures.message.length > 0 ? artistPictures.message
                          : qsTr("Looks up everyone without a picture, a few seconds each. You can go on using Kaiku meanwhile")
                    PillButton {
                        objectName: "artistsFetchAll"
                        filled: false
                        text: artistPictures.running ? qsTr("Stop") : qsTr("Find pictures")
                        onClicked: artistPictures.running ? artistPictures.stop() : artistPictures.fetchAll()
                    }
                }
                SettingsRow {
                    text: qsTr("Your own pictures")
                    hint: qsTr("Pick one with the button on an artist's page, or put artist.jpg into the artist's folder")
                }
            }

            // ---- sync --------------------------------------------------------------
            SyncSettings {
                objectName: "syncSettings"
                Layout.fillWidth: true
                app: root.app
            }

            // ---- discord -----------------------------------------------------------
            SettingsSection {
                Layout.fillWidth: true
                visible: !platform.isMobile
                title: qsTr("Discord")

                SettingsRow {
                    text: qsTr("Show what I'm listening to")
                    hint: appSettings.discordPresence && appSettings.discordStatus.length > 0 ? appSettings.discordStatus
                          : qsTr("“Listening to Kaiku” with the song, the artist and a progress bar on your Discord profile. Shows on every Discord client that is running (the official one, Vesktop, Legcord)")
                    ToggleSwitch {
                        objectName: "setting_discordPresence"
                        checked: appSettings.discordPresence
                        onToggled: appSettings.discordPresence = checked
                    }
                }
                SettingsRow {
                    text: qsTr("Own application (optional)")
                    hint: qsTr("Leave empty to use Kaiku's own. Only for showing it under another Discord application of yours (discord.com/developers): its name is what “Listening to …” shows, and an art asset named kaiku is its picture")
                    TextField {
                        id: discordBox
                        objectName: "setting_discordClientId"
                        Layout.preferredWidth: 240
                        implicitHeight: 40
                        text: appSettings.discordClientId
                        placeholderText: qsTr("Kaiku's own")
                        placeholderTextColor: Theme.textMuted
                        color: Theme.text
                        font.pixelSize: 14
                        leftPadding: 14
                        selectByMouse: true
                        inputMethodHints: Qt.ImhDigitsOnly
                        background: Rectangle {
                            radius: 20
                            color: Theme.cardHigh
                            border.width: 2
                            border.color: discordBox.activeFocus ? Theme.primary : "transparent"
                        }
                        onEditingFinished: appSettings.discordClientId = text
                    }
                }
                SettingsRow {
                    enabled: appSettings.discordPresence
                    text: qsTr("Show the album cover")
                    hint: qsTr("For songs tagged with their MusicBrainz release, Discord fetches the cover from the Cover Art Archive. Other songs show the Kaiku picture")
                    ToggleSwitch {
                        objectName: "setting_discordCover"
                        checked: appSettings.discordCover
                        onToggled: appSettings.discordCover = checked
                    }
                }
            }

            // ---- window ------------------------------------------------------------
            SettingsSection {
                Layout.fillWidth: true
                visible: !platform.isMobile // the tray, window closing and the mouse wheel are desktop things
                title: qsTr("Window")

                SettingsRow {
                    enabled: appSettings.trayAvailable
                    text: qsTr("Close to the system tray")
                    hint: appSettings.trayAvailable ? qsTr("The close button hides Kaiku and the music keeps playing. Quit from the tray icon's menu.")
                                                    : qsTr("No system tray was found on this desktop, so closing the window quits.")
                    ToggleSwitch {
                        objectName: "setting_closeToTray"
                        checked: appSettings.closeToTray
                        onToggled: appSettings.closeToTray = checked
                    }
                }
                SettingsRow {
                    enabled: appSettings.trayAvailable
                    text: qsTr("Start in the tray")
                    hint: qsTr("Open without showing the window; click the tray icon to show it")
                    ToggleSwitch {
                        objectName: "setting_startMinimized"
                        checked: appSettings.startMinimized
                        onToggled: appSettings.startMinimized = checked
                    }
                }
                SettingsRow {
                    text: qsTr("Now playing notification")
                    hint: qsTr("A desktop notification with the cover, title and artist when a song starts")
                    ToggleSwitch {
                        objectName: "setting_nowPlayingNotice"
                        checked: appSettings.nowPlayingNotice
                        onToggled: appSettings.nowPlayingNotice = checked
                    }
                }
                SettingsRow {
                    enabled: appSettings.nowPlayingNotice
                    text: qsTr("Only when Kaiku is not in front")
                    hint: qsTr("No notification while the window is the one you are looking at")
                    ToggleSwitch {
                        objectName: "setting_nowPlayingNoticeBackgroundOnly"
                        checked: appSettings.nowPlayingNoticeBackgroundOnly
                        onToggled: appSettings.nowPlayingNoticeBackgroundOnly = checked
                    }
                }
                SettingsRow {
                    text: qsTr("Smooth scrolling")
                    hint: qsTr("The mouse wheel glides to its place instead of jumping")
                    ToggleSwitch {
                        objectName: "setting_smoothScrolling"
                        checked: appSettings.smoothScrolling
                        onToggled: appSettings.smoothScrolling = checked
                    }
                }
            }

            // ---- updates -----------------------------------------------------------
            SettingsSection {
                Layout.fillWidth: true
                title: qsTr("Updates")

                SettingsRow {
                    text: qsTr("Check for new versions")
                    hint: updates.enabled ? qsTr("Asks GitHub every time Kaiku starts, and once a day while it stays open. Nothing is downloaded or installed by itself")
                                          : qsTr("Only when you press “Check now”")
                    Repeater {
                        model: [{on: true, label: qsTr("Automatic")}, {on: false, label: qsTr("Manual")}]
                        delegate: Rectangle {
                            id: updatesChip
                            required property var modelData
                            readonly property bool selected: updates.enabled === modelData.on
                            objectName: modelData.on ? "updatesAutomatic" : "updatesManual"
                            implicitWidth: updatesLabel.implicitWidth + 28
                            implicitHeight: 36
                            radius: 18
                            color: selected ? Theme.primaryContainer : Theme.cardHigh
                            border.color: selected ? Theme.primary : "transparent"
                            Label {
                                id: updatesLabel
                                anchors.centerIn: parent
                                text: updatesChip.modelData.label
                                color: updatesChip.selected ? Theme.text : Theme.textDim
                                font.pixelSize: 13
                            }
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: updates.enabled = updatesChip.modelData.on
                            }
                        }
                    }
                }
                SettingsRow {
                    text: qsTr("Kaiku %1").arg(updates.current)
                    hint: updates.checking ? qsTr("Checking…") : updates.page.toString().length > 0 ? (updates.message + " " + updates.hint).trim() : updates.message
                    PillButton {
                        objectName: "updatesShow"
                        visible: updates.page.toString().length > 0
                        text: qsTr("Show")
                        onClicked: Qt.openUrlExternally(updates.page)
                    }
                    PillButton {
                        objectName: "updatesCheck"
                        filled: false
                        enabled: !updates.checking
                        text: qsTr("Check now")
                        onClicked: updates.checkNow()
                    }
                }
            }
        }
    }
}
