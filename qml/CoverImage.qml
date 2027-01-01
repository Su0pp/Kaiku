import QtQuick
import Kaiku.Native

// A cover with rounded corners (done in the image provider), or a placeholder
// icon when the track has none. Set the size from outside; it stays square.
Rectangle {
    id: root

    property int trackId: 0          // track to take the cover from, 0 = none
    property string artist: ""       // an artist's name: their picture instead, if there is one
    property bool ownOnly: false     // only pictures of your own (see ShareCard)
    readonly property string picture: {
        ArtistPictures.revision
        if (artist.length === 0) return ""
        if (ownOnly && !["chosen", "folder"].includes(ArtistPictures.info(artist).source)) return ""
        return ArtistPictures.imageId(artist)
    }
    property real rounding: 0.2      // corner radius as a fraction of the side, 0.5 = circle
    property int pixels: 256         // size the image is decoded at
    property string fallbackIcon: "note"

    radius: width * rounding
    color: Theme.cardHigh

    Icon {
        anchors.centerIn: parent
        visible: img.status !== Image.Ready
        name: root.fallbackIcon
        color: Theme.textMuted
        size: root.width * 0.42
    }
    Image {
        id: img
        anchors.fill: parent
        // the version changes only when this track's cover does; coverRevision just makes it be asked again
        source: { Library.coverRevision; return root.picture.length > 0 ? "image://cover/" + root.picture + "?r=" + root.rounding : root.trackId > 0 ? "image://cover/" + root.trackId + "?r=" + root.rounding + "&v=" + Library.coverVersion(root.trackId) : "" }
        sourceSize: Qt.size(root.pixels, root.pixels)
        fillMode: Image.PreserveAspectFit
        asynchronous: true
        cache: true
    }
}
