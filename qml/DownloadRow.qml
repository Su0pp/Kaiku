import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// One download on the Downloads page.
Rectangle {
    id: root

    required property int index
    required property int jobId
    required property string title
    required property string url
    required property string state
    required property real progress
    required property string detail
    required property string path

    readonly property bool active: state === "queued" || state === "downloading" || state === "processing"
    readonly property bool failed: state === "failed"

    objectName: "downloadRow"
    width: ListView.view ? ListView.view.width : 600
    height: 72
    radius: Theme.radiusM
    color: hover.hovered ? Theme.card : "transparent"

    HoverHandler {
        id: hover
    }

    RowLayout {
        anchors {
            fill: parent
            leftMargin: 12
            rightMargin: 12
        }
        spacing: 14

        Rectangle {
            implicitWidth: 44
            implicitHeight: 44
            radius: 16
            color: root.failed ? Theme.alpha(Theme.error, 0.16)
                 : root.state === "done" ? Theme.alpha(Theme.primary, 0.16) : Theme.cardHigh
            Icon {
                anchors.centerIn: parent
                size: 24
                name: root.failed ? "error" : root.state === "done" ? "check" : root.state === "cancelled" ? "close"
                      : root.state === "queued" ? "clock" : "download"
                color: root.failed ? Theme.error : root.state === "done" ? Theme.primary : Theme.textDim
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 3
            Label {
                objectName: "downloadTitle"
                Layout.fillWidth: true
                text: root.title
                color: Theme.text
                font.pixelSize: 15
                font.weight: Font.Medium
                elide: Text.ElideRight
            }
            Label {
                objectName: "downloadDetail"
                Layout.fillWidth: true
                text: root.detail
                color: root.failed ? Theme.error : Theme.textMuted
                font.pixelSize: 12
                elide: Text.ElideRight
            }
            // progress: a bar while it downloads (a sliding one while the length is unknown)
            Rectangle {
                visible: root.active && root.state !== "queued"
                Layout.fillWidth: true
                implicitHeight: 4
                radius: 2
                color: Theme.cardHigh
                clip: true
                Rectangle {
                    objectName: "downloadBar"
                    height: parent.height
                    radius: 2
                    color: root.state === "processing" ? Theme.tertiary : Theme.primary
                    width: root.progress >= 0 ? parent.width * Math.min(1, root.progress) : parent.width * 0.25
                    Behavior on width {
                        enabled: root.progress >= 0
                        NumberAnimation { duration: 150 }
                    }
                    SequentialAnimation on x {
                        running: root.active && root.progress < 0 && root.visible
                        loops: Animation.Infinite
                        NumberAnimation { from: -50; to: 400; duration: 1100 }
                    }
                }
            }
        }

        IconButton {
            objectName: "downloadCancel"
            visible: root.active
            icon: "close"
            onClicked: Downloader.cancel(root.jobId)
        }
        IconButton {
            objectName: "downloadFolder"
            visible: root.state === "done"
            icon: "folder"
            onClicked: Downloader.showInFolder(root.jobId)
        }
        IconButton {
            objectName: "downloadRetry"
            visible: root.failed || root.state === "cancelled"
            icon: "refresh"
            onClicked: Downloader.retry(root.jobId)
        }
        IconButton {
            objectName: "downloadRemove"
            visible: !root.active
            icon: "close"
            onClicked: Downloader.remove(root.jobId)
        }
    }
}
