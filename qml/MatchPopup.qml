import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// Compares the tags of some songs with what MusicBrainz knows, and writes what you tick.
//
//   matchPopup.openFor([trackId, ...])
//
// Step 1 ("find"): artist / album / title boxes and the releases MusicBrainz offers.
// Step 2 ("compare"): your tags on the left, MusicBrainz's on the right, a tick for each field.
Popup {
    id: root

    property var app
    property var trackIds: []
    property var info: ({count: 0})
    property string step: "find"          // find | compare
    property string problem
    property var rows: []                 // musicbrainz.pair(): your songs and the tracks they match
    property var sel: ({})                // the ticks: key -> bool
    property var found: []                // the releases of the last search (kept while you look at one)
    readonly property var release: MusicBrainz.release
    readonly property bool ready: step === "compare" && MusicBrainz.status === "release"
    readonly property bool single: info.count === 1
    // a phone held upright: everything under each other
    readonly property bool narrow: !!app && app.compact && width < 600

    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    dim: true
    focus: true
    width: Math.min(1020, parent.width - (app && app.compact ? 24 : 48))
    height: Math.min(720, parent.height - 48)
    padding: app && app.compact ? 18 : 28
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
    onClosed: MusicBrainz.reset()

    // ---- state ------------------------------------------------------------------------------
    function openFor(ids, releaseId) {
        trackIds = ids
        info = Library.tagInfo(ids)
        if (info.count === 0)
            return
        open()
        problem = ""
        step = "find"
        rows = []
        sel = ({})
        found = []
        MusicBrainz.reset()
        MusicBrainz.recheckSound()
        artistBox.text = info.albumArtist || info.artist || ""
        albumBox.text = info.album || ""
        titleBox.text = info.count === 1 ? (info.title || "") : ""
        if (releaseId && releaseId.length > 0)
            choose(releaseId)
        else if (info.mbReleaseId && info.mbReleaseId.length > 0)
            choose(info.mbReleaseId) // matched before: straight to the comparison (Back searches)
        else if (albumBox.text.length > 0 || titleBox.text.length > 0)
            find()
    }
    function find() {
        problem = ""
        found = []
        MusicBrainz.search({artist: artistBox.text, album: albumBox.text, title: titleBox.text, tracks: info.count})
    }
    function choose(mbid) {
        step = "compare"
        MusicBrainz.openRelease(mbid)
    }

    function same(a, b) { return String(a === undefined || a === null ? "" : a).trim() === String(b === undefined || b === null ? "" : b).trim() }
    function num(n) { return n > 0 ? String(n) : "" }
    function setTick(key, on) {
        const s = Object.assign({}, sel)
        s[key] = on
        sel = s
    }
    function ticked(key) { return sel[key] === true }

    // the album-level lines: what you have, what they have
    readonly property var albumLines: [
        {key: "album", label: qsTr("Album"), mine: info.mixed && info.mixed.indexOf("album") >= 0 ? qsTr("Mixed") : (info.album || ""), theirs: release.title || "", mineValue: info.album || ""},
        {key: "albumArtist", label: qsTr("Album artist"), mine: info.mixed && info.mixed.indexOf("albumArtist") >= 0 ? qsTr("Mixed") : (info.albumArtist || ""), theirs: release.albumArtist || "", mineValue: info.albumArtist || ""},
        {key: "year", label: qsTr("Year"), mine: info.mixed && info.mixed.indexOf("year") >= 0 ? qsTr("Mixed") : num(Number(info.year || 0)), theirs: num(release.year || 0), mineValue: info.year || ""},
        {key: "genre", label: qsTr("Genre"), mine: info.mixed && info.mixed.indexOf("genre") >= 0 ? qsTr("Mixed") : (info.genre || ""), theirs: release.genre || "", mineValue: info.genre || ""}
    ]
    function albumDiffers(line) {
        return line.theirs.length > 0 && !same(line.mineValue, line.theirs) || (line.mine === qsTr("Mixed") && line.theirs.length > 0)
    }

    // choose what to tick when a release has been opened (and again when its cover arrives)
    function prepare() {
        rows = MusicBrainz.pair(trackIds)
        const s = {}
        for (const line of albumLines)
            s[line.key] = line.key !== "genre" && albumDiffers(line)
        s.cover = coverOffered && !info.hasCover
        s.ids = true
        for (const r of rows) {
            if (!r.matched)
                continue
            s["t" + r.trackId + "_no"] = r.mbTrackNo > 0 && r.fileTrackNo !== r.mbTrackNo
            s["t" + r.trackId + "_title"] = !same(r.fileTitle, r.mbTitle)
            s["t" + r.trackId + "_artist"] = r.fileArtist.length === 0 && r.mbArtist.length > 0
        }
        sel = s
    }
    readonly property bool coverOffered: MusicBrainz.coverStatus === "ready"
    Connections {
        target: MusicBrainz
        function onChanged() {
            if (MusicBrainz.status === "results")
                root.found = MusicBrainz.candidates
            if (root.step === "compare" && MusicBrainz.status === "release")
                root.prepare()
        }
        function onCoverChanged() {
            if (root.ready && MusicBrainz.coverStatus === "ready" && !root.info.hasCover) {
                const s = Object.assign({}, root.sel)
                s.cover = true
                root.sel = s
            }
        }
    }

    // how many fields will be written, and into how many files
    readonly property var plan: {
        sel; rows; release
        const common = {}
        let n = 0
        for (const line of albumLines) {
            if (ticked(line.key) && line.theirs.length > 0) {
                common[line.key] = line.key === "year" ? Number(line.theirs) : line.theirs
                ++n
            }
        }
        if (ticked("cover") && coverOffered) {
            common.coverFile = MusicBrainz.coverFile
            ++n
        }
        const withIds = ticked("ids") && !!release.mbid
        if (withIds) {
            common.mbReleaseId = release.mbid
            if (release.releaseGroupId)
                common.mbReleaseGroupId = release.releaseGroupId
            ++n
        }
        const items = []
        const files = new Set()
        const multiDisc = (release.tracks || []).some(t => t.disc > 1)
        for (const r of rows) {
            const edit = {}
            if (r.matched) {
                if (withIds && r.mbRecordingId)
                    edit.mbRecordingId = r.mbRecordingId
                if (ticked("t" + r.trackId + "_no")) {
                    edit.trackNo = r.mbTrackNo
                    if (multiDisc || r.fileDiscNo > 0)
                        edit.discNo = r.mbDisc
                    ++n
                    files.add(r.trackId)
                }
                if (ticked("t" + r.trackId + "_title")) {
                    edit.title = r.mbTitle
                    ++n
                    files.add(r.trackId)
                }
                if (ticked("t" + r.trackId + "_artist")) {
                    edit.artist = r.mbArtist
                    ++n
                    files.add(r.trackId)
                }
            }
            items.push({id: r.trackId, edit: edit})
        }
        if (Object.keys(common).length > 0)
            for (const r of rows)
                files.add(r.trackId)
        return {common: common, items: items, changes: n, files: files.size}
    }

    function apply() {
        const r = Library.saveTagsEach(plan.items, plan.common)
        if (r.error && r.error.length > 0) {
            problem = r.error
            return
        }
        const failed = r.failed || []
        if (r.written === 0 && failed.length > 0) {
            problem = qsTr("Could not save: %1 (%2)").arg(failed[0].path.split("/").pop()).arg(failed[0].error)
            return
        }
        close()
        if (failed.length > 0)
            app.dialog.info(qsTr("%1 of %2 files could not be saved").arg(failed.length).arg(rows.length),
                            failed[0].path.split("/").pop() + ": " + failed[0].error)
    }

    // ---- little parts -----------------------------------------------------------------------
    component Tick: Rectangle {
        id: tick
        property bool checked: false
        signal toggled(bool on)
        implicitWidth: 24
        implicitHeight: 24
        radius: 7
        color: checked ? Theme.primary : "transparent"
        border.width: 2
        border.color: checked ? Theme.primary : Theme.textMuted
        opacity: enabled ? 1 : 0.3
        Icon {
            anchors.centerIn: parent
            visible: tick.checked
            name: "check"
            size: 18
            color: Theme.textOnPrimary
        }
        MouseArea {
            anchors.fill: parent
            anchors.margins: -6
            cursorShape: Qt.PointingHandCursor
            onClicked: tick.toggled(!tick.checked)
        }
    }
    // what a line is about, above it (narrow; else it has a column of its own)
    component Above: Label {
        visible: root.narrow
        x: 14
        y: 6
        color: Theme.textMuted
        font.pixelSize: 12
    }
    // ticks one kind of field for every song, or none
    readonly property var allButtons: [{part: "no", label: qsTr("All numbers")}, {part: "title", label: qsTr("All titles")}, {part: "artist", label: qsTr("All artists")}]
    component AllButton: PillButton {
        id: master
        required property var modelData
        objectName: "mbAll_" + modelData.part
        implicitHeight: 34
        filled: false
        text: modelData.label
        onClicked: {
            const s = Object.assign({}, root.sel)
            const matched = root.rows.filter(r => r.matched)
            const on = !matched.every(r => s["t" + r.trackId + "_" + master.modelData.part] === true)
            for (const r of matched)
                s["t" + r.trackId + "_" + master.modelData.part] = on
            root.sel = s
        }
    }
    component Box: TextField {
        implicitHeight: 42
        Layout.fillWidth: true
        color: Theme.text
        placeholderTextColor: Theme.textMuted
        font.pixelSize: 15
        selectByMouse: true
        leftPadding: 16
        rightPadding: 16
        background: Rectangle {
            radius: 21
            color: Theme.surface
            border.width: 2
            border.color: parent.activeFocus ? Theme.primary : "transparent"
        }
        onAccepted: root.find()
    }

    contentItem: ColumnLayout {
        spacing: 14

        // ---- title ----
        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            Label {
                Layout.fillWidth: true
                text: root.step === "find" ? qsTr("Match on MusicBrainz")
                      : root.ready ? qsTr("%1  —  %2").arg(root.release.title || "").arg(root.release.albumArtist || "")
                      : qsTr("Match on MusicBrainz")
                color: Theme.text
                font.pixelSize: 22
                font.weight: Font.Medium
                elide: Text.ElideRight
            }
            Label {
                text: root.single ? qsTr("1 song") : qsTr("%1 songs").arg(root.info.count)
                color: Theme.textMuted
                font.pixelSize: 13
            }
        }

        // ---- step 1: find the release ----
        ColumnLayout {
            visible: root.step === "find"
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 12

            GridLayout {
                Layout.fillWidth: true
                columns: root.narrow ? 2 : 5
                columnSpacing: 10
                rowSpacing: 10
                Box {
                    id: artistBox
                    objectName: "mbArtist"
                    placeholderText: qsTr("Artist")
                    Layout.columnSpan: root.narrow ? 2 : 1
                    Layout.preferredWidth: 1
                }
                Box {
                    id: albumBox
                    objectName: "mbAlbum"
                    placeholderText: qsTr("Album")
                    Layout.columnSpan: root.narrow ? 2 : 1
                    Layout.preferredWidth: 1
                }
                Box {
                    id: titleBox
                    objectName: "mbTitle"
                    visible: root.single
                    placeholderText: qsTr("Song (if there is no album)")
                    Layout.columnSpan: root.narrow ? 2 : 1
                    Layout.preferredWidth: 1
                }
                PillButton {
                    objectName: "mbIdentify"
                    visible: !Platform.isAndroid // needs the program fpcalc
                    Layout.fillWidth: root.narrow
                    icon: "note"
                    text: qsTr("Identify by sound")
                    filled: false
                    enabled: MusicBrainz.soundReady
                    onClicked: {
                        root.problem = ""
                        root.found = []
                        MusicBrainz.identify(root.trackIds)
                    }
                }
                PillButton {
                    objectName: "mbSearch"
                    Layout.fillWidth: root.narrow
                    Layout.columnSpan: root.narrow && Platform.isAndroid ? 2 : 1
                    icon: "search"
                    text: qsTr("Search")
                    onClicked: root.find()
                }
            }

            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true

                ListView {
                    id: results
                    objectName: "mbResults"
                    anchors.fill: parent
                    clip: true
                    spacing: 4
                    boundsBehavior: Flickable.StopAtBounds
                    model: root.found
                    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                    WheelScroll { view: results }

                    delegate: Rectangle {
                        id: cand
                        required property var modelData
                        required property int index
                        objectName: "mbResult"
                        width: results.width
                        height: 64
                        radius: Theme.radiusM
                        color: candArea.containsMouse ? Theme.cardHigh : Theme.surface

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 18
                            anchors.rightMargin: root.narrow ? 10 : 18
                            spacing: root.narrow ? 6 : 14
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2
                                Label {
                                    Layout.fillWidth: true
                                    text: cand.modelData.title
                                    color: Theme.text
                                    font.pixelSize: 15
                                    font.weight: Font.Medium
                                    elide: Text.ElideRight
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: [cand.modelData.artist,
                                           cand.modelData.year > 0 ? String(cand.modelData.year) : "",
                                           cand.modelData.trackCount > 0 ? Theme.songs(cand.modelData.trackCount) : "",
                                           cand.modelData.country].filter(x => x.length > 0).join("  ·  ")
                                    color: Theme.textMuted
                                    font.pixelSize: 13
                                    elide: Text.ElideRight
                                }
                            }
                            Label {
                                visible: !!cand.modelData.viaSound
                                text: qsTr("by sound · %1 of %2 songs").arg(cand.modelData.hits).arg(cand.modelData.of)
                                color: Theme.primary
                                font.pixelSize: 12
                            }
                            Label {
                                visible: !root.narrow && !cand.modelData.viaSound && cand.modelData.trackCount === root.info.count && root.info.count > 1
                                text: qsTr("same number of songs")
                                color: Theme.primary
                                font.pixelSize: 12
                            }
                            Icon {
                                name: "chevronRight"
                                size: 22
                                color: Theme.textMuted
                            }
                        }
                        // a MouseArea, not a TapHandler: a handler lets the click go on to the page behind the popup
                        MouseArea {
                            id: candArea
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: root.choose(cand.modelData.mbid)
                        }
                    }
                }

                ColumnLayout {
                    anchors.centerIn: parent
                    width: parent.width - (root.narrow ? 16 : 80)
                    spacing: 10
                    visible: root.found.length === 0
                    Label {
                        objectName: "mbMessage"
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.WordWrap
                        color: MusicBrainz.status === "error" ? Theme.error : Theme.textDim
                        font.pixelSize: 15
                        text: MusicBrainz.status === "searching" ? qsTr("Searching MusicBrainz…")
                              : MusicBrainz.status === "error" ? MusicBrainz.error
                              : MusicBrainz.status === "results" ? qsTr("Nothing found. Try the album name alone, or another spelling of the artist.")
                              : qsTr("Fill in what you know and press Search.")
                    }
                }
            }
        }

        // ---- step 2: compare ----
        Item {
            visible: root.step === "compare"
            Layout.fillWidth: true
            Layout.fillHeight: true

            ColumnLayout {
                anchors.centerIn: parent
                width: parent.width - 80
                visible: !root.ready
                spacing: 10
                Label {
                    objectName: "mbLoading"
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    color: MusicBrainz.status === "error" ? Theme.error : Theme.textDim
                    font.pixelSize: 15
                    text: MusicBrainz.status === "error" ? MusicBrainz.error : qsTr("Loading the release…")
                }
            }

            Flickable {
                id: flick
                objectName: "mbCompare"
                anchors.fill: parent
                visible: root.ready
                clip: true
                contentHeight: compare.implicitHeight + 8
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                WheelScroll { view: flick }

                ColumnLayout {
                    id: compare
                    width: flick.width - 14
                    spacing: 6

                    // column heads
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: 14
                        Layout.rightMargin: 14
                        spacing: 12
                        Item { visible: !root.narrow; Layout.preferredWidth: 96 }
                        Label {
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            text: qsTr("Your files")
                            color: Theme.textMuted
                            font.pixelSize: 12
                            font.weight: Font.Medium
                            font.letterSpacing: 1
                        }
                        Item { Layout.preferredWidth: 24 }
                        Label {
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            text: qsTr("MusicBrainz")
                            color: Theme.textMuted
                            font.pixelSize: 12
                            font.weight: Font.Medium
                            font.letterSpacing: 1
                        }
                    }

                    // album-level fields
                    Column { // not rows of the layout itself: it does not survive losing them while it is hidden (Qt 6.4)
                        Layout.fillWidth: true
                        spacing: 6
                        Repeater {
                            model: root.albumLines
                            delegate: Rectangle {
                                id: line
                                required property var modelData
                                readonly property bool offered: modelData.theirs.length > 0
                                readonly property bool differs: offered && root.albumDiffers(modelData)
                                width: parent ? parent.width : 0
                                implicitHeight: root.narrow ? 62 : 48
                                radius: Theme.radiusM
                                color: differs ? Theme.surface : "transparent"
                                Above { text: line.modelData.label }
                                RowLayout {
                                    anchors.fill: parent
                                    anchors.topMargin: root.narrow ? 20 : 0
                                    anchors.leftMargin: 14
                                    anchors.rightMargin: 14
                                    spacing: 12
                                    Label {
                                        visible: !root.narrow
                                        Layout.preferredWidth: 96
                                        text: line.modelData.label
                                        color: Theme.textMuted
                                        font.pixelSize: 13
                                    }
                                    Label {
                                        objectName: "mbMine_" + line.modelData.key
                                        Layout.fillWidth: true
                                        Layout.preferredWidth: 1
                                        text: line.modelData.mine.length > 0 ? line.modelData.mine : qsTr("(empty)")
                                        color: line.modelData.mine.length > 0 ? Theme.text : Theme.textMuted
                                        font.pixelSize: 15
                                        elide: Text.ElideRight
                                    }
                                    Tick {
                                        objectName: "mbTick_" + line.modelData.key
                                        enabled: line.differs
                                        checked: root.ticked(line.modelData.key)
                                        onToggled: (on) => root.setTick(line.modelData.key, on)
                                    }
                                    Label {
                                        objectName: "mbTheirs_" + line.modelData.key
                                        Layout.fillWidth: true
                                        Layout.preferredWidth: 1
                                        text: line.offered ? line.modelData.theirs : qsTr("(not on MusicBrainz)")
                                        color: !line.offered ? Theme.textMuted : line.differs ? Theme.primary : Theme.textDim
                                        font.pixelSize: 15
                                        elide: Text.ElideRight
                                    }
                                }
                            }
                        }
                    }

                    // the cover
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: root.narrow ? 128 : 112
                        radius: Theme.radiusM
                        color: root.coverOffered ? Theme.surface : "transparent"
                        Above { text: qsTr("Cover") }
                        RowLayout {
                            anchors.fill: parent
                            anchors.topMargin: root.narrow ? 20 : 0
                            anchors.leftMargin: 14
                            anchors.rightMargin: 14
                            spacing: 12
                            Label {
                                visible: !root.narrow
                                Layout.preferredWidth: 96
                                text: qsTr("Cover")
                                color: Theme.textMuted
                                font.pixelSize: 13
                            }
                            Item {
                                Layout.fillWidth: true
                                Layout.preferredWidth: 1
                                Layout.fillHeight: true
                                CoverImage {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 88
                                    height: 88
                                    trackId: root.info.coverTrackId || 0
                                    rounding: 0.1
                                    pixels: 176
                                }
                            }
                            Tick {
                                objectName: "mbTick_cover"
                                enabled: root.coverOffered
                                checked: root.ticked("cover")
                                onToggled: (on) => root.setTick("cover", on)
                            }
                            Item {
                                Layout.fillWidth: true
                                Layout.preferredWidth: 1
                                Layout.fillHeight: true
                                Image {
                                    id: theirCover
                                    objectName: "mbTheirCover"
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 88
                                    height: 88
                                    visible: root.coverOffered
                                    source: root.coverOffered ? "file://" + MusicBrainz.coverFile : ""
                                    sourceSize: Qt.size(176, 176)
                                    fillMode: Image.PreserveAspectCrop
                                    asynchronous: true
                                }
                                Label {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: parent.width
                                    wrapMode: Text.WordWrap
                                    visible: !root.coverOffered
                                    text: MusicBrainz.coverStatus === "loading" ? qsTr("Loading the cover…") : qsTr("(no cover on MusicBrainz)")
                                    color: Theme.textMuted
                                    font.pixelSize: 15
                                }
                            }
                        }
                    }

                    // the ids
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: root.narrow ? 80 : 48
                        radius: Theme.radiusM
                        color: Theme.surface
                        Above { text: qsTr("IDs") }
                        RowLayout {
                            anchors.fill: parent
                            anchors.topMargin: root.narrow ? 20 : 0
                            anchors.leftMargin: 14
                            anchors.rightMargin: 14
                            spacing: 12
                            Label {
                                visible: !root.narrow
                                Layout.preferredWidth: 96
                                text: qsTr("IDs")
                                color: Theme.textMuted
                                font.pixelSize: 13
                            }
                            Label {
                                Layout.fillWidth: true
                                Layout.preferredWidth: 1
                                text: root.info.mbReleaseId ? qsTr("Matched before") : qsTr("Not matched yet")
                                wrapMode: root.narrow ? Text.WordWrap : Text.NoWrap
                                maximumLineCount: root.narrow ? 2 : 1
                                color: Theme.text
                                font.pixelSize: 15
                                elide: Text.ElideRight
                            }
                            Tick {
                                objectName: "mbTick_ids"
                                checked: root.ticked("ids")
                                onToggled: (on) => root.setTick("ids", on)
                            }
                            Label {
                                Layout.fillWidth: true
                                Layout.preferredWidth: 1
                                text: root.narrow ? qsTr("Remember this release") : qsTr("Remember this release in the files")
                                wrapMode: root.narrow ? Text.WordWrap : Text.NoWrap
                                maximumLineCount: root.narrow ? 2 : 1
                                color: Theme.primary
                                font.pixelSize: 15
                                elide: Text.ElideRight
                            }
                        }
                    }

                    // the songs
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.topMargin: 12
                        spacing: 8
                        Label {
                            text: qsTr("Songs")
                            color: Theme.text
                            font.pixelSize: 17
                            font.weight: Font.Medium
                        }
                        Label {
                            Layout.fillWidth: true
                            text: qsTr("%1 of %2 matched a track").arg(root.rows.filter(r => r.matched).length).arg(root.rows.length)
                            color: Theme.textMuted
                            font.pixelSize: 13
                        }
                        Row {
                            visible: !root.narrow
                            spacing: 8
                            Repeater {
                                model: root.narrow ? [] : root.allButtons
                                delegate: AllButton {}
                            }
                        }
                    }
                    Flow { // no room beside the heading
                        visible: root.narrow
                        Layout.fillWidth: true
                        spacing: 8
                        Repeater {
                            model: root.narrow ? root.allButtons : []
                            delegate: AllButton {}
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: 14
                        Layout.rightMargin: 14
                        spacing: 12
                        Item { Layout.fillWidth: true; Layout.preferredWidth: 1 }
                        Label { text: qsTr("No."); Layout.preferredWidth: 26; horizontalAlignment: Text.AlignHCenter; color: Theme.textMuted; font.pixelSize: 11 }
                        Label { text: qsTr("Title"); Layout.preferredWidth: 26; horizontalAlignment: Text.AlignHCenter; color: Theme.textMuted; font.pixelSize: 11 }
                        Label { text: qsTr("Artist"); Layout.preferredWidth: 34; horizontalAlignment: Text.AlignHCenter; color: Theme.textMuted; font.pixelSize: 11 }
                        Item { visible: !root.narrow; Layout.fillWidth: true; Layout.preferredWidth: 1 }
                    }

                    Column { // as above
                        Layout.fillWidth: true
                        spacing: 6
                        Repeater {
                            model: root.rows
                            delegate: Rectangle {
                                id: song
                                required property var modelData
                                readonly property var r: modelData
                                width: parent ? parent.width : 0
                                implicitHeight: root.narrow ? 98 : 58
                                radius: Theme.radiusM
                                color: r.matched ? Theme.surface : "transparent"
                                GridLayout { // narrow: theirs under yours, the ticks to the right of both
                                    anchors.fill: parent
                                    anchors.leftMargin: 14
                                    anchors.rightMargin: 14
                                    anchors.topMargin: root.narrow ? 8 : 0
                                    anchors.bottomMargin: root.narrow ? 8 : 0
                                    columnSpacing: 12
                                    rowSpacing: 4
                                    ColumnLayout {
                                        Layout.row: 0
                                        Layout.column: 0
                                        Layout.fillWidth: true
                                        Layout.preferredWidth: 1
                                        spacing: 1
                                        Label {
                                            objectName: "mbSongMine"
                                            Layout.fillWidth: true
                                            text: (song.r.fileTrackNo > 0 ? root.num(song.r.fileTrackNo).padStart(2, "0") + "  " : "") + (song.r.fileTitle || qsTr("(no title)"))
                                            color: Theme.text
                                            font.pixelSize: 14
                                            elide: Text.ElideRight
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            text: song.r.fileArtist || qsTr("(no artist)")
                                            color: Theme.textMuted
                                            font.pixelSize: 12
                                            elide: Text.ElideRight
                                        }
                                    }
                                    Tick {
                                        objectName: "mbTick_t" + song.r.trackId + "_no"
                                        Layout.row: 0
                                        Layout.column: 1
                                        Layout.rowSpan: root.narrow ? 2 : 1
                                        visible: song.r.matched
                                        enabled: song.r.matched && song.r.mbTrackNo > 0 && song.r.fileTrackNo !== song.r.mbTrackNo
                                        checked: root.ticked("t" + song.r.trackId + "_no")
                                        onToggled: (on) => root.setTick("t" + song.r.trackId + "_no", on)
                                    }
                                    Tick {
                                        objectName: "mbTick_t" + song.r.trackId + "_title"
                                        Layout.row: 0
                                        Layout.column: 2
                                        Layout.rowSpan: root.narrow ? 2 : 1
                                        visible: song.r.matched
                                        enabled: song.r.matched && !root.same(song.r.fileTitle, song.r.mbTitle)
                                        checked: root.ticked("t" + song.r.trackId + "_title")
                                        onToggled: (on) => root.setTick("t" + song.r.trackId + "_title", on)
                                    }
                                    Tick {
                                        objectName: "mbTick_t" + song.r.trackId + "_artist"
                                        Layout.row: 0
                                        Layout.column: 3
                                        Layout.rowSpan: root.narrow ? 2 : 1
                                        visible: song.r.matched
                                        Layout.rightMargin: 8
                                        enabled: song.r.matched && song.r.mbArtist.length > 0 && !root.same(song.r.fileArtist, song.r.mbArtist)
                                        checked: root.ticked("t" + song.r.trackId + "_artist")
                                        onToggled: (on) => root.setTick("t" + song.r.trackId + "_artist", on)
                                    }
                                    Item {
                                        Layout.row: 0
                                        Layout.column: 4
                                        visible: !song.r.matched && !root.narrow
                                        Layout.preferredWidth: 26 * 2 + 34 + 24
                                    }
                                    ColumnLayout {
                                        Layout.row: root.narrow ? 1 : 0
                                        Layout.column: root.narrow ? 0 : 5
                                        Layout.fillWidth: true
                                        Layout.preferredWidth: 1
                                        spacing: 1
                                        Label {
                                            objectName: "mbSongTheirs"
                                            Layout.fillWidth: true
                                            text: song.r.matched ? (root.num(song.r.mbTrackNo).padStart(2, "0") + "  " + song.r.mbTitle)
                                                                 : qsTr("No match on this release")
                                            color: song.r.matched ? Theme.primary : Theme.textMuted
                                            font.pixelSize: 14
                                            elide: Text.ElideRight
                                        }
                                        Label {
                                            visible: song.r.matched
                                            Layout.fillWidth: true
                                            text: song.r.mbArtist
                                            color: Theme.textMuted
                                            font.pixelSize: 12
                                            elide: Text.ElideRight
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        // ---- status and buttons ----
        Label {
            objectName: "mbStatus"
            Layout.fillWidth: true
            Layout.preferredHeight: root.narrow ? implicitHeight : 22
            verticalAlignment: Text.AlignVCenter
            wrapMode: root.narrow ? Text.WordWrap : Text.NoWrap
            elide: root.narrow ? Text.ElideNone : Text.ElideRight
            color: root.problem.length > 0 ? Theme.error : Theme.textMuted
            font.pixelSize: 13
            text: root.problem.length > 0 ? root.problem
                  : root.ready ? (root.plan.changes === 0 ? qsTr("Nothing ticked yet.")
                                                          : qsTr("%1 changes in %2 files").arg(root.plan.changes).arg(root.plan.files))
                  : root.step === "find" && Platform.isAndroid ? qsTr("Data from musicbrainz.org. Only the artist, album and title above are sent.")
                  : root.step === "find" ? (!MusicBrainz.soundReady ? qsTr("Data from musicbrainz.org. Only the artist, album and title above are sent. %1").arg(MusicBrainz.soundHint)
                                                                    : qsTr("Data from musicbrainz.org. Only the artist, album and title above are sent; “Identify by sound” sends fingerprints to acoustid.org."))
                  : ""
        }
        Item { // (not a RowLayout: it kept its old places when buttons came and went while the window was hidden)
            Layout.fillWidth: true
            implicitHeight: 44
            PillButton {
                objectName: "mbBack"
                visible: root.step === "compare"
                text: root.narrow ? "" : qsTr("Back") // (three buttons in a row: the arrow says it too)
                filled: false
                icon: "chevronLeft"
                onClicked: {
                    root.step = "find"
                    root.problem = ""
                    if (root.found.length === 0 && (albumBox.text.length > 0 || titleBox.text.length > 0))
                        root.find()
                }
            }
            Row {
                anchors.right: parent.right
                spacing: 10
                PillButton {
                    objectName: "mbCancel"
                    text: qsTr("Cancel")
                    filled: false
                    onClicked: root.close()
                }
                PillButton {
                    objectName: "mbApply"
                    visible: root.step === "compare"
                    text: qsTr("Write tags")
                    enabled: root.ready && root.plan.changes > 0
                    onClicked: root.apply()
                }
            }
        }
    }
}
