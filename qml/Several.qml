// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// The phones of a form, or the e-mails, addresses, links or chats: as many as there are.
Column {
    id: several
    required property var app
    property string title
    property string glyph
    property string hint
    property var kinds: []
    property bool address: false
    property var before: [] // as they were
    readonly property var parts: address ? ["street", "extra", "box", "code", "city", "region", "country"] : ["value"]
    readonly property var names: ({ street: qsTr("Street"), extra: qsTr("Complement"), box: qsTr("P.O. box"), code: qsTr("Postal code"), city: qsTr("City"), region: qsTr("State"), country: qsTr("Country") })
    spacing: 6
    ListModel { id: rows }
    function load(list) {
        before = list ?? [];
        rows.clear();
        for (const one of before)
            append(one);
    }
    function append(one) { rows.append(Object.assign({ entry: one?.id ?? "", kind: one?.label ? "" : one?.kind ?? kinds[0], label: one?.label ?? "", own: !!one?.label }, Say.pairs(parts.map(part => [part, one?.[part] ?? ""])))); }
    function add() { append(null); Qt.callLater(() => all.itemAt(rows.count - 1)?.begin()); }
    function changes() { // as Service::Save takes them
        const out = [], left = [];
        for (let i = 0; i < rows.count; ++i) {
            const row = rows.get(i), was = before.find(one => one.id === row.entry), now = { kind: row.own && row.label ? "" : row.kind, label: row.own ? row.label.trim() : "" };
            for (const part of parts)
                now[part] = row[part].trim();
            if (parts.every(part => !now[part]))
                continue; // emptied: it goes
            if (was)
                left.push(was.id);
            if (!was || Object.keys(now).some(key => now[key] !== (was[key] ?? "").trim()))
                out.push(was ? Object.assign({ id: was.id }, now) : now);
        }
        return [...before.filter(one => !left.includes(one.id)).map(one => ({ id: one.id, gone: true })), ...out];
    }
    Repeater {
        id: all
        model: rows
        Rectangle {
            id: entry
            required property int index
            required property var model
            function begin() { (several.address ? fields.itemAt(0) : fields.itemAt(0)).input.forceActiveFocus(); }
            width: several.width
            height: body.height + 12
            radius: 14
            color: Theme.row
            border.color: Theme.edge
            Column {
                id: body
                x: 6
                y: 6
                width: parent.width - 12
                spacing: 5
                Item {
                    width: parent.width
                    height: Theme.px(28)
                    Chip {
                        id: chip
                        visible: !entry.model.own
                        text: Say.kind(entry.model.kind) || qsTr("Kind")
                        glyph: several.glyph
                        onClicked: several.app.menu([...several.kinds.map(kind => ({ name: Say.kind(kind), act: () => rows.setProperty(entry.index, "kind", kind) })), { name: qsTr("Another name…"), line: true, act: () => { rows.setProperty(entry.index, "own", true); Qt.callLater(() => own.input.forceActiveFocus()); } }], mapToItem(null, 0, height + 2))
                    }
                    TextBox { id: own; visible: entry.model.own; width: parent.width - 6 - Theme.px(28); implicitHeight: Theme.px(28); hint: qsTr("Name of this one"); text: entry.model.label; onEdited: rows.setProperty(entry.index, "label", text) }
                    GlyphButton { anchors { right: parent.right; verticalCenter: parent.verticalCenter } size: Theme.px(16); glyph: "close"; label: qsTr("Take away"); onClicked: rows.remove(entry.index) }
                }
                Flow {
                    width: parent.width
                    spacing: 5
                    Repeater {
                        id: fields
                        model: several.parts
                        TextBox {
                            required property string modelData
                            readonly property bool half: ["code", "city", "region", "country"].includes(modelData)
                            visible: !["extra", "box"].includes(modelData) || text !== "" || several.before.some(one => one.id === entry.model.entry && one[modelData])
                            width: half ? (parent.width - 5) / 2 : parent.width
                            implicitHeight: Theme.px(36)
                            hint: several.address ? several.names[modelData] : several.hint
                            text: entry.model[modelData]
                            onEdited: rows.setProperty(entry.index, modelData, text)
                        }
                    }
                }
            }
        }
    }
    PillButton { implicitHeight: Theme.px(28); glyph: "add"; text: several.title; onClicked: several.add() }
}
