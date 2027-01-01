import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// One setting: a name, a line of explanation, and the control on the right
// (under the text on a phone, where there is no room beside it).
GridLayout {
    id: root

    // the control under the text: only where the window is narrow (a phone held upright)
    readonly property bool narrow: Platform.isMobile && Window.width < 600

    property string text
    property string hint
    default property alias control: slot.data

    Layout.fillWidth: true
    columns: root.narrow ? 1 : 2
    columnSpacing: 16
    rowSpacing: 8
    opacity: enabled ? 1 : 0.45

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 2
        Label {
            Layout.fillWidth: true
            text: root.text
            color: Theme.text
            font.pixelSize: 15
            wrapMode: Text.Wrap
        }
        Label {
            Layout.fillWidth: true
            visible: root.hint.length > 0
            text: root.hint
            color: Theme.textMuted
            font.pixelSize: 12
            wrapMode: Text.Wrap
        }
    }
    RowLayout {
        id: slot
        Layout.alignment: Qt.AlignLeft | Qt.AlignVCenter
        Layout.fillWidth: root.narrow
        spacing: 8
    }
}
