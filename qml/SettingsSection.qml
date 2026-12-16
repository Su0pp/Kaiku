import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// A titled card of settings rows.
Rectangle {
    id: root

    property string title
    default property alias rows: column.data

    implicitHeight: column.implicitHeight + 2 * 20
    radius: Theme.radiusL
    color: Theme.card

    ColumnLayout {
        id: column
        anchors {
            fill: parent
            margins: 20
        }
        spacing: 16

        Label {
            text: root.title
            color: Theme.primary
            font.pixelSize: 14
            font.weight: Font.DemiBold
        }
    }
}
