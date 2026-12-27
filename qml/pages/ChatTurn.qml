import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import "../components"

ColumnLayout {
    id: block
    required property var turn
    required property string modelName
    required property var session
    property bool current: false
    property bool generating: false
    property bool markdown: true
    property bool expanded: current
    signal reuse(string question)
    spacing: 0
    visible: !!(turn.question || turn.answer || turn.reasoning || generating)

    component Selectable: TextEdit {
        readOnly: true
        selectByMouse: true
        wrapMode: TextEdit.Wrap
        textFormat: TextEdit.PlainText
        color: win.colors.text
        selectionColor: win.colors.primary
        selectedTextColor: "white"
        font.pixelSize: 16
    }

    LabelText {
        visible: !!block.turn.question
        Layout.alignment: Qt.AlignRight
        Layout.topMargin: 16
        Layout.bottomMargin: 8
        text: [qsTr("你"),block.turn.askedAt].filter(Boolean).join("   ")
        font.pixelSize: 13
        color: win.colors.secondary
    }
    Rectangle {
        visible: !!block.turn.question
        Layout.alignment: Qt.AlignRight
        Layout.bottomMargin: 20
        implicitWidth: Math.min(block.width * .8, question.implicitWidth + 34)
        implicitHeight: question.contentHeight + 22
        color: win.darkMode ? "#23496b" : "#dcedff"
        radius: 12
        Selectable {
            id: question
            objectName: block.current ? "chatQuestion" : ""
            anchors.centerIn: parent
            width: parent.width - 34
            text: block.turn.question || ""
        }
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: 12
        Glyph { glyph: "logo"; side: 32 }
        LabelText {
            Layout.maximumWidth: block.width * .72
            text: block.modelName
            font.weight: Font.DemiBold
            font.pixelSize: 16
        }
        LabelText { text: block.turn.repliedAt || ""; font.pixelSize: 13; color: win.colors.muted }
        Item { Layout.fillWidth: true }
    }

    Rectangle {
        visible: !!block.turn.reasoning
        Layout.fillWidth: true
        Layout.leftMargin: 46
        Layout.topMargin: 10
        implicitHeight: 39 + (block.expanded ? thought.contentHeight + 18 : 0)
        color: win.darkMode ? "#192337" : "#f0effb"
        border.color: win.darkMode ? "#40506a" : "#d9d5ed"
        radius: 9
        Rectangle {
            visible: block.expanded
            x: 1; y: 3; width: 3; height: parent.height - 6
            color: win.colors.purple; radius: 1.5
        }
        AbstractButton {
            objectName: block.current ? "toggleThought" : ""
            width: parent.width
            height: 39
            hoverEnabled: true
            Accessible.name: qsTr("思考过程")
            onClicked: block.expanded = !block.expanded
            contentItem: RowLayout {
                spacing: 11
                Item { implicitWidth: 6 }
                Glyph { glyph: "thought"; tint: win.darkMode ? "light" : "dark"; side: 20 }
                LabelText { text: qsTr("思考过程"); font.weight: Font.DemiBold }
                LabelText {
                    Layout.fillWidth: true
                    text: block.turn.thoughtMs ? "·   " + qsTr("%1 秒").arg((block.turn.thoughtMs/1000).toFixed(1))
                        : block.generating && !block.turn.answer ? qsTr("思考中") : ""
                    color: win.colors.muted; font.pixelSize: 13
                }
                Glyph { glyph: block.expanded ? "down" : "right"; tint: win.darkMode ? "white" : "grey"; side: 16 }
                Item { implicitWidth: 6 }
            }
            HoverHandler { cursorShape: Qt.PointingHandCursor }
        }
        Selectable {
            id: thought
            visible: block.expanded
            x: 54; y: 42; width: parent.width - 74
            text: visible ? block.turn.reasoning || "" : ""
            color: win.darkMode ? "#c0c8e0" : "#555575"
            font.pixelSize: 14
        }
    }
    Selectable {
        id: body
        objectName: block.current ? "chatOutput" : ""
        Accessible.name: qsTr("模型输出")
        visible: !!block.turn.answer
        Layout.fillWidth: true
        Layout.leftMargin: 46
        Layout.topMargin: 16
        textFormat: TextEdit.RichText
        property string raw: block.turn.answer || ""
        text: block.session ? block.session.formatAnswer(raw,block.markdown) : ""
    }
    RowLayout {
        Layout.leftMargin: 41
        Layout.fillWidth: true
        Layout.topMargin: 14
        Layout.bottomMargin: 10
        spacing: 6
        Btn {
            visible: !!block.turn.answer
            kind: "icon"; glyph: "copy"; tip: qsTr("复制回答")
            onClicked: studio.copy(block.turn.answer)
        }
        Btn {
            visible: !!block.turn.question && !block.turn.image
            kind: "icon"; glyph: "restart"; tip: qsTr("重新编辑提问")
            onClicked: block.reuse(block.turn.question)
        }
        Rectangle { visible: !!block.turn.answer; implicitHeight: 15; implicitWidth: 1; color: win.colors.line }
        LabelText {
            Layout.fillWidth: true
            Layout.leftMargin: 8
            color: win.colors.muted
            font.pixelSize: 12
            wrapMode: Text.Wrap
            text: {
                const t = block.turn
                if (block.generating && (t.answer || t.reasoning)) return ""
                if (!t.tokens) return win.ui(t.result || "")
                const rate = t.answerMs > 0 ? (t.tokens * 1000 / t.answerMs).toFixed(1) + " tok/s" : ""
                return [win.ui(t.result || ""), t.tokens + " tokens", rate].filter(Boolean).join("   ·   ")
            }
        }
        Btn {
            objectName: block.current ? "toggleMarkdown" : ""
            visible: !!block.turn.answer
            kind: "icon"; glyph: "code"
            tip: block.markdown ? qsTr("查看原文") : qsTr("渲染 Markdown")
            onClicked: block.markdown = !block.markdown
        }
    }
}
