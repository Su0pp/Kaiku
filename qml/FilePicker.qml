import QtQuick
import QtQuick.Dialogs
import Kaiku.Native

// Asks for a file, a folder or where to save something, with the system's own picker (see FilePortal). Where there is none, Qt's
// dialog does it. (On Android Qt's dialog is the system's picker.)
//
//   FilePicker { id: p; kind: "open"; nameFilters: ["Images (*.png)"]; onAccepted: use(selected) }     p.open()
Item {
    id: root

    property string title
    property string kind: "open"      // open | save | folder
    property var nameFilters: []
    property string defaultSuffix: "" // when saving
    property url folder               // where to begin
    property url currentFile          // the suggested name when saving
    property url selected
    signal accepted

    property int asked: 0
    visible: false

    function open() {
        if (FilePortal.usable)
            asked = FilePortal.ask({title: title, kind: kind, filters: nameFilters, folder: folder, file: currentFile, suffix: defaultSuffix})
        else
            openOwn()
    }
    function done(file) {
        selected = file
        accepted()
    }
    function openOwn() {
        own.sourceComponent = kind === "folder" ? folderDialog : fileDialog
        own.item.open()
    }

    Connections {
        target: FilePortal
        enabled: root.asked > 0
        function onAnswered(number, file) {
            if (number !== root.asked) return
            root.asked = 0
            if (file.toString().length > 0) root.done(file)
        }
        function onRefused(number) {
            if (number !== root.asked) return
            root.asked = 0
            root.openOwn()
        }
    }

    Loader { id: own }
    Component {
        id: folderDialog
        FolderDialog {
            title: root.title
            onAccepted: root.done(selectedFolder)
            Component.onCompleted: if (root.folder.toString().length > 0) currentFolder = root.folder
        }
    }
    Component {
        id: fileDialog
        FileDialog {
            title: root.title
            fileMode: root.kind === "save" ? FileDialog.SaveFile : FileDialog.OpenFile
            nameFilters: root.nameFilters
            defaultSuffix: root.defaultSuffix
            onAccepted: root.done(selectedFile)
            Component.onCompleted: {
                if (root.folder.toString().length > 0) currentFolder = root.folder
                if (root.currentFile.toString().length > 0) currentFile = root.currentFile
            }
        }
    }
}
