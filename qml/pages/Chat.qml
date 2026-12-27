import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import "../components"

ColumnLayout {
    id: chat
    objectName: "localChat"
    property var inference: studio.services.selection ? studio.services : studio.chat
    onInferenceChanged: {
        attachment = ""
        preview = ""
        if (timeline && inference) resetView()
    }
    readonly property var running: studio.services.instances.filter(m => m.state === "ready")
    readonly property var selected: running.find(m => m.generation === studio.services.selection)
    function nameFor(m) {
        return library.models.find(v => v.id === m.modelId)?.family || m.model
    }
    readonly property string modelName: selected ? nameFor(selected) : studio.current.family || studio.profile.modelId || qsTr("选择模型")
    readonly property string engineName: selected ? toolsManager.engines.find(t => t.id === selected.engine)?.name || selected.engine : win.engine.name || ""
    property var snapshot: ({})
    function refresh() {
        if (inference) snapshot = inference.currentTurn()
    }
    function resetView() {
        timeline.latest()
        refreshTurn()
    }
    function refreshTurn() {
        renderTimer.stop()
        refresh()
        live.expanded = true
        live.markdown = true
        Qt.callLater(timeline.syncBottom)
    }
    function reuse(text) {
        if (prompt.text && prompt.text !== text) {
            win.ask(qsTr("替换输入内容？"), qsTr("当前未发送的内容将被替换。"), qsTr("替换"), () => prompt.text = text)
        } else {
            prompt.text = text
            prompt.cursorPosition = text.length
            prompt.forceActiveFocus()
        }
    }
    Component.onCompleted: resetView()
    Timer { id: renderTimer; interval: 90; onTriggered: chat.refresh() }
    property url attachment: ""
    property url preview: ""
    spacing: 10
    function removeImage() {
        inference.discardPaste()
        attachment = ""
        preview = ""
    }
    Connections {
        target: chat.inference
        function onImagePasted(url, thumbnail) {
            chat.attachment = url
            chat.preview = thumbnail
        }
        function onResetComposer() { chat.removeImage(); chat.resetView() }
        function onResponseChanged() {
            if (chat.inference.generating) {
                if (!renderTimer.running) renderTimer.start()
            } else {
                renderTimer.stop()
                chat.refresh()
            }
        }
    }
    Component.onDestruction: if (inference) inference.discardPaste()

    function submit() {
        if (inference.send(prompt.text, attachment)) {
            refreshTurn();
            prompt.clear();
            removeImage();
        }
    }

    FileDialog {
        id: imagePicker
        title: qsTr("选择图片")
        nameFilters: ["PNG / JPEG (*.png *.jpg *.jpeg)"]
        onAccepted: {
            chat.removeImage()
            chat.attachment = selectedFile
            chat.preview = selectedFile
        }
    }
    Rule {}
    RowLayout {
        Layout.fillWidth: true
        spacing: 10
        ChoiceBox {
            id: modelChoice
            objectName: "chatModelPicker"
            Layout.preferredWidth: Math.min(300, Math.max(200,modelLabel.implicitWidth + 67))
            Layout.preferredHeight: 36
            popup.width: Math.max(width,340)
            readonly property var entries: chat.running.concat(library.models.filter(m =>
                !chat.running.some(row => row.modelId === m.id)))
            model: entries.map(m => m.generation ? chat.nameFor(m) + " · " + m.engine + " · :" + m.port :
                                [m.family,m.quant].filter(Boolean).join(" · "))
            currentIndex: entries.findIndex(m => m.generation ? m.generation === studio.services.selection :
                                            !chat.selected && m.id === studio.current.id)
            enabled: !studio.chat.generating && !studio.services.generating && !studio.documents.busy
            contentItem: RowLayout {
                spacing: 9
                Rectangle { implicitWidth: 10; implicitHeight: 10; radius: 5; color: chat.inference.ready ? win.colors.positive : win.colors.muted }
                LabelText {
                    id: modelLabel
                    Layout.fillWidth: true
                    text: chat.modelName
                    font.weight: Font.DemiBold
                    font.pixelSize: 15
                    elide: Text.ElideMiddle
                }
            }
            onActivated: index => {
                const m = entries[index]
                if (!m) return
                if (m.generation) {
                    if (studio.services.select(m.generation))
                        win.showServiceChat = m.generation !== win.defaultChat
                } else {
                    win.showServiceChat = false
                    if (m.id !== studio.current.id) win.switchTo(m)
                    else if (!studio.chat.ready) win.page = 0
                }
            }
        }
        LabelText {
            Layout.fillWidth: true
            font.pixelSize: 13
            color: win.colors.secondary
            text: {
                const ctx = chat.selected?.context
                const limit = ctx ? (ctx % 1024 ? String(ctx) : ctx / 1024 + "K") : studio.profile.maxContext
                return [chat.engineName,limit, !chat.inference.ready ? qsTr("未启动") :
                    chat.inference.images ? qsTr("支持图片") : qsTr("纯文本")].filter(Boolean).join("   ·   ")
            }
            ToolTip.visible: hover.hovered
            ToolTip.text: win.ui(chat.inference.detail) + "\n" + win.ui(chat.inference.capability)
            HoverHandler { id: hover }
        }
        ChoiceBox {
            id: history
            objectName: "chatHistory"
            Layout.preferredHeight: 35
            Layout.preferredWidth: historyLabel.implicitWidth + 68
            popup.width: 300
            popup.x: width - popup.width
            enabled: count > 0 && !chat.inference.generating
            model: chat.inference.archives.map(item => item.title)
            currentIndex: chat.inference.archives.findIndex(item => item.id === chat.inference.activeChat)
            contentItem: RowLayout {
                Glyph { glyph: "history"; side: 17 }
                LabelText { id: historyLabel; text: qsTr("历史会话"); font.pixelSize: 13 }
            }
            onActivated: index => chat.inference.openChat(index)
        }
        Btn {
            visible: !!chat.inference.activeChat
            enabled: !chat.inference.generating
            objectName: "deleteChat"
            glyph: "trash"; kind: "icon"; tip: qsTr("删除对话")
            onClicked: {
                const id = chat.inference.activeChat
                win.ask(qsTr("删除当前对话？"), qsTr("这段对话的所有消息都将从本机删除，删除后无法恢复。"), qsTr("删除对话"), function () {
                    if (id && id === chat.inference.activeChat && !chat.inference.generating)
                        chat.inference.clear()
                })
            }
        }
        Btn {
            text: qsTr("新对话")
            glyph: "plus"
            enabled: !chat.inference.generating
            onClicked: chat.inference.newChat()
        }
    }
    Rule {}

    Item {
        Layout.fillWidth: true
        Layout.fillHeight: true
        ColumnLayout {
            z: 1
            anchors.centerIn: parent
            width: parent.width * .8
            visible: !chat.inference.pastTurns.length && !live.visible
            spacing: 10
            Glyph { Layout.alignment: Qt.AlignHCenter; glyph: "logo"; side: 44 }
            PanelTitle { Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter; text: chat.modelName }
            LabelText {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                color: win.colors.muted
                text: win.ui(chat.snapshot.result) || (chat.inference.ready ? qsTr("发送消息开始对话") : win.ui(chat.inference.detail) || qsTr("请先启动模型服务"))
            }
            Btn {
                Layout.alignment: Qt.AlignHCenter
                visible: !chat.inference.ready
                kind: "soft"
                text: qsTr("运行总览")
                onClicked: win.page = 0
            }
        }
        Flickable {
            id: timeline
            objectName: "chatTimeline"
            anchors.fill: parent
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            contentWidth: width
            contentHeight: thread.height + 12
            flickableDirection: Flickable.VerticalFlick
            readonly property real maxY: Math.max(0, contentHeight - height)
            property bool follow: true
            function latest() {
                cancelFlick()
                follow = true
                contentY = maxY
            }
            function syncBottom() {
                if (follow && !bar.pressed && !moving) contentY = maxY
            }
            // Only user navigation pauses following. Layout changes and reaching
            // the bottom by hand must never override the reader's choice.
            onMovementStarted: if (maxY > 0) follow = false
            onMaxYChanged: if (follow) Qt.callLater(syncBottom)
            ScrollBar.vertical: ScrollBar {
                id: bar
                objectName: "chatScrollBar"
                policy: timeline.maxY > 1 ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
                onPressedChanged: if (pressed) timeline.follow = false
                contentItem: Rectangle {
                    implicitWidth: 7; radius: 4
                    color: bar.pressed || bar.hovered ? win.colors.accent : win.colors.strongBorder
                }
            }
            Column {
                id: thread
                x: 16
                width: timeline.width - 32
                spacing: 12
                Repeater {
                    model: chat.inference.pastTurns
                    delegate: ChatTurn {
                        required property var modelData
                        width: thread.width
                        turn: modelData
                        modelName: chat.modelName
                        session: chat.inference
                        onReuse: text => chat.reuse(text)
                    }
                }
                ChatTurn {
                    id: live
                    width: thread.width
                    current: true
                    turn: chat.snapshot
                    modelName: chat.modelName
                    session: chat.inference
                    generating: chat.inference.generating
                    onReuse: text => chat.reuse(text)
                }
            }
        }
        Btn {
            objectName: "jumpLatest"
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 8
            visible: !timeline.follow && timeline.maxY > 0 && (chat.inference.generating || timeline.maxY - timeline.contentY > 1)
            text: qsTr("回到最新消息")
            glyph: "latest"
            kind: "soft"
            ink: win.colors.text
            padding: 25
            implicitHeight: 39
            background: Rectangle {
                radius: height / 2; color: win.colors.panel
                border.color: win.colors.accent
                Rectangle { visible: chat.inference.generating; width: 6; height: 6; radius: 3; color: win.colors.accent; anchors.right: parent.right; anchors.rightMargin: 12; anchors.verticalCenter: parent.verticalCenter }
            }
            onClicked: timeline.latest()
        }
    }

    Card {
        Layout.fillWidth: true
        implicitHeight: composer.implicitHeight + 26
        ColumnLayout {
            id: composer
            anchors.fill: parent
            anchors.margins: 13
            spacing: 8
            ScrollView {
                Layout.fillWidth: true
                Layout.preferredHeight: 59
                clip: true
                TextArea {
                    id: prompt
                    color: win.colors.text
                    font.pixelSize: 15
                    placeholderTextColor: win.colors.muted
                    objectName: "chatPrompt"
                    Accessible.name: qsTr("消息")
                    Keys.onPressed: event => {
                        if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                            if (prompt.inputMethodComposing || (event.modifiers & Qt.ShiftModifier))
                                return
                            event.accepted = true
                            if (!event.isAutoRepeat && sendButton.enabled)
                                chat.submit()
                            return
                        }
                        if (event.matches(StandardKey.Paste))
                            event.accepted = inference.images && inference.pasteImage()
                    }
                    placeholderText: !win.showServiceChat && studio.current.family === "Xiaomi-OCR-0" ? qsTr("粘贴或添加图片后直接发送可识别为 Markdown，也可输入提取要求") : inference.images ? qsTr("输入消息或粘贴图片") : qsTr("输入消息")
                    textFormat: TextEdit.PlainText
                    wrapMode: TextEdit.Wrap
                }
            }
            RowLayout {
                id: composeActions
                Btn {
                    text: qsTr("添加图片")
                    glyph: "attach"
                    enabled: inference.images && !inference.generating
                    onClicked: imagePicker.open()
                }
                ReasoningPicker {
                    session: chat.inference
                    insetAbove: composer.y + composeActions.y + y
                    onActivated: prompt.forceActiveFocus()
                }
                Image {
                    objectName: "chatThumbnail"
                    visible: chat.preview.toString() !== ""
                    source: chat.preview
                    cache: false
                    sourceSize: Qt.size(144, 96)
                    Layout.preferredWidth: 66
                    Layout.preferredHeight: 44
                    fillMode: Image.PreserveAspectFit
                    autoTransform: true
                }
                LabelText {
                    Layout.fillWidth: true
                    elide: Text.ElideMiddle
                    text: chat.attachment.toString().startsWith("clipboard:") ? qsTr("粘贴的图片") :
                          chat.attachment.toString() ? decodeURIComponent(chat.attachment.toString().split("/").pop()) : ""
                }
                Btn {
                    text: qsTr("移除图片")
                    visible: chat.attachment.toString() !== ""
                    onClicked: chat.removeImage()
                }
                RowLayout {
                    visible: chat.inference.generating
                    spacing: 5
                    Repeater {
                        model: 3
                        Rectangle {
                            required property int index
                            implicitHeight: 6; implicitWidth: 6; radius: 3; color: win.colors.accent
                            SequentialAnimation on opacity {
                                running: chat.visible && chat.inference.generating && win.motion
                                loops: Animation.Infinite
                                PauseAnimation { duration: index * 100 }
                                NumberAnimation { from: .4; to: 1; duration: 300 }
                                NumberAnimation { to: .4; duration: 300 }
                                PauseAnimation { duration: (2-index)*100 }
                            }
                        }
                    }
                    LabelText { Layout.leftMargin: 6; text: qsTr("正在生成"); color: win.colors.secondary; font.pixelSize: 13 }
                }
                LabelText {
                    visible: sendButton.visible && !chat.attachment.toString() && composer.width > 680
                    text: sendButton.tip
                    color: win.colors.muted
                    font.pixelSize: 12
                }
                Btn {
                    objectName: "stopGeneration"
                    tip: qsTr("取消生成")
                    visible: chat.inference.generating
                    implicitHeight: 37; implicitWidth: 37
                    background: Rectangle { radius: 19; color: win.colors.primary }
                    contentItem: Item { Rectangle { anchors.centerIn: parent; width: 13; height: 13; radius: 2; color: "white" } }
                    onClicked: chat.inference.cancel()
                }
                Btn {
                    id: sendButton
                    objectName: "chatSend"
                    visible: !chat.inference.generating
                    glyph: "send"
                    implicitHeight: 37; implicitWidth: 37
                    tip: qsTr("回车发送，Shift + 回车换行")
                    kind: "major"
                    enabled: chat.inference.ready && !chat.inference.generating &&
                             (prompt.text.trim().length > 0 || chat.attachment.toString() !== "")
                    onClicked: chat.submit()
                }
            }
        }
    }
}
