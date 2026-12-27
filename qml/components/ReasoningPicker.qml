import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

ChoiceBox {
    id: picker
    objectName: "chatEffort"
    required property var session
    required property real insetAbove
    readonly property var labels: ({
        auto: [qsTr("自动"), qsTr("跟随模型默认设置")],
        none: [qsTr("关闭思考"), qsTr("请求直接回答")],
        on: [qsTr("开启思考"), qsTr("使用模型默认强度")],
        minimal: [qsTr("极低"), qsTr("尽量简短思考")],
        low: [qsTr("低"), qsTr("优先响应速度")],
        medium: [qsTr("中"), qsTr("兼顾速度与深度")],
        high: [qsTr("高"), qsTr("深入分析复杂问题")],
        xhigh: [qsTr("极高"), qsTr("允许更深入的推理")],
        max: [qsTr("最高"), qsTr("使用最大推理强度")]
    })
    model: session.effortOptions
    visible: session.ready && count > 1
    enabled: !session.generating
    currentIndex: model.indexOf(session.effort)
    displayText: qsTr("思考强度") + " · " + (labels[session.effort]?.[0] || "")
    Accessible.name: displayText
    implicitHeight: 34
    implicitWidth: caption.implicitWidth + leftPadding + rightPadding
    onActivated: i => session.effort = model[i]
    onVisibleChanged: if (!visible && popup) popup.close()
    onEnabledChanged: if (!enabled && popup) popup.close()
    contentItem: RowLayout {
        id: caption
        spacing: 7
        Glyph { glyph: "thought"; tint: win.darkMode ? "light" : "dark"; side: 17 }
        LabelText { text: picker.displayText; font.pixelSize: 13; font.weight: Font.Medium }
    }
    delegate: ItemDelegate {
        id: opt
        required property int index
        required property string modelData
        objectName: "effort_" + modelData
        width: ListView.view.width
        height: 38
        padding: 9
        hoverEnabled: true
        readonly property bool selected: picker.session.effort === modelData
        highlighted: picker.highlightedIndex === index
        Accessible.name: picker.labels[modelData][0]
        background: Rectangle {
            radius: 7
            color: opt.selected ? win.colors.selected : opt.highlighted ? win.colors.hover : "transparent"
        }
        contentItem: RowLayout {
            spacing: 9
            LabelText {
                text: picker.labels[opt.modelData][0]
                Layout.preferredWidth: 64
                font.pixelSize: 13; font.weight: Font.Medium
                color: opt.selected ? win.colors.accent : win.colors.text
            }
            LabelText {
                Layout.fillWidth: true
                text: picker.labels[opt.modelData][1]
                color: win.colors.muted
                font.pixelSize: 12
            }
            Glyph { opacity: opt.selected ? 1 : 0; glyph: "check"; tint: "blue"; side: 16 }
        }
    }
    popup: Popup {
        popupType: Popup.Item
        y: -height - picker.insetAbove - 7
        width: Math.max(picker.width, 312)
        height: Math.min(picker.count * 38 + topPadding + bottomPadding, 323)
        margins: 8
        padding: 6
        topPadding: 41
        background: Rectangle {
            radius: 12
            color: win.colors.panel
            border.color: win.colors.strongBorder
            LabelText {
                x: 15; y: 10
                text: qsTr("思考强度")
                font.weight: Font.DemiBold
            }
            Rectangle { x: 12; y: 36; height: 1; width: parent.width - 24; color: win.colors.line }
        }
        contentItem: ListView {
            clip: true
            model: picker.delegateModel
            currentIndex: picker.highlightedIndex
            highlightMoveDuration: 0
            boundsBehavior: Flickable.StopAtBounds
            ScrollIndicator.vertical: ScrollIndicator {}
        }
    }
}
