import QtQuick
import QtQuick.Layouts

RowLayout {
    id: row
    required property var part
    property string heading: win.roleName(part.role)
    property string detail: part.path || ""
    property string extra: ""
    property color tone: win.stateColor(part)
    property string status: win.stateName(part.state || "")
    property string sizeText: ""
    spacing: 12
    Rectangle {
        Layout.preferredWidth: 39
        Layout.preferredHeight: 39
        radius: 10
        color: Qt.alpha(row.tone,0.13)
        Glyph {
            anchors.centerIn: parent
            glyph: ({weight:"cube",vision:"tune",draft:"energy",engine:"folder"})[row.part.role] || "cube"
            tint: "blue"
            side: 20
        }
    }
    ColumnLayout {
        Layout.fillWidth: true
        Layout.minimumWidth: 60
        spacing: 3
        LabelText { Layout.fillWidth: true; text: row.heading; font.pixelSize: 15; font.weight: Font.DemiBold }
        LabelText {
            Layout.fillWidth: true
            text: row.detail
            color: win.colors.muted
            font.pixelSize: 13
            elide: Text.ElideMiddle
        }
        LabelText { Layout.fillWidth: true; visible: text.length > 0; text: row.extra; color: row.tone; font.pixelSize: 12 }
    }
    LabelText { visible: text.length > 0; text: row.sizeText; Layout.preferredWidth: 91; horizontalAlignment: Text.AlignRight }
    LabelText { text: "●  " + row.status; color: row.tone; Layout.preferredWidth: Math.max(94,implicitWidth); font.pixelSize: 14 }
}
