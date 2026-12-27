import QtQuick
import QtQuick.Layouts

Card {
    id: card
    readonly property var issues: (win.startup.rows || []).filter(f => f.required && win.issue(f))
    visible: win.blocked
    Layout.fillWidth: true
    implicitHeight: content.implicitHeight + 34
    Layout.minimumHeight: implicitHeight
    Layout.maximumHeight: implicitHeight
    ColumnLayout {
        id: content
        anchors.fill: parent
        anchors.margins: 17
        spacing: 8
        RowLayout {
            spacing: 13
            PanelTitle { text: qsTr("启动检查"); font.pixelSize: 18 }
            Pill { text: qsTr("%1 项异常").arg(card.issues.length); ink: win.colors.danger; color: win.colors.dangerBg }
            LabelText { Layout.fillWidth: true; color: win.colors.muted; text: win.startup.projectorType ? qsTr("%1 不支持该视觉投影").arg(win.engine.name) : qsTr("以下文件影响当前模型启动。") }
            Btn { visible: !!win.startup.projectorType; text: qsTr("查看日志"); onClicked: win.showLog("") }
            Btn { visible: !!win.startup.canDisableVision; text: qsTr("关闭图片输入"); kind: "major"; onClicked: win.textDraft() }
            Btn { visible: !win.startup.projectorType; text: qsTr("重新检查"); glyph: "restart"; onClicked: win.healthEpoch++ }
            Btn { objectName: "openFileStatus"; visible: !win.startup.projectorType; text: qsTr("查看并修复"); glyph: "tune"; kind: "major"; onClicked: win.openStatus() }
        }
        Repeater {
            model: card.issues.slice(0,3)
            delegate: ColumnLayout {
                required property var modelData
                Layout.fillWidth: true
                spacing: 6
                Rule {}
                RowLayout {
                    Layout.preferredHeight: 51
                    FileStatusRow { Layout.fillWidth: true; part: modelData; detail: (modelData.path || "").split("/").pop() }
                    LabelText {
                        Layout.preferredWidth: Math.min(card.width * .39,370)
                        text: win.fileReason(modelData)
                        horizontalAlignment: Text.AlignRight
                        color: win.colors.muted
                    }
                }
            }
        }
        RowLayout {
            Glyph { glyph: "folder"; side: 17 }
            LabelText { Layout.fillWidth: true; text: qsTr("当前工作区") + "  " + studio.base; color: win.colors.muted; font.pixelSize: 13 }
            Btn { kind: "link"; text: qsTr("查看全部 %1 项检查结果").arg(win.startup.rows?.length || 0) + "  ›"; onClicked: win.openStatus() }
        }
    }
}
