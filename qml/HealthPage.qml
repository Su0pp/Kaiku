import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// What is missing or doubtful in the library's tags. Each line opens the songs it is about.
Item {
    id: root

    property var app
    readonly property alias flick: flick
    // library.healthRevision: asked again whenever the library is reloaded (after every tag edit too)
    readonly property var report: { library.healthRevision; return library.healthReport() }
    readonly property int problems: {
        let n = 0
        for (const c of report)
            if (c.severity === "tags")
                n += c.count
        return n
    }
    readonly property int total: library.tracks.totalCount
    // the lyrics check runs in the background each time the page is shown; the line says so until it has an answer
    onVisibleChanged: if (visible) library.checkLyrics()
    Component.onCompleted: if (visible) library.checkLyrics()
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
                visible: lyricsFetcher.status === "done" && lyricsFetcher.message.length > 0
                wrapMode: Text.WordWrap
                color: Theme.textDim
                font.pixelSize: 14
                text: lyricsFetcher.message
            }

            Label {
                objectName: "coverFetchMessage"
                Layout.fillWidth: true
                Layout.leftMargin: 4
                visible: coverFetcher.status === "done" && coverFetcher.message.length > 0
                wrapMode: Text.WordWrap
                color: Theme.textDim
                font.pixelSize: 14
                text: coverFetcher.message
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
                        readonly property bool hasActions: modelData.key === "no-lyrics" ? lyricsFetcher.status === "running" || (!clean && !pending)
                                                           : modelData.key === "no-cover" ? coverFetcher.status === "running" || (!clean && !pending)
                                                           : modelData.key === "unmatched" ? appSettings.musicBrainz && !clean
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
                                    wrapMode: platform.isMobile ? Text.WordWrap : Text.NoWrap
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
                                parent: platform.isMobile ? textCol : mainRow
                                Layout.topMargin: platform.isMobile ? 6 : 0
                                spacing: 16
                                PillButton {
                                    objectName: "lyricsFetch"
                                    visible: row.modelData.key === "no-lyrics" && !row.clean && !row.pending && lyricsFetcher.status !== "running"
                                    implicitHeight: 34
                                    text: qsTr("Fetch lyrics…")
                                    filled: false
                                    onClicked: root.app.fetchLyrics(row.modelData.count)
                                }
                                Label {
                                    objectName: "lyricsFetchProgress"
                                    visible: row.modelData.key === "no-lyrics" && lyricsFetcher.status === "running"
                                    text: qsTr("Fetching %1 / %2").arg(lyricsFetcher.done).arg(lyricsFetcher.total)
                                    color: Theme.textDim
                                    font.pixelSize: 13
                                }
                                PillButton {
                                    objectName: "lyricsFetchStop"
                                    visible: row.modelData.key === "no-lyrics" && lyricsFetcher.status === "running"
                                    implicitHeight: 34
                                    text: qsTr("Stop")
                                    filled: false
                                    onClicked: lyricsFetcher.cancel()
                                }
                                PillButton {
                                    objectName: "coverFetch"
                                    visible: row.modelData.key === "no-cover" && !row.clean && !row.pending && coverFetcher.status !== "running"
                                    implicitHeight: 34
                                    text: qsTr("Find covers…")
                                    filled: false
                                    onClicked: root.app.fetchCovers(row.modelData.count)
                                }
                                Label {
                                    objectName: "coverFetchProgress"
                                    visible: row.modelData.key === "no-cover" && coverFetcher.status === "running"
                                    text: qsTr("Looking %1 / %2").arg(coverFetcher.done).arg(coverFetcher.total)
                                    color: Theme.textDim
                                    font.pixelSize: 13
                                }
                                PillButton {
                                    objectName: "coverFetchStop"
                                    visible: row.modelData.key === "no-cover" && coverFetcher.status === "running"
                                    implicitHeight: 34
                                    text: qsTr("Stop")
                                    filled: false
                                    onClicked: coverFetcher.cancel()
                                }
                                PillButton {
                                    objectName: row.modelData.key === "unmatched" ? "matchAll" : "" // (every line has one, hidden)
                                    visible: row.modelData.key === "unmatched" && row.hasActions
                                    implicitHeight: 34
                                    text: bulkMatcher.running ? qsTr("Matching %1 / %2").arg(bulkMatcher.done).arg(bulkMatcher.total) : qsTr("Match all…")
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
                                text: row.pending ? qsTr("Checking… %1%").arg(library.lyricsCheckProgress)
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
