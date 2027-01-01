import QtQuick
import QtQuick.Controls.Basic
import Kaiku.Native

// Songs marked with the heart, newest first.
Item {
    id: root

    property var app
    readonly property var tracks: Library.favorites
    readonly property alias list: list

    TrackList {
        id: list
        objectName: "favoritesList"
        anchors.fill: parent
        app: root.app
        kind: "songs"
        model: root.tracks
        visible: count > 0
        onRowActivated: (row) => Player.playModel(root.tracks, row)
    }

    EmptyState {
        anchors.centerIn: parent
        visible: root.tracks.totalCount === 0
        icon: "heart"
        title: qsTr("No favorites yet")
        subtitle: qsTr("Press the heart next to the song that is playing, or use “Add to favorites” on any song.")
    }
    EmptyState {
        anchors.centerIn: parent
        visible: root.tracks.totalCount > 0 && root.tracks.count === 0
        icon: "search"
        title: qsTr("No matches")
        subtitle: qsTr("None of your favorites match “%1”.").arg(root.tracks.filter)
    }
}
