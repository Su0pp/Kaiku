import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// What is missing or doubtful in the library's tags. Each line opens the songs it is about.
Item {
    id: root

    property var app
    readonly property alias flick: flick
    // library.healthRevision: asked again whenever the library is reloaded (after every tag edit too)
    readonly property var report: { Library.healthRevision; return Library.healthReport() }
    readonly property int problems: {
        let n = 0
        for (const c of report)
            if (c.severity === "tags")
                n += c.count
        return n
    }
    readonly property int total: Library.tracks.totalCount
    // the lyrics check runs in the background each time the page is shown; the line says so until it has an answer
    onVisibleChanged: if (visible) Library.checkLyrics()
    Component.onCompleted: if (visible) Library.checkLyrics()
    readonly property bool allGood: report.every(c => c.severity !== "tags" || c.count === 0)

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
            width: Math.min(flick.width - 12, 820)
            spacing: 8

            Label {
                objectName: "healthSummary"
                Layout.fillWidth: true
                Layout.leftMargin: 4
                Layout.bottomMargin: 6
                wrapMode: Text.WordWrap
                color: root.allGood ? Theme.primary : Theme.textDim
                font.pixelSize: 15
                text: root.total === 0 ? qsTr("There is no music in the library yet.")
                      : root.allGood ? qsTr("All %1 songs have the basic tags.").arg(root.total)
                      : qsTr("Pick a line to see the songs, then fix them with “Edit tags…” or “Match on MusicBrainz…” in their menu.")
            }

            Label {
                objectName: "lyricsFetchMessage"
                Layout.fillWidth: true
                Layout.leftMargin: 4
                visible: LyricsFetcher.status === "done" && LyricsFetcher.message.length > 0
                wrapMode: Text.WordWrap
                color: Theme.textDim
                font.pixelSize: 14
                text: LyricsFetcher.message
            }

            Label {
                objectName: "coverFetchMessage"
                Layout.fillWidth: true
                Layout.leftMargin: 4
                visible: CoverFetcher.status === "done" && CoverFetcher.message.length > 0
                wrapMode: Text.WordWrap
                color: Theme.textDim
                font.pixelSize: 14
                text: CoverFetcher.message
            }

            Column { // (not straight in the layout: rows that change while hidden can crash it, Qt 6.4)
                Layout.fillWidth: true
                visible: reportRows.count > 0
                spacing: 8
                Repeater {
                    id: reportRows
                    model: root.total > 0 ? root.report : []
                    delegate: Rectangle {
                        id: row
                        required property var modelData
                        readonly property bool pending: modelData.pending === true
                        readonly property bool clean: modelData.count === 0 && !pending
                        // is there a button (or a progress) for this line?
                        readonly property bool hasActions: modelData.key === "no-lyrics" ? LyricsFetcher.status === "running" || (!clean && !pending)
                                                           : modelData.key === "no-cover" ? CoverFetcher.status === "running" || (!clean && !pending)
                                                           : modelData.key === "unmatched" ? AppSettings.musicBrainz && !clean
                                                           : modelData.key === "duplicates" && !clean
                        objectName: "healthRow_" + modelData.key
                        width: parent ? parent.width : 0
                        implicitHeight: textCol.implicitHeight + 28
                        radius: Theme.radiusM
                        color: !clean && rowHover.hovered ? Theme.cardHigh : Theme.card

                        RowLayout {
                            id: mainRow
                            anchors.fill: parent
                            anchors.leftMargin: 18
                            anchors.rightMargin: 18
                            spacing: 16

                            Icon {
                                name: row.clean ? "check" : row.modelData.severity === "tags" ? "warning" : "note"
                                size: 24
                                color: row.clean ? Theme.primary : row.modelData.severity === "tags" ? Theme.error : Theme.textMuted
                            }
                            ColumnLayout {
                                id: textCol
                                Layout.fillWidth: true
                                Layout.fillHeight: false // as high as its text, so that it sits in the middle
                                Layout.alignment: Qt.AlignVCenter
                                spacing: 2
                                Label {
                                    objectName: "healthTitle_" + row.modelData.key
                                    Layout.fillWidth: true
                                    wrapMode: Platform.isMobile ? Text.WordWrap : Text.NoWrap
                                    text: row.modelData.title
                                    color: Theme.text
                                    font.pixelSize: 16
                                    font.weight: Font.Medium
                                    elide: Text.ElideRight
                                }
                                Label {
                                    Layout.fillWidth: true
                                    visible: text.length > 0 && !row.clean
                                    text: row.modelData.hint
                                    color: Theme.textMuted
                                    font.pixelSize: 13
                                    wrapMode: Text.WordWrap
                                }
                            }
                            RowLayout { // the actions: right of the line on a desktop, under its text on a phone
                                id: actions
                                visible: row.hasActions
                                parent: Platform.isMobile ? textCol : mainRow
                                Layout.topMargin: Platform.isMobile ? 6 : 0
                                spacing: 16
                                PillButton {
                                    objectName: "lyricsFetch"
                                    visible: row.modelData.key === "no-lyrics" && !row.clean && !row.pending && LyricsFetcher.status !== "running"
                                    implicitHeight: 34
                                    text: qsTr("Fetch lyrics…")
                                    filled: false
                                    onClicked: root.app.fetchLyrics(row.modelData.count)
                                }
                                Label {
                                    objectName: "lyricsFetchProgress"
                                    visible: row.modelData.key === "no-lyrics" && LyricsFetcher.status === "running"
                                    text: qsTr("Fetching %1 / %2").arg(LyricsFetcher.done).arg(LyricsFetcher.total)
                                    color: Theme.textDim
                                    font.pixelSize: 13
                                }
                                PillButton {
                                    objectName: "lyricsFetchStop"
                                    visible: row.modelData.key === "no-lyrics" && LyricsFetcher.status === "running"
                                    implicitHeight: 34
                                    text: qsTr("Stop")
                                    filled: false
                                    onClicked: LyricsFetcher.cancel()
                                }
                                PillButton {
                                    objectName: "coverFetch"
                                    visible: row.modelData.key === "no-cover" && !row.clean && !row.pending && CoverFetcher.status !== "running"
                                    implicitHeight: 34
                                    text: qsTr("Find covers…")
                                    filled: false
                                    onClicked: root.app.fetchCovers(row.modelData.count)
                                }
                                Label {
                                    objectName: "coverFetchProgress"
                                    visible: row.modelData.key === "no-cover" && CoverFetcher.status === "running"
                                    text: qsTr("Looking %1 / %2").arg(CoverFetcher.done).arg(CoverFetcher.total)
                                    color: Theme.textDim
                                    font.pixelSize: 13
                                }
                                PillButton {
                                    objectName: "coverFetchStop"
                                    visible: row.modelData.key === "no-cover" && CoverFetcher.status === "running"
                                    implicitHeight: 34
                                    text: qsTr("Stop")
                                    filled: false
                                    onClicked: CoverFetcher.cancel()
                                }
                                PillButton {
                                    objectName: row.modelData.key === "unmatched" ? "matchAll" : "" // (every line has one, hidden)
                                    visible: row.modelData.key === "unmatched" && row.hasActions
                                    implicitHeight: 34
                                    text: BulkMatcher.running ? qsTr("Matching %1 / %2").arg(BulkMatcher.done).arg(BulkMatcher.total) : qsTr("Match all…")
                                    filled: false
                                    onClicked: root.app.goTo("match")
                                }
                                PillButton {
                                    objectName: "dupCleanup"
                                    visible: row.modelData.key === "duplicates" && !row.clean
                                    implicitHeight: 34
                                    text: qsTr("Clean up…")
                                    filled: false
                                    onClicked: root.app.cleanDuplicates()
                                }
                            }
                            Label {
                                objectName: "healthCount_" + row.modelData.key
                                text: row.pending ? qsTr("Checking… %1%").arg(Library.lyricsCheckProgress)
                                      : row.clean ? qsTr("none") : Theme.songs(row.modelData.count)
                                color: row.clean ? Theme.textMuted : Theme.text
                                font.pixelSize: 14
                            }
                            Icon {
                                visible: !row.clean && !row.pending
                                name: "chevronRight"
                                size: 22
                                color: Theme.textMuted
                            }
                        }
                        HoverHandler {
                            id: rowHover
                            cursorShape: row.clean ? Qt.ArrowCursor : Qt.PointingHandCursor
                        }
                        TapHandler {
                            enabled: !row.clean && !row.pending
                            onTapped: root.app.showHealth(row.modelData.key)
                        }
                    }
                }
            }
        }
    }
}
