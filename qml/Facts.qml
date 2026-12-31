// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// Everything of one contact, to read and to copy.
Column {
    id: facts
    required property var app
    property var person: ({})
    property bool plain: false // only to look at
    spacing: 10
    readonly property var groups: {
        const p = person, out = [];
        const add = (glyph, rows) => { if (rows.length) out.push({ glyph: glyph, rows: rows }); };
        add("call", (p.phones ?? []).map(one => ({ text: one.value, note: Say.of(one, qsTr("Phone")), glyph: "call" })));
        add("mail", (p.emails ?? []).map(one => ({ text: one.value, note: Say.of(one, qsTr("E-mail")), link: "mailto:" + encodeURIComponent(one.value).replace("%40", "@"), does: qsTr("Write") })));
        add("sms", (p.chats ?? []).map(one => ({ text: one.value.replace(/^[a-z][a-z0-9+.-]*:(?=[^/])/i, ""), note: Say.of(one, one.value.match(/^[a-z][a-z0-9+.-]*(?=:)/i)?.[0] ?? qsTr("Chat")) })));
        add("location-on", (p.addresses ?? []).map(one => ({ text: Say.address(one), note: Say.of(one, qsTr("Address")) })));
        add("link", (p.links ?? []).map(one => ({ text: one.value, note: Say.of(one, qsTr("Link")), link: /^https?:/i.test(one.value) ? one.value : /^[^\s:/]+\.[^\s:]+$/.test(one.value) ? "https://" + one.value : "", does: qsTr("Open") })));
        add("celebration", [...(p.birthday ? [{ text: Say.mirror.write(p.birthday), note: qsTr("Birthday") + "  ·  " + Say.birthday(p.birthday) }] : []), ...(p.anniversary ? [{ text: Say.mirror.write(p.anniversary), note: qsTr("Anniversary") }] : [])]);
        add("info", [...(p.nick ? [{ text: p.nick, note: qsTr("Nickname") }] : []), ...(p.role ? [{ text: p.role, note: qsTr("Role") }] : []), ...(p.notes ? [{ text: p.notes, note: qsTr("Notes") }] : []), ...(p.others ?? []).filter(one => one.text).map(one => ({ text: one.text, note: one.name }))]);
        return out;
    }
    Repeater {
        model: facts.groups
        Rectangle {
            id: group
            required property var modelData
            width: facts.width
            height: rows.height + 8
            radius: 14
            color: Theme.card
            border.color: Theme.edge
            Glyph { x: 14; y: Theme.px(17); size: Theme.px(18); name: group.modelData.glyph; color: Theme.accent }
            Column {
                id: rows
                x: 22 + Theme.px(18)
                y: 4
                width: parent.width - x - 4
                Repeater {
                    model: group.modelData.rows
                    Rectangle {
                        id: row
                        required property var modelData
                        readonly property bool near: over.containsMouse || copy.hovered || go.hovered || activeFocus
                        function take() { if (!facts.plain) facts.app.copy(modelData.text); }
                        width: rows.width
                        height: words.height + 14
                        radius: 10
                        color: near && !facts.plain ? Theme.hover : "transparent"
                        border.width: activeFocus ? 2 : 0
                        border.color: Theme.accent
                        activeFocusOnTab: !facts.plain
                        Accessible.role: facts.plain ? Accessible.StaticText : Accessible.Button
                        Accessible.name: modelData.note + ": " + modelData.text
                        Accessible.description: facts.plain ? "" : qsTr("Copy")
                        Accessible.onPressAction: take()
                        Keys.onReturnPressed: take()
                        Keys.onSpacePressed: take()
                        Column {
                            id: words
                            x: 8
                            y: 7
                            width: parent.width - 16 - (facts.plain ? 0 : (row.modelData.link ? 8 : 6) + Theme.px(28) * (row.modelData.link ? 2 : 1))
                            spacing: 1
                            Text { width: parent.width; wrapMode: Text.Wrap; text: row.modelData.text; textFormat: Text.PlainText; color: Theme.text; font.pixelSize: Theme.px(14); font.features: ({ "tnum": 1 }); maximumLineCount: 60; elide: Text.ElideRight }
                            Text { width: parent.width; elide: Text.ElideRight; text: row.modelData.note; textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: Theme.px(11) }
                        }
                        MouseArea { id: over; anchors.fill: parent; hoverEnabled: true; enabled: !facts.plain; cursorShape: Qt.PointingHandCursor; onClicked: row.take() }
                        Row {
                            visible: !facts.plain
                            anchors { right: parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter }
                            GlyphButton { id: go; property bool hovered: false; HoverHandler { onHoveredChanged: go.hovered = hovered } visible: !!row.modelData.link; size: Theme.px(16); glyph: row.modelData.link?.startsWith("mailto:") ? "mail" : "open-in-new"; label: row.modelData.does ?? ""; onClicked: facts.app.mirror.visit(row.modelData.link) }
                            GlyphButton { id: copy; property bool hovered: false; HoverHandler { onHoveredChanged: copy.hovered = hovered } activeFocusOnTab: false; size: Theme.px(16); opacity: row.near ? 1 : 0.35; glyph: "content-copy"; label: qsTr("Copy"); onClicked: row.take() }
                        }
                    }
                }
            }
        }
    }
    Flow {
        visible: (facts.person.labels ?? []).length > 0
        width: parent.width
        spacing: 6
        Repeater { model: facts.person.labels ?? []; Chip { required property string modelData; enabled: !facts.plain; glyph: "label"; text: modelData; onClicked: facts.app.go("label:" + modelData) } }
    }
}
