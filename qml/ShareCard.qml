import QtQuick
import QtQuick.Controls.Basic
import Kaiku.Native

// The picture that SharePopup makes: a stretch of listening, or some lines of a song. 360 wide; it is drawn three
// times as large into the file, so nothing in here may be a picture made for 1x (no layers, no Icon).
Rectangle {
    id: root

    property string kind: "year"       // year | lyrics
    property bool tall: false          // 9:16 (a story) instead of 4:5 (a post)
    // year
    property var info: ({})            // library.yearInReview()
    property string period             // "2026", "May 2026", ...
    // lyrics
    property var lines: []
    property string title
    property string artist
    property int trackId: 0

    readonly property color ink: "#ffffff"
    readonly property color dim: Qt.rgba(1, 1, 1, 0.68)
    readonly property int backdrop: kind === "lyrics" ? trackId : ((info.topSongs || [])[0] || {}).coverTrackId || 0

    width: 360
    height: tall ? 640 : 450
    color: "#1a1b26"
    clip: true

    Image {
        anchors.fill: parent
        visible: root.backdrop > 0
        source: root.backdrop > 0 ? "image://cover/" + root.backdrop + "?blur=1&v=" + Library.coverVersion(root.backdrop) : ""
        fillMode: Image.PreserveAspectCrop
        smooth: true
    }
    Rectangle { // dark enough to read on, whatever the cover
        anchors.fill: parent
        gradient: Gradient {
            GradientStop { position: 0.0; color: Qt.rgba(0.05, 0.05, 0.09, root.backdrop > 0 ? 0.55 : 0) }
            GradientStop { position: 1.0; color: Qt.rgba(0.05, 0.05, 0.09, root.backdrop > 0 ? 0.8 : 0) }
        }
    }

    component Words: Label {
        color: root.ink
        elide: Text.ElideRight
        renderType: Text.QtRendering // it is scaled up
    }

    // Drawn at three times the size and scaled down: placeholder icons are sharp in the file then.
    component Pic: Item {
        property alias trackId: big.trackId
        property alias artist: big.artist
        property alias rounding: big.rounding
        property alias fallbackIcon: big.fallbackIcon
        height: width
        CoverImage {
            id: big
            width: parent.width * 3
            height: width
            scale: 1 / 3
            transformOrigin: Item.TopLeft
            ownOnly: true // photos from the internet belong to somebody: not on something you pass on
            pixels: 264
        }
    }

    // ---- listening -----------------------------------------------------------------
    Column {
        visible: root.kind === "year"
        x: 24
        y: root.tall ? 56 : 24
        width: parent.width - 48
        spacing: root.tall ? 22 : 13

        Column {
            width: parent.width
            spacing: 0
            Words {
                width: parent.width
                text: qsTr("My %1 in music").arg(root.period)
                font.pixelSize: 17
                font.weight: Font.Medium
            }
            Words {
                objectName: "shareTime"
                width: parent.width
                text: {
                    const min = Math.round((root.info.listeningMs || 0) / 60000)
                    const d = Math.floor(min / 1440), h = Math.floor(min % 1440 / 60), m = min % 60
                    return d > 0 ? (d === 1 ? qsTr("1 day") : qsTr("%1 days").arg(d)) + (h > 0 ? " " + h + " h" : "")
                         : h > 0 ? h + " h" + (m > 0 ? " " + m + " min" : "") : m + " min"
                }
                font.pixelSize: 44
                font.weight: Font.Bold
                fontSizeMode: Text.HorizontalFit
                minimumPixelSize: 24
            }
            Words {
                width: parent.width
                text: [root.info.plays === 1 ? qsTr("1 play") : qsTr("%1 plays").arg(Number(root.info.plays || 0).toLocaleString(Qt.locale(), "f", 0)),
                       root.info.songs === 1 ? qsTr("1 song") : qsTr("%1 songs").arg(root.info.songs || 0),
                       root.info.artists === 1 ? qsTr("1 artist") : qsTr("%1 artists").arg(root.info.artists || 0)].join(" · ")
                color: root.dim
                font.pixelSize: 13
            }
        }

        Column {
            width: parent.width
            spacing: 8
            visible: (root.info.topArtists || []).length > 0
            Words {
                text: qsTr("Top artists")
                color: root.dim
                font.pixelSize: 12
            }
            Row {
                id: artistsRow
                width: parent.width
                spacing: 12
                Repeater {
                    model: (root.info.topArtists || []).slice(0, 3)
                    delegate: Column {
                        required property var modelData
                        width: (artistsRow.width - 24) / 3
                        spacing: 5
                        Pic {
                            anchors.horizontalCenter: parent.horizontalCenter
                            width: root.tall ? 88 : 66
                            artist: modelData.key || ""
                            trackId: modelData.coverTrackId || 0
                            rounding: 0.5
                            fallbackIcon: "person"
                        }
                        Words {
                            width: parent.width
                            horizontalAlignment: Text.AlignHCenter
                            text: modelData.title
                            font.pixelSize: 13
                            font.weight: Font.Medium
                        }
                    }
                }
            }
        }

        Column {
            width: parent.width
            spacing: 8
            Words {
                text: qsTr("Top songs")
                color: root.dim
                font.pixelSize: 12
            }
            Repeater {
                model: (root.info.topSongs || []).slice(0, root.tall ? 5 : 3)
                delegate: Row {
                    id: songRow
                    required property var modelData
                    width: parent.width
                    spacing: 12
                    Pic {
                        width: 36
                        trackId: songRow.modelData.coverTrackId || 0
                    }
                    Column {
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width - 48
                        Words {
                            width: parent.width
                            text: songRow.modelData.title
                            font.pixelSize: 14
                            font.weight: Font.Medium
                        }
                        Words {
                            width: parent.width
                            text: songRow.modelData.subtitle || ""
                            color: root.dim
                            font.pixelSize: 12
                        }
                    }
                }
            }
        }
    }

    // ---- lyrics ----------------------------------------------------------------------
    Item {
        visible: root.kind === "lyrics"
        anchors.fill: parent
        anchors.margins: 28
        anchors.topMargin: root.tall ? 64 : 28
        anchors.bottomMargin: 58

        Pic {
            id: songCover
            width: 56
            trackId: root.trackId
            rounding: 0.18
        }
        Column {
            anchors.left: songCover.right
            anchors.leftMargin: 14
            anchors.right: parent.right
            anchors.verticalCenter: songCover.verticalCenter
            Words {
                width: parent.width
                text: root.title
                font.pixelSize: 16
                font.weight: Font.Medium
            }
            Words {
                width: parent.width
                text: root.artist
                color: root.dim
                font.pixelSize: 13
            }
        }
        // as large as fits, with more room between the lines of the song than within a line that is wrapped
        Item {
            id: verse
            objectName: "shareLyrics"
            property int size: 27
            readonly property string text: root.lines.join("\n")
            anchors.top: songCover.bottom
            anchors.topMargin: 20
            anchors.bottom: parent.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            onHeightChanged: fit()
            function fit() {
                for (let s = 27; s >= 11; --s) {
                    size = s
                    let h = 0
                    for (let i = 0; i < verseLines.count; ++i) {
                        const l = verseLines.itemAt(i)
                        if (l) h += l.implicitHeight + verseColumn.spacing
                    }
                    if (h - verseColumn.spacing <= height) break
                }
            }
            Column {
                id: verseColumn
                width: parent.width
                anchors.verticalCenter: parent.verticalCenter
                spacing: verse.size * 0.45
                Repeater {
                    id: verseLines
                    model: root.lines
                    onItemAdded: Qt.callLater(verse.fit)
                    onItemRemoved: Qt.callLater(verse.fit)
                    delegate: Words {
                        required property string modelData
                        width: verseColumn.width
                        text: modelData
                        wrapMode: Text.Wrap
                        elide: Text.ElideNone
                        font.pixelSize: verse.size
                        font.weight: Font.Bold
                    }
                }
            }
        }
    }

    Row {
        anchors.left: parent.left
        anchors.leftMargin: 24
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 20
        spacing: 8
        Item {
            width: 22
            height: 22
            AppLogo {
                size: 66
                scale: 1 / 3
                transformOrigin: Item.TopLeft
            }
        }
        Words {
            anchors.verticalCenter: parent.verticalCenter
            text: "Kaiku"
            color: root.dim
            font.pixelSize: 13
            font.weight: Font.Medium
        }
    }
}
