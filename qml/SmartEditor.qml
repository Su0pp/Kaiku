import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// Makes or edits one of your smart playlists: a name, rules, an order and a limit.
Popup {
    id: root

    property var app
    property string editId: ""         // "" = a new one
    property var rules: []             // [{field, op, value}]
    property bool matchAll: true
    property string sortKey: "default"
    readonly property var preview: {
        Library.statsRevision; Library.favoritesRevision
        return Library.previewSmartPlaylist(definition())
    }
    readonly property bool canSave: nameField.text.trim().length > 0 && preview.valid

    readonly property var fields: [
        {key: "title", label: qsTr("Title"), type: "text"},
        {key: "artist", label: qsTr("Artist"), type: "text"},
        {key: "album", label: qsTr("Album"), type: "text"},
        {key: "genre", label: qsTr("Genre"), type: "text"},
        {key: "year", label: qsTr("Year"), type: "number"},
        {key: "minutes", label: qsTr("Length (minutes)"), type: "number"},
        {key: "plays", label: qsTr("Play count"), type: "number"},
        {key: "added", label: qsTr("Date added"), type: "date"},
        {key: "lastPlayed", label: qsTr("Last played"), type: "date"},
        {key: "favorite", label: qsTr("Favorite"), type: "bool"}
    ]
    readonly property var operators: ({
        text: [{key: "contains", label: qsTr("contains")}, {key: "notContains", label: qsTr("does not contain")},
               {key: "is", label: qsTr("is")}, {key: "startsWith", label: qsTr("starts with")}],
        number: [{key: "is", label: qsTr("is")}, {key: "isNot", label: qsTr("is not")},
                 {key: "greater", label: qsTr("is more than")}, {key: "less", label: qsTr("is less than")}],
        date: [{key: "within", label: qsTr("is within the last")}, {key: "before", label: qsTr("is more than")}],
        bool: [{key: "yes", label: qsTr("is a favorite")}, {key: "no", label: qsTr("is not a favorite")}]
    })
    readonly property var sorts: [
        {key: "default", label: qsTr("Library order")}, {key: "title", label: qsTr("Title")},
        {key: "artist", label: qsTr("Artist")}, {key: "album", label: qsTr("Album")},
        {key: "mostPlayed", label: qsTr("Most played first")}, {key: "leastPlayed", label: qsTr("Least played first")},
        {key: "newest", label: qsTr("Newest added first")}, {key: "oldest", label: qsTr("Oldest added first")},
        {key: "recentlyPlayed", label: qsTr("Recently played first")},
        {key: "longest", label: qsTr("Longest first")}, {key: "shortest", label: qsTr("Shortest first")}
    ]

    function fieldType(key) {
        for (const f of fields)
            if (f.key === key)
                return f.type
        return "text"
    }
    function definition() {
        return {id: editId, name: nameField.text, matchAll: matchAll, rules: rules, sort: sortKey,
                limit: parseInt(limitField.text) > 0 ? parseInt(limitField.text) : 0}
    }
    function setRule(i, change) {
        const copy = rules.slice()
        copy[i] = Object.assign({}, copy[i], change)
        rules = copy
    }
    function setField(i, key) {
        const type = fieldType(key)
        const oldType = fieldType(rules[i].field)
        setRule(i, type === oldType ? {field: key} : {field: key, op: operators[type][0].key, value: ""})
    }
    function addRule() {
        rules = rules.concat([{field: "artist", op: "contains", value: ""}])
    }
    function removeRule(i) {
        const copy = rules.slice()
        copy.splice(i, 1)
        rules = copy
    }
    function openNew() {
        editId = ""
        nameField.text = ""
        limitField.text = ""
        matchAll = true
        sortKey = "default"
        rules = [{field: "artist", op: "contains", value: ""}]
        open()
        nameField.forceActiveFocus()
    }
    function openFor(id) {
        const info = Library.smartInfo(id)
        if (!info.found || info.builtin)
            return
        editId = id
        nameField.text = info.name
        limitField.text = info.limit > 0 ? String(info.limit) : ""
        matchAll = info.matchAll
        sortKey = info.sort
        rules = info.rules
        open()
    }
    function save() {
        const id = Library.saveSmartPlaylist(definition())
        if (id.length === 0)
            return
        close()
        if (editId === "" && app)
            app.showSmart(id)
    }

    parent: Overlay.overlay
    anchors.centerIn: Overlay.overlay
    modal: true
    focus: true
    padding: 24
    width: Math.min(680, Overlay.overlay ? Overlay.overlay.width - 40 : 680)
    height: Math.min(implicitHeight, Overlay.overlay ? Overlay.overlay.height - 40 : implicitHeight)
    closePolicy: Popup.CloseOnEscape

    Overlay.modal: Rectangle {
        color: Qt.rgba(0, 0, 0, 0.5)
    }
    background: Rectangle {
        radius: Theme.radiusL
        color: Theme.card
        border.color: Theme.outline
    }

    contentItem: Flickable {
        id: flick
        clip: true
        implicitHeight: column.implicitHeight
        contentWidth: width
        contentHeight: column.implicitHeight
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

        ColumnLayout {
            id: column
            width: flick.width
            spacing: 16

            Label {
                text: root.editId === "" ? qsTr("New smart playlist") : qsTr("Edit smart playlist")
                color: Theme.text
                font.pixelSize: 22
                font.weight: Font.Medium
            }

            TextField {
                id: nameField
                objectName: "smartName"
                Layout.fillWidth: true
                implicitHeight: 48
                placeholderText: qsTr("Name")
                placeholderTextColor: Theme.textMuted
                color: Theme.text
                font.pixelSize: 16
                leftPadding: 18
                selectByMouse: true
                background: Rectangle {
                    radius: 24
                    color: Theme.cardHigh
                    border.color: nameField.activeFocus ? Theme.primary : "transparent"
                    border.width: 2
                }
            }

            RowLayout {
                spacing: 10
                Label {
                    text: qsTr("Songs that match")
                    color: Theme.textDim
                    font.pixelSize: 14
                }
                Picker {
                    objectName: "smartMatch"
                    options: [{key: "all", label: qsTr("all")}, {key: "any", label: qsTr("any")}]
                    current: root.matchAll ? "all" : "any"
                    onPicked: (key) => root.matchAll = key === "all"
                }
                Label {
                    text: qsTr("of these rules")
                    color: Theme.textDim
                    font.pixelSize: 14
                }
            }

            Column { // (not straight in the layout: rows that change while hidden can crash it, Qt 6.4)
                Layout.fillWidth: true
                visible: ruleRows.count > 0
                spacing: 16
                Repeater {
                    id: ruleRows
                    model: root.rules.length // a count, so typing in a rule keeps its row (and focus)
                    delegate: RowLayout {
                        id: ruleRow
                        required property int index
                        readonly property var modelData: root.rules[index] || ({field: "artist", op: "contains", value: ""})
                        readonly property string type: root.fieldType(modelData.field)
                        width: parent ? parent.width : 0
                        spacing: 8

                        Picker {
                            objectName: "ruleField_" + ruleRow.index
                            options: root.fields
                            current: ruleRow.modelData.field
                            onPicked: (key) => root.setField(ruleRow.index, key)
                        }
                        Picker {
                            objectName: "ruleOp_" + ruleRow.index
                            options: root.operators[ruleRow.type]
                            current: ruleRow.modelData.op
                            onPicked: (key) => root.setRule(ruleRow.index, {op: key})
                        }
                        TextField {
                            objectName: "ruleValue_" + ruleRow.index
                            visible: ruleRow.type !== "bool"
                            Layout.fillWidth: true
                            implicitHeight: 40
                            text: ruleRow.modelData.value
                            placeholderText: ruleRow.type === "text" ? qsTr("text") : qsTr("number")
                            placeholderTextColor: Theme.textMuted
                            color: Theme.text
                            font.pixelSize: 14
                            leftPadding: 14
                            selectByMouse: true
                            inputMethodHints: ruleRow.type === "text" ? Qt.ImhNone : Qt.ImhFormattedNumbersOnly
                            onTextEdited: root.setRule(ruleRow.index, {value: text})
                            background: Rectangle {
                                radius: 20
                                color: Theme.cardHigh
                                border.color: parent.activeFocus ? Theme.primary : "transparent"
                                border.width: 2
                            }
                        }
                        Label {
                            visible: ruleRow.type === "date"
                            text: ruleRow.modelData.op === "before" ? qsTr("days ago") : qsTr("days")
                            color: Theme.textDim
                            font.pixelSize: 14
                        }
                        Item {
                            visible: ruleRow.type === "bool"
                            Layout.fillWidth: true
                        }
                        IconButton {
                            objectName: "ruleRemove_" + ruleRow.index
                            implicitWidth: 36
                            implicitHeight: 36
                            icon: "close"
                            iconSize: 18
                            enabled: root.rules.length > 1
                            onClicked: root.removeRule(ruleRow.index)
                        }
                    }
                }
            }

            PillButton {
                objectName: "smartAddRule"
                implicitHeight: 38
                icon: "add"
                text: qsTr("Add rule")
                filled: false
                onClicked: root.addRule()
            }

            RowLayout {
                spacing: 10
                Label {
                    text: qsTr("Order")
                    color: Theme.textDim
                    font.pixelSize: 14
                }
                Picker {
                    objectName: "smartSort"
                    options: root.sorts
                    current: root.sortKey
                    onPicked: (key) => root.sortKey = key
                }
                Item {
                    Layout.fillWidth: true
                }
                Label {
                    text: qsTr("Limit to")
                    color: Theme.textDim
                    font.pixelSize: 14
                }
                TextField {
                    id: limitField
                    objectName: "smartLimit"
                    Layout.preferredWidth: 80
                    implicitHeight: 40
                    placeholderText: qsTr("none")
                    placeholderTextColor: Theme.textMuted
                    color: Theme.text
                    font.pixelSize: 14
                    leftPadding: 14
                    selectByMouse: true
                    validator: IntValidator { bottom: 0; top: 100000 }
                    background: Rectangle {
                        radius: 20
                        color: Theme.cardHigh
                        border.color: limitField.activeFocus ? Theme.primary : "transparent"
                        border.width: 2
                    }
                }
                Label {
                    text: qsTr("songs")
                    color: Theme.textDim
                    font.pixelSize: 14
                }
            }

            RowLayout {
                Layout.topMargin: 4
                spacing: 10
                Label {
                    objectName: "smartPreview"
                    Layout.fillWidth: true
                    text: !root.preview.valid ? qsTr("Fill in every rule to see what matches")
                                              : (root.preview.count === 1 ? qsTr("1 song matches right now") : qsTr("%1 songs match right now").arg(root.preview.count))
                    color: root.preview.valid ? Theme.textDim : Theme.textMuted
                    font.pixelSize: 13
                    elide: Text.ElideRight
                }
                PillButton {
                    objectName: "smartCancel"
                    text: qsTr("Cancel")
                    filled: false
                    onClicked: root.close()
                }
                PillButton {
                    objectName: "smartSave"
                    text: qsTr("Save")
                    enabled: root.canSave
                    onClicked: root.save()
                }
            }
        }
    }
}
