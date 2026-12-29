import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Dialogs
import "../components"

ColumnLayout {
    id: panel
    required property var modelInfo
    required property bool available
    readonly property string mid: modelInfo.id || ""
    readonly property var health: {
        const epoch = win.healthEpoch
        return win.reportFor(modelInfo)
    }
    readonly property real estimatedBytes: Number(health.requiredBytes || 0) +
        studio.services.instances.filter(m => m.state !== "failed" && !(m.modelId === mid && m.engine === win.engineId))
            .reduce((total,m) => total + Number(m.weightBytes || 0),0)
    readonly property bool memoryBlocked: health.ramBytes > 0 && estimatedBytes > health.ramBytes
    readonly property bool memoryRisk: health.ramBytes > 0 && estimatedBytes > health.budgetBytes
    // Keep the scroll position when periodic checks find no changes.
    readonly property string rowSnapshot: JSON.stringify(health.rows || [])
    readonly property var rows: JSON.parse(rowSnapshot)
    readonly property var bad: rows.filter(f => win.issue(f))
    readonly property string bindingSnapshot: {
        const epoch = win.healthEpoch
        return JSON.stringify(modelInfo.id ? library.bindings(modelInfo.id) : [])
    }
    readonly property var links: JSON.parse(bindingSnapshot)
    readonly property var update: library.updates[mid] || ({})
    property int tab: 0
    property bool checked: false
    property var draftChecks: ({})
    readonly property var changedFiles: update.names || []
    readonly property var linked: links.filter(t => t.folder)
    readonly property var draftUpdates: linked.map(t=>draftChecks[t.id]).filter(hit=>hit?.status === "update" && hit.compatibility !== "incompatible")
    readonly property int updateCount: changedFiles.length + draftUpdates.length
    readonly property var fileRows: (modelInfo.files || []).concat(linked.map(t=>({role:"draft", path:t.repo, tool:t})))
    readonly property string bindingKey: JSON.stringify(links.map(t => [t.id,t.folder,t.revision,t.engineVersion,t.ruleSource]))
    onBindingKeyChanged: draftChecks = ({})
    onMidChanged: { tab = 0; checked = false; draftChecks = ({}) }
    spacing: 12
    Connections {
        target: library
        function onModelChecked(id) { if (id === panel.mid) panel.checked = true }
        function onSourcesFound(id, engine, result) {
            if (id !== panel.mid || panel.tab !== 1) return
            const link = panel.links.find(t => t.id === engine)
            if (!link?.folder) return
            let hit = (result.items || []).find(v => v.repo === link.repo && v.file === link.file && ["linked","update"].includes(v.status))
            if (hit?.status === "linked" && result.partial) hit = null
            let statuses = Object.assign({},panel.draftChecks)
            statuses[engine] = hit || {status:"unknown"}
            panel.draftChecks = statuses
            const next = panel.linked.find(t => !statuses[t.id] && t.repo.includes("/") && !t.repo.startsWith("_shared/"))
            if (next) library.findDraftSources(id,next.id,next.repo,Qt.platform.pluginName === "offscreen")
        }
    }
    function check() {
        checked = false
        draftChecks = ({})
        library.check(mid)
        const t = linked.find(t => t.repo.includes("/") && !t.repo.startsWith("_shared/"))
        if (t) library.findDraftSources(mid,t.id,t.repo,Qt.platform.pluginName === "offscreen")
    }
    function repair(paths) {
        const id = mid
        const size = rows.filter(f => paths.includes(f.path)).reduce((total,f)=>total+Number(f.size),0)
        win.askDownload(qsTr("仅修复异常文件"), paths.join("\n") + "\n" + win.pretty(size), route => library.repair(id,paths,route))
    }
    function upgrade(names) {
        const id = mid, revision = update.model.revision
        const plan = library.updateSelection(id,names)
        if (!plan.names?.length) return
        win.askDownload(qsTr("文件更新"),plan.names.join("\n")+"\n"+win.pretty(plan.size),route => {
            if (library.updates[id]?.model?.revision === revision && library.updates[id]?.base === plan.base)
                library.updateFiles(id,plan.names,route)
        })
    }
    function updateDraft(row) {
        const id = mid
        win.askDownload(qsTr("更新 DFlash2"),row.repo+"\n"+row.file+" · "+win.pretty(row.downloadBytes),route=>library.useDraftSource(id,row,route))
    }
    FileDialog {
        id: picker
        property string key
        property string relative
        title: qsTr("定位文件")
        onAccepted: library.locate(key,relative,selectedFile)
    }
    RowLayout {
        spacing: 13
        ModelIcon { name: panel.modelInfo.family || ""; side: 51 }
        ColumnLayout {
            Layout.fillWidth: true
            RowLayout {
                PanelTitle { Layout.maximumWidth: Math.max(100,panel.width-310); font.pixelSize: 20; text: panel.modelInfo.family || "" }
                Pill { text: panel.modelInfo.quant || "" }
                Pill { visible: !!panel.modelInfo.sharedShard; text: panel.modelInfo.sharedShard || "" }
            }
            LabelText { Layout.fillWidth: true; text: panel.modelInfo.repo || ""; color: win.colors.muted; elide: Text.ElideMiddle }
        }
        LabelText {
            visible: !panel.modelInfo.managedExternally
            text: "●  " + (panel.health.blocked ? qsTr("无法启动") : panel.memoryBlocked ? qsTr("内存不足") :
                panel.memoryRisk ? qsTr("超出建议预算") : qsTr("文件齐全"))
            color: panel.health.blocked || panel.memoryBlocked ? win.colors.danger : panel.memoryRisk ? win.colors.warning : win.colors.positive
        }
    }
    RowLayout {
        spacing: panel.width < 620 ? 12 : 30
        Repeater {
            model: [qsTr("文件与状态"),qsTr("文件更新"),qsTr("DFlash2 绑定")]
            delegate: Item {
                required property int index
                required property string modelData
                objectName: "fileTab" + index
                visible: !index || !panel.modelInfo.managedExternally && (index === 1 || panel.links.length > 0)
                implicitWidth: tabTitle.implicitWidth + 4
                implicitHeight: 44
                Row {
                    id: tabTitle
                    spacing: 6
                    anchors.centerIn: parent
                    LabelText {
                        text: modelData
                        font.pixelSize: 15
                        color: panel.tab === index ? win.colors.accent : win.colors.muted
                        font.weight: panel.tab === index ? Font.DemiBold : Font.Normal
                    }
                    Pill {
                        visible: index === 1 && panel.updateCount > 0
                        text: String(panel.updateCount)
                        color: win.colors.warningBg
                        ink: win.colors.warning
                    }
                }
                Rectangle { visible: panel.tab === index; anchors.bottom: parent.bottom; width: parent.width; height: 3; color: win.colors.focus }
                HoverHandler { cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: panel.tab = index }
            }
        }
        Item { Layout.fillWidth: true }
    }
    Rule { Layout.topMargin: -12 }
    ColumnLayout {
        visible: panel.tab === 0
        Layout.fillHeight: true
        spacing: 9
        Rectangle {
            visible: !panel.modelInfo.managedExternally
            Layout.fillWidth: true
            implicitHeight: Math.max(70,summary.implicitHeight+20)
            color: panel.bad.length ? Qt.alpha(win.colors.warning,.09) : win.colors.selected
            border.color: panel.bad.length ? Qt.alpha(win.colors.warning,.3) : win.colors.border
            radius: 11
            RowLayout {
                id: summary
                anchors.fill: parent
                anchors.margins: 12
                spacing: 11
                Glyph { glyph:"info"; tint:"blue";side:21 }
                ColumnLayout {
                    Layout.fillWidth: true
                    PanelTitle {
                        Layout.fillWidth: true
                        font.pixelSize: 15
                        text: panel.health.projectorType ? qsTr("%1 不支持该视觉投影").arg(win.engine.name) :
                            panel.health.blocked ? qsTr("启动受阻 · %1 项文件异常").arg(panel.health.blocked) :
                            panel.bad.length ? qsTr("可选组件异常") : qsTr("文件检查通过")
                    }
                    LabelText {
                        Layout.fillWidth: true
                        color: win.colors.secondary
                        font.pixelSize: 13
                        wrapMode: Text.Wrap
                        maximumLineCount: 2
                        text: library.busy ? win.ui(library.notice) : panel.health.projectorType ?
                            "unknown projector type: " + panel.health.projectorType + (panel.health.canDisableVision ? " · " + qsTr("可关闭图片输入，改用纯文本。") : "") :
                            panel.bad.length ?
                            panel.bad.map(f=>win.roleName(f.role)+" · "+win.stateName(f.state)).join("，") :
                            (panel.health.ramBytes > 0 ? qsTr("权重合计 %1 · 建议预算 %2 · 物理内存 %3")
                                .arg(win.pretty(panel.estimatedBytes)).arg(win.pretty(panel.health.budgetBytes)).arg(win.pretty(panel.health.ramBytes))
                                : qsTr("无法读取内存容量")) + " · " + qsTr("启动时会重新检查内存。")
                    }
                }
                Btn {
                    visible: !!panel.health.canDisableVision && panel.mid === studio.current.id && win.off && !win.activeInstance
                    text: qsTr("关闭图片输入")
                    kind: "major"
                    onClicked: win.textDraft()
                }
                Btn { text: qsTr("重新检查"); glyph:"restart"; onClicked: win.healthEpoch++ }
            }
        }
        RowLayout {
            PanelTitle { text: qsTr("启动检查"); font.pixelSize: 15 }
            LabelText {
                Layout.fillWidth: true
                color: win.colors.muted
                horizontalAlignment: Text.AlignRight
                font.pixelSize: 13
                text: panel.modelInfo.managedExternally ? qsTr("从本机路径引用模型及组件，文件由现有工具管理。") :
                      [win.engine.name,panel.health.vision?qsTr("视觉已启用"):"",panel.health.draft?qsTr("DFlash2 已启用"):""].filter(Boolean).join("    ·    ")
            }
        }
        ListView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: panel.modelInfo.managedExternally ? (panel.modelInfo.files || []).map(f=>Object.assign({},f,{state:"present"})) : panel.rows
            ScrollBar.vertical: ScrollBar {}
            delegate: Item {
                required property var modelData
                readonly property var f: modelData
                width: ListView.view.width
                height: win.issue(f) ? 85 : 67
                Rule { width: parent.width; anchors.bottom: parent.bottom }
                RowLayout {
                    anchors.fill: parent
                    anchors.rightMargin: 7
                    spacing: 10
                    FileStatusRow {
                        Layout.fillWidth: true
                        part: f
                        extra: win.issue(f) ? win.fileReason(f) : ""
                        detail: (f.role === "weight" || f.role === "vision") ? (f.path || "").split("/").pop() : f.path || ""
                    }
                    Btn {
                        Layout.preferredWidth: 112
                        kind: win.issue(f) ? "soft" : "plain"
                        text: f.state === "unsupported" && panel.mid === studio.current.id ? qsTr("查看日志") : f.role === "engine" ? qsTr("查看工具") : f.role === "draft" ? qsTr("查看绑定") :
                            f.state === "missing" ? qsTr("定位文件") : f.repairable ? qsTr("重新下载") : qsTr("文件详情")
                        enabled: !f.repairable || panel.available
                        onClicked: {
                            if (f.state === "unsupported" && panel.mid === studio.current.id) win.showLog("")
                            else if (f.role === "engine") win.page = win.pages.indexOf(qsTr("推理工具"))
                            else if (f.role === "draft") panel.tab = 2
                            else if (f.state === "missing") {picker.key = panel.mid;picker.relative = f.path;picker.open()}
                            else if (f.repairable) panel.repair([f.path])
                            else win.dialogText(win.roleName(f.role),[f.path,win.fileReason(f),f.sha256].filter(Boolean).join("\n"))
                        }
                    }
                }
            }
        }
        RowLayout {
            visible: !panel.modelInfo.managedExternally
            ColumnLayout {
                Layout.fillWidth: true
                LabelText { font.weight: Font.DemiBold; text: panel.health.repair?.length ? qsTr("仅修复异常文件") : qsTr("文件完整性") }
                LabelText { Layout.fillWidth: true; font.pixelSize: 12; color: win.colors.muted; text: qsTr("优先使用已有文件，下载前确认大小和连接方式。") }
            }
            Btn { kind:"link";text:qsTr("校验 SHA-256"); enabled:panel.available; onClicked:library.verify(panel.mid,win.engineId) }
            Btn {
                visible: !!panel.health.repair?.length
                enabled: panel.available
                kind:"major";glyph:"restart"
                text: qsTr("修复 %1 项").arg(panel.health.repair?.length || 0)
                onClicked: panel.repair(panel.health.repair)
            }
        }
    }
    ColumnLayout {
        visible: panel.tab === 1
        Layout.fillHeight: true
        spacing: 12
        RowLayout {
            ColumnLayout {
                Layout.fillWidth: true
                PanelTitle { text: panel.updateCount ? qsTr("%1 项可更新").arg(panel.updateCount) : panel.checked ? qsTr("模型文件已是最新") : qsTr("检查更新") }
                LabelText { Layout.fillWidth: true; text: library.busy ? win.ui(library.notice) : qsTr("仅检查此模型及其已绑定的组件"); color: win.colors.muted; font.pixelSize: 13 }
            }
            Btn { text: qsTr("检查更新"); glyph:"restart"; enabled: !library.busy; onClicked:panel.check() }
        }
        RowLayout {
            spacing: 12
            LabelText { text: qsTr("文件"); Layout.fillWidth: true; color:win.colors.muted }
            LabelText { text: qsTr("下载量"); Layout.preferredWidth: 91; horizontalAlignment: Text.AlignRight; color:win.colors.muted }
            LabelText { text: qsTr("更新状态"); Layout.preferredWidth: 94; color:win.colors.muted }
            LabelText { text: qsTr("操作"); Layout.preferredWidth: 119; horizontalAlignment: Text.AlignHCenter; color:win.colors.muted }
        }
        Rule {}
        ListView {
            Layout.fillHeight: true
            Layout.fillWidth: true
            clip: true
            model: panel.fileRows
            ScrollBar.vertical: ScrollBar {}
            delegate: Item {
                required property var modelData
                readonly property var f: modelData
                readonly property bool draft: !!f.tool
                readonly property var hit: draft ? panel.draftChecks[f.tool.id] : null
                readonly property string relative: (f.path || "").split("/").slice(2).join("/")
                readonly property bool blocked: draft && hit?.compatibility === "incompatible"
                readonly property bool change: draft ? !blocked && hit?.status === "update" : panel.changedFiles.includes(relative)
                readonly property bool known: draft ? ["linked","update"].includes(hit?.status) : panel.checked || !!panel.update.model
                readonly property var remote: panel.update.model?.files.find(v => v.path === f.path)
                width: ListView.view.width
                height: 76
                Rule { anchors.bottom: parent.bottom; width: parent.width }
                RowLayout {
                    anchors.fill: parent
                    anchors.rightMargin: 7
                    spacing: 12
                    FileStatusRow {
                        Layout.fillWidth: true
                        part: f
                        heading: draft ? "DFlash2 · " + f.tool.name : win.roleName(f.role)
                        detail: draft ? f.path : relative
                        tone: blocked ? win.colors.danger : change ? win.colors.warning : known ? win.colors.positive : win.colors.muted
                        status: blocked ? win.draftLabel(hit) : change ? qsTr("可更新") : known ? qsTr("已是最新") : hit ? qsTr("无法判断") : qsTr("未检查")
                        sizeText: change ? win.pretty(draft ? hit.downloadBytes : remote?.size || 0) : "—"
                    }
                    Btn {
                        Layout.preferredWidth: 112
                        kind: change ? "soft" : "plain"
                        text: change ? qsTr("更新") : qsTr("查看版本")
                        glyph: change ? "download" : ""
                        enabled: !change || panel.available
                        onClicked: {
                            if (!change) win.dialogText(qsTr("查看版本"), f.path + "\n" + (f.tool?.revision || f.revision || panel.modelInfo.revision || "—"))
                            else if (draft) panel.updateDraft(hit)
                            else panel.upgrade([relative])
                        }
                    }
                }
            }
        }
        Hint { text: qsTr("只更新所选模型的文件，保留当前量化规格和 DFlash2 绑定。") }
        RowLayout {
            ColumnLayout {
                Layout.fillWidth: true
                PanelTitle { text: panel.changedFiles.length ? qsTr("共 %1 项").arg(panel.changedFiles.length) + "   ·   " + win.pretty(panel.update.size || 0) : qsTr("文件更新") }
                LabelText { Layout.fillWidth: true; color: win.colors.muted; font.pixelSize: 13; text: qsTr("下载前确认文件和连接方式。草稿模型可单独更新。") }
            }
            Btn {
                kind: "major"; glyph: "download"
                visible: panel.changedFiles.length > 0
                text: (panel.draftUpdates.length ? qsTr("更新模型文件（%1）") : qsTr("全部更新（%1）")).arg(panel.changedFiles.length)
                enabled: panel.available && panel.changedFiles.length > 0
                onClicked: panel.upgrade(panel.changedFiles)
            }
        }
    }
    ColumnLayout {
        visible: panel.tab === 2
        Layout.fillHeight: true
        spacing: win.compact ? 6 : 12
        RowLayout {
            ColumnLayout {
                Layout.fillWidth: true
                PanelTitle { text: qsTr("按推理工具绑定") }
                LabelText { Layout.fillWidth: true; wrapMode: Text.Wrap; text: qsTr("每个工具可绑定一个本地草稿模型，更换后下次启动生效。"); font.pixelSize: 13; color: win.colors.muted }
            }
            Btn { text: qsTr("搜索草稿模型"); glyph: "search"; kind: "soft"; onClicked: win.showModelFiles(panel.mid) }
        }
        ListView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 14
            clip: true
            model: panel.links.slice().sort((a,b) => Number(!!b.folder) - Number(!!a.folder) || Number(b.id===win.engineId) - Number(a.id===win.engineId))
            ScrollBar.vertical: ScrollBar {}
            delegate: Card {
                id: binding
                required property var modelData
                readonly property var tool: modelData
                readonly property bool bound: !!tool.folder
                width: ListView.view.width - 6
                height: win.height < 840 ? (binding.bound ? 161 : 112) : (binding.bound ? 207 : 138)
                color: win.colors.subtle
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: win.height < 840 ? 11 : 17
                    spacing: win.height < 840 ? 6 : 9
                    RowLayout {
                        Glyph { glyph: binding.bound ? "energy" : "log"; tint: "blue";side:21 }
                        PanelTitle { text: [binding.tool.name,binding.tool.engineVersion].filter(Boolean).join(" ") }
                        Pill { text: binding.tool.format }
                        LabelText { text: win.ruleLabel(binding.tool.ruleSource); color: win.colors.muted; font.pixelSize: 12 }
                        Item { Layout.fillWidth: true }
                        LabelText { text: "●  " + (binding.bound ? qsTr("已绑定") : qsTr("未绑定")); color: binding.bound ? win.colors.positive : win.colors.muted }
                    }
                    Rule {}
                    RowLayout {
                        ColumnLayout {
                            Layout.fillWidth: true
                            PanelTitle { Layout.fillWidth:true; font.pixelSize: 15; text: binding.bound ? binding.tool.repo : qsTr("未选择草稿模型") }
                            LabelText {
                                Layout.fillWidth: true
                                font.pixelSize: 13
                                color: win.colors.muted
                                text: binding.bound ? [binding.tool.file,binding.tool.bytes ? win.pretty(binding.tool.bytes) : "",(binding.tool.revision || "").slice(0,10)].filter(Boolean).join("   ·   ") :
                                    qsTr("可直接使用主模型，或从本地选择兼容的草稿文件。")
                            }
                        }
                        Btn {
                            visible: !binding.bound
                            text: qsTr("选择本地组件"); glyph:"plus"; kind:"major"
                            enabled: panel.available
                            onClicked: localPicker.choose(binding.tool)
                        }
                    }
                    RowLayout {
                        visible: binding.bound
                        LabelText {
                            Layout.fillWidth: true
                            color: win.colors.muted
                            text: binding.tool.compatibility === "incompatible" ? win.draftLabel(binding.tool) :
                                  win.draftLabel(binding.tool) + " · " + (win.engineId === binding.tool.id && panel.health.draft ? qsTr("已启用") : qsTr("下次启动时使用绑定配置"))
                        }
                        Btn {
                            text: qsTr("解除绑定"); ink:win.colors.danger;enabled:panel.available
                            onClicked: {
                                const id=panel.mid, engine=binding.tool.id
                                win.ask(qsTr("解除绑定"),binding.tool.repo + "\n" + qsTr("保留文件和其他绑定。"),qsTr("解除绑定"),()=>library.unlinkDraft(id,engine))
                            }
                        }
                        Btn {
                            text: qsTr("更换绑定");kind:"soft";glyph:"swap";enabled:panel.available
                            onClicked:localPicker.choose(binding.tool)
                        }
                    }
                }
            }
        }
        RowLayout {
            Glyph { glyph:"info";tint:"blue" }
            LabelText { Layout.fillWidth:true; font.pixelSize:13; color:win.colors.muted; text:qsTr("解除绑定会保留文件，不影响其他模型或推理工具。") }
            Btn { text:qsTr("管理本地组件");kind:"link";onClicked:win.showDrafts=true }
        }
    }
    Popup {
        id: localPicker
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(640,win.width-60)
        padding: 21
        background: Card {}
        property var tool: ({})
        property var candidates: library.drafts.filter(d=>d.engine===tool.id && d.ready && d.folder!==tool.folder)
        function choose(t) { tool=t; library.refreshDrafts(); open() }
        contentItem: ColumnLayout {
            spacing: 13
            PanelTitle { text: qsTr("选择本地组件")+" · "+(localPicker.tool.name||"") }
            LabelText { Layout.fillWidth:true; text:panel.modelInfo.repo || "";color:win.colors.muted }
            LabelText { visible: !localPicker.candidates.length; text:qsTr("暂无可用的本地组件") }
            ListView {
                Layout.fillWidth:true
                Layout.preferredHeight:Math.min(300, count*70)
                clip:true
                model:localPicker.candidates
                delegate: RowLayout {
                    required property var modelData
                    width: ListView.view.width
                    height: 70
                    ColumnLayout {
                        Layout.fillWidth:true
                        LabelText { Layout.fillWidth:true; text:modelData.name }
                        LabelText { Layout.fillWidth:true; font.pixelSize:12; color:win.colors.muted; text:modelData.folder + " · " + win.pretty(modelData.bytes) }
                    }
                    Btn {
                        enabled: modelData.compatibility !== "incompatible"
                        text: enabled ? qsTr("绑定") : win.draftLabel(modelData);kind:"soft"
                        onClicked:{
                            const id=panel.mid,engine=localPicker.tool.id,folder=modelData.folder
                            localPicker.close()
                            win.ask(qsTr("确认绑定"),panel.modelInfo.repo+"\n"+folder+"\n"+qsTr("请确认模型与工具版本兼容。原组件文件会保留。"),qsTr("绑定"),()=>library.bindDraft(id,folder,engine))
                        }
                    }
                }
            }
            RowLayout {
                Layout.alignment:Qt.AlignRight
                Btn { text:qsTr("取消");onClicked:localPicker.close() }
                Btn { text:qsTr("搜索草稿模型");kind:"major";onClicked:{ localPicker.close();win.searchDrafts(panel.mid,localPicker.tool.id) } }
            }
        }
    }
}
