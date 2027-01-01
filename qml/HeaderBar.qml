import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// Above the pages: the title of the page, its buttons, and the field that filters it.
RowLayout {
    id: root

    property var app
    property var pages                          // the page stack (Enter plays what the songs page lists)
    readonly property alias search: search      // the filter field
    signal menuRequested()
    signal downloadOptionsRequested(var button)

    height: root.app.compact ? 48 : 56
    spacing: root.app.compact ? 8 : 16
    IconButton {
        objectName: "menuButton"
        visible: root.app.compact && !root.app.inDetail && !root.app.searchOpen
        icon: "menu"
        iconColor: Theme.text
        onClicked: root.menuRequested()
    }
    IconButton {
        objectName: "backButton"
        visible: root.app.inDetail
        implicitWidth: 48
        implicitHeight: 48
        icon: "arrowBack"
        iconColor: Theme.text
        onClicked: root.app.back()
    }
    Label {
        visible: !root.app.inDetail && !(root.app.compact && root.app.searchOpen)
        Layout.leftMargin: root.app.compact ? 0 : 12
        Layout.fillWidth: root.app.compact
        elide: Text.ElideRight
        text: root.app.sectionTitles[root.app.section]
        color: Theme.text
        font.pixelSize: root.app.compact ? 22 : 28
        font.weight: Font.Medium
    }
    Label {
        Layout.alignment: Qt.AlignBottom
        Layout.bottomMargin: 8
        visible: !root.app.compact && !root.app.inDetail && root.app.searchTarget !== null && root.app.searchTarget.totalCount > 0
        text: root.app.searchTarget === null ? "" : root.app.searchTarget.filter.length > 0
              ? qsTr("%1 of %2").arg(root.app.searchTarget.count).arg(root.app.searchTarget.kindCount ?? root.app.searchTarget.totalCount)
              : (root.app.searchTarget.kindCount ?? root.app.searchTarget.totalCount)
        color: Theme.textMuted
        font.pixelSize: 14
    }
    Item {
        Layout.fillWidth: true
        visible: !root.app.compact || root.app.inDetail
    }
    PillButton {
        id: downloadOptionsButton
        objectName: "downloadOptionsButton"
        visible: root.app.section === "downloads" && !root.app.inDetail
        icon: "tune"
        text: root.app.compact ? "" : qsTr("Options")
        filled: false
        onClicked: root.downloadOptionsRequested(downloadOptionsButton)
    }
    PillButton {
        objectName: "newSmartButton"
        visible: root.app.section === "playlists" && !root.app.inDetail
        icon: "tune"
        text: root.app.compact ? "" : qsTr("New smart playlist")
        filled: false
        onClicked: root.app.newSmart()
    }
    PillButton {
        objectName: "newPlaylistButton"
        visible: root.app.section === "playlists" && !root.app.inDetail
        icon: "add"
        text: root.app.compact ? "" : qsTr("New playlist")
        onClicked: root.app.newPlaylist()
    }
    Rectangle {
        visible: root.app.searchable && (!root.app.compact || root.app.searchOpen)
        // 340 when there is room; shrinks when a side panel takes space
        Layout.preferredWidth: Math.max(160, Math.min(340, root.width - 330))
        Layout.fillWidth: root.app.compact
        Layout.fillHeight: true
        radius: height / 2
        color: Theme.card
        border.color: search.activeFocus ? Theme.primary : "transparent"
        border.width: 2
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 18
            anchors.rightMargin: 8
            spacing: 10
            Icon {
                name: "search"
                color: Theme.textMuted
                size: 22
            }
            TextField {
                id: search
                objectName: "searchField"
                Layout.fillWidth: true
                Layout.fillHeight: true
                placeholderText: root.app.inDetail ? qsTr("Search this page")
                               : root.app.section === "albums" ? qsTr("Search albums")
                               : root.app.section === "artists" ? qsTr("Search artists")
                               : root.app.section === "favorites" ? qsTr("Search favorites")
                               : qsTr("Search songs, artists, albums")
                placeholderTextColor: Theme.textMuted
                color: Theme.text
                font.pixelSize: 15
                verticalAlignment: TextInput.AlignVCenter
                selectByMouse: true
                background: null
                onTextChanged: if (root.app.searchTarget)
                    root.app.searchTarget.filter = text
                Keys.onEscapePressed: {
                    text = ""
                    root.app.focusPage()
                }
                // the phone's keyboard says "Done": it only puts the keyboard away
                EnterKey.type: Qt.EnterKeyDone
                function enter() {
                    if (root.app.compact) {
                        root.app.dropSearchFocus()
                    } else if (root.app.section === "songs" && !root.app.inDetail && root.pages.songs.list.count > 0) {
                        Player.playModel(Library.tracks, 0)
                        root.app.focusPage()
                    }
                }
                Keys.onReturnPressed: enter()
                Keys.onEnterPressed: enter()
            }
            IconButton {
                implicitWidth: 36
                implicitHeight: 36
                icon: "close"
                iconSize: 18
                visible: search.text.length > 0 || root.app.compact
                onClicked: {
                    search.text = ""
                    if (root.app.compact)
                        root.app.searchOpen = false
                }
            }
        }
    }
    IconButton { // (the computer has it in the player bar, which a phone only shows while there is a song)
        objectName: "headerDevices"
        visible: root.app.compact && root.app.section === "home" && !root.app.inDetail && DeviceSync.hasPaired
        icon: "devices"
        onClicked: root.app.openDevice("")
    }
    IconButton {
        objectName: "globalSearchButton"
        visible: !(root.app.compact && root.app.searchOpen)
        icon: "search"
        // a phone has one search button: it filters the page when the page can be filtered
        onClicked: {
            if (root.app.compact && root.app.searchable) {
                root.app.searchOpen = true
                search.forceActiveFocus()
            } else {
                root.app.openSearch()
            }
        }
    }
}
