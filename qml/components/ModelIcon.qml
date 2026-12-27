import QtQuick
Rectangle {
    required property string name
    property int side: 40
    implicitWidth: side
    implicitHeight: side
    radius: side / 4
    readonly property int hue: name.charCodeAt(0) % 3 || 0
    color: hue === 2 ? win.colors.purpleBg : hue ? Qt.alpha(win.colors.teal,0.14) : win.colors.selected
    LabelText {
        anchors.centerIn: parent
        text: parent.name.slice(0,1).toUpperCase()
        font.pixelSize: Math.round(parent.side*.46)
        font.weight: Font.Bold
        color: parent.hue === 2 ? win.colors.purple : parent.hue ? win.colors.teal : win.colors.accent
    }
}
