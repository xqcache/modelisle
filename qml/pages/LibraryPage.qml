import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import "../components"

ColumnLayout {
    id: libPage
    spacing: win.gap
    property string selection: studio.current.id || ""
    Component.onCompleted: {
        if (win.focusModel) {
            selection = win.focusModel
            win.focusModel = ""
        }
    }
    property var filtered: library.models.filter(x => (x.repo + " " + x.quant + " " + (x.sharedShard || "") + " " + x.family).toLowerCase().includes(keyword.text.trim().toLowerCase()))
    property var item: filtered.find(x => x.id === selection) || filtered[0] || ({})
    property bool inUse: !win.off && item.id === studio.current.id
    property bool openActions: !transfer.tasks.length && !library.busy && win.canModify
    RowLayout {
        Segment {
            objectName: "libraryTabs"
            visible: library.draftEngines().length > 0
            Layout.preferredWidth: 210
            labels: [qsTr("主模型"), qsTr("模型组件")]
            selected: win.showDrafts ? 1 : 0
            onPick: pos => win.showDrafts = pos === 1
        }
        Item { visible: win.showDrafts; Layout.fillWidth: true }
        Field {
            visible: !win.showDrafts
            id: keyword
            Layout.fillWidth: true
            placeholderText: qsTr("搜索本地模型、作者或量化版本")
        }
        Btn {
            text: qsTr("打开模型目录")
            glyph: "folder"
            onClicked: studio.reveal("models")
        }
    }
    Loader {
        Layout.fillWidth: true
        Layout.fillHeight: true
        visible: active
        active: win.showDrafts
        source: "DraftComponents.qml"
        onLoaded: if (libPage.item.id) item.targetId = libPage.item.id
    }
    RowLayout {
        visible: !win.showDrafts
        Layout.fillWidth: true
        Layout.fillHeight: true
        spacing: win.gap
        Card {
            Layout.fillHeight: true
            Layout.preferredWidth: Math.max(273, libPage.width * .26)
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 13
                spacing: 12
                RowLayout {
                    Layout.leftMargin: 5
                    Layout.rightMargin: 6
                    PanelTitle {
                        text: qsTr("模型列表")
                        Layout.fillWidth: true
                    }
                    LabelText {
                        text: libPage.filtered.length + qsTr(" 个模型")
                        font.pixelSize: 13
                        color: win.colors.muted
                    }
                }
                ListView {
                    id: localList
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 6
                    model: libPage.filtered
                    ScrollBar.vertical: ScrollBar {}
                    delegate: Rectangle {
                        id: entry
                        required property var modelData
                        property bool selected: libPage.item.id === modelData.id
                        width: localList.width
                        height: 111
                        radius: 10
                        color: selected ? win.colors.selected : hover.hovered ? win.colors.hover : win.colors.panel
                        border.color: selected ? win.colors.focus : "transparent"
                        RowLayout {
                            anchors.fill: parent
                            anchors.margins: 12
                            spacing: 10
                            ModelIcon {
                                name: entry.modelData.family || ""
                                side: 39
                                Layout.alignment: Qt.AlignTop
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 6
                                PanelTitle {
                                    Layout.fillWidth: true
                                    text: entry.modelData.family
                                    font.pixelSize: 15
                                }
                                LabelText {
                                    Layout.fillWidth: true
                                    text: entry.modelData.repo.split("/")[0] + "  ·  " + win.pretty(entry.modelData.files.filter(x => x.role === "weight").reduce((sum, x) => sum + Number(x.size), 0))
                                    color: win.colors.muted
                                    font.pixelSize: 13
                                }
                                RowLayout {
                                    Pill {
                                        text: [entry.modelData.quant, entry.modelData.sharedShard].filter(Boolean).join(" · ")
                                    }
                                    Pill {
                                        readonly property int issues: {
                                            const stamp = win.healthEpoch
                                            return win.reportFor(entry.modelData).issues || 0
                                        }
                                        readonly property int updates: library.updates[entry.modelData.id]?.names?.length || 0
                                        visible: !!issues || !!updates || studio.current.id === entry.modelData.id
                                        text: issues ? qsTr("%1 项异常").arg(issues) : updates ? qsTr("%1 项更新").arg(updates) :
                                              win.off ? qsTr("已选中") : win.ready ? qsTr("运行中") : qsTr("使用中")
                                        color: issues ? win.colors.dangerBg : updates ? win.colors.warningBg : win.colors.positiveBg
                                        ink: issues ? win.colors.danger : updates ? win.colors.warning : win.colors.positive
                                    }
                                }
                            }
                        }
                        HoverHandler {
                            id: hover
                            cursorShape: Qt.PointingHandCursor
                        }
                        TapHandler {
                            onTapped: libPage.selection = entry.modelData.id
                        }
                    }
                }
                Rule {}
                RowLayout {
                    Layout.margins: 6
                    Glyph { glyph:"folder" }
                    ColumnLayout {
                        Layout.fillWidth: true
                        LabelText { text: qsTr("当前工作区"); color:win.colors.muted; font.pixelSize:13 }
                        LabelText { Layout.fillWidth: true; text: studio.base; elide:Text.ElideMiddle }
                    }
                    Btn { kind:"icon"; glyph:"external"; onClicked:Qt.openUrlExternally(studio.homeUrl) }
                }
            }
        }
        Card {
            Layout.fillWidth: true
            Layout.fillHeight: true
            LabelText {
                visible: !libPage.item.id
                anchors.centerIn: parent
                text: qsTr("没有匹配的模型")
                color: win.colors.muted
            }
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 20
                spacing: 12
                visible: !!libPage.item.id
                ModelDetail {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    modelInfo: libPage.item
                    available: libPage.openActions && !libPage.inUse && !library.submitting
                }
                Rule {}
                RowLayout {
                    Btn {
                        text: qsTr("删除模型")
                        glyph: "trash"
                        kind: "danger"
                        visible: !libPage.item.managedExternally
                        enabled: libPage.openActions && !libPage.inUse
                        onClicked: {
                            let m = libPage.item;
                            win.ask(qsTr("删除本地模型？"), [m.repo, m.quant, m.sharedShard].filter(Boolean).join(" · ") + qsTr("\n将移到废纸篓，共 ") + win.pretty(library.bytesToRemove(m.id)) + qsTr("。共享组件将保留。"), qsTr("确认删除"), function () {
                                library.remove(m.id);
                            });
                        }
                    }
                    Item {
                        Layout.fillWidth: true
                    }
                    Btn {
                        readonly property bool selectedModel: libPage.item.id === studio.current.id && !win.needsTool(libPage.item)
                        text: selectedModel ? qsTr("启动参数") : qsTr("切换模型")
                        kind: "soft"
                        enabled: win.canModify && !transfer.tasks.some(t => t.status.id === libPage.item.id)
                        onClicked: if (selectedModel)
                            win.page = 1
                        else
                            win.switchTo(libPage.item)
                    }
                }
            }
        }
    }
}
