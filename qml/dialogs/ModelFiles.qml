import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import "../components"

Popup {
    id: panel
    objectName: "modelFiles"
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(image ? 660 : 778, win.width - 40)
    padding: 22
    modal: true
    background: Card {}
    readonly property bool image: win.imageMode
    property bool fixedModel: false
    property string selection: ""
    readonly property var models: !visible ? [] : image ?
        win.imageInventory.filter(m => !m.part).map(m => Object.assign({}, win.pictures.describe(m.model), m)) :
        library.models.filter(m => !m.managedExternally)
    readonly property var target: models.find(m => m.id === selection || m.model === selection) || (!fixedModel && models[0]) || ({})
    readonly property var profile: image && target.model && !target.kind ? win.pictures.automaticProfile(target.model) : target
    readonly property var tool: image ? win.pictures.engines.find(e => e.id === profile.engine) : null
    readonly property var kind: tool?.kinds.find(k => k.id === profile.kind) || ({})
    readonly property bool available: win.canModify && !library.busy && !transfer.tasks.length
    property string initialEngine: ""
    function show(key, toolId) {
        initialEngine = toolId || win.engineId
        selection = key || ""
        fixedModel = !image && win.page === 3 && !!key
        if (image) win.pictures.scan()
        open()
    }
    contentItem: ColumnLayout {
        spacing: panel.image ? 14 : 10
        RowLayout {
            PanelTitle { text: panel.image ? qsTr("更新与组件") : qsTr("搜索草稿模型"); Layout.fillWidth: true }
            Btn { kind: "icon"; glyph: "close"; onClicked: panel.close() }
        }
        ChoiceBox {
            Layout.fillWidth: true
            visible: panel.models.length > 0 && !panel.fixedModel
            model: panel.models.map(m => panel.image ? m.name || m.model : m.repo + " · " + m.quant)
            currentIndex: panel.models.indexOf(panel.target)
            onActivated: i => panel.selection = panel.models[i].id || panel.models[i].model
        }
        LabelText {
            visible: !panel.target.id && !panel.target.model
            text: qsTr("暂无可更新的本地模型。请先在发现模型中选择版本。")
        }
        RowLayout {
            visible: panel.image && !!panel.target.model
            Btn {
                text: qsTr("查看仓库版本")
                visible: !!panel.target.repo
                enabled: !win.pictures.searching
                onClicked: {
                    const repo = panel.target.repo
                    panel.close()
                    win.pictures.inspect(repo, true)
                }
            }
            Btn {
                objectName: "checkImageComponents"
                text: qsTr("检查配套组件")
                kind: "major"
                visible: !!panel.kind.components
                enabled: !win.pictures.searching
                onClicked: {
                    const file = panel.target.model, kind = panel.kind.id
                    panel.close()
                    if (win.pictures.automaticProfile(file).kind === kind) win.pictures.completeLocal(file)
                    else win.pictures.components(kind, false)
                }
            }
            Btn {
                text: qsTr("查找加速 LoRA")
                visible: !!panel.kind.acceleration
                enabled: !win.pictures.searching
                onClicked: {
                    const kind = panel.kind.id
                    panel.close()
                    win.pictures.components(kind, true)
                }
            }
        }
        LabelText {
            visible: panel.image && !!panel.target.model
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: win.colors.muted
            text: panel.kind.components ? qsTr("优先复用已匹配的本地组件，确认后再下载缺少的文件。") :
                panel.kind.id ? qsTr("此模型无需单独匹配组件。") : qsTr("未识别架构，请先在本地模型中确认配置。")
        }
        LabelText { visible: panel.fixedModel; Layout.fillWidth: true; text: (panel.target.repo || "") + " · " + (panel.target.quant || ""); color: win.colors.muted }
        DraftAction {
            preferredEngine: panel.initialEngine
            target: panel.image ? ({}) : panel.target
            available: panel.available
            opened: panel.visible && !panel.image
            Layout.fillWidth: true
        }
        Btn {
            visible: !panel.image
            Layout.alignment: Qt.AlignRight
            text: qsTr("完成")
            onClicked: panel.close()
        }
    }
}
