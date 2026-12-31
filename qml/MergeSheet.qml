// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// Contacts that become one, as it will be. Nothing is merged before the person says so.
Sheet {
    id: sheet
    required property var app
    property var ids: [] // the first one stays
    property var result: null
    property bool busy: false
    property var then: null
    glyph: "merge"
    cardWidth: Theme.px(540)
    title: qsTr("Merge %n contact(s)", "", ids.length)
    onDismissed: finish()
    onAccepted: go()
    function finish() { open = false; const next = then; then = null; next ? next() : app.rest(); }
    function show(ids, then) { sheet.then = then ?? null; open = true; busy = false; look(ids); }
    function look(ids) {
        sheet.ids = ids;
        result = null;
        app.mirror.send("Merge", ids, [true], out => { if (JSON.stringify(ids) === JSON.stringify(sheet.ids)) result = out.contact ?? null; });
    }
    function go() {
        if (busy || !result)
            return;
        busy = true;
        app.mirror.send("Merge", ids, [false], out => {
            busy = false;
            app.mirror.people.pickNone();
            app.current = out.id;
            app.undoable(qsTr("Merged: %1").arg(result.name), out.undo, "merge");
            finish();
        });
    }
    Connections { target: sheet.app.mirror; enabled: sheet.open; function onFailed() { sheet.busy = false; if (!sheet.result) sheet.open = false; } }
    component Words: Text { width: parent.width; wrapMode: Text.Wrap; lineHeight: 1.12; color: Theme.dim; font.pixelSize: Theme.px(12) }
    Words { text: qsTr("Which one gives the name, the picture and the birthday?") }
    Repeater {
        model: sheet.ids.slice().sort((a, b) => a - b) // they stay where they are when another one is chosen
        Rectangle {
            id: one
            required property double modelData
            readonly property var person: sheet.app.mirror.people.one(modelData)
            readonly property bool on: sheet.ids[0] === modelData
            function choose() { if (!on && !sheet.busy) sheet.look([modelData, ...sheet.ids.filter(id => id !== modelData)]); }
            width: parent.width
            height: Theme.px(50)
            radius: 12
            color: on ? Qt.alpha(Theme.accent, Theme.dark ? 0.26 : 0.18) : press.containsMouse ? Theme.hover : Theme.row
            border.width: activeFocus ? 2 : 1
            border.color: activeFocus ? Theme.accent : Theme.edge
            activeFocusOnTab: true
            Accessible.role: Accessible.RadioButton
            Accessible.name: person.name ?? ""
            Accessible.checked: on
            Accessible.onPressAction: choose()
            Keys.onSpacePressed: choose()
            Face { x: 8; anchors.verticalCenter: parent.verticalCenter; size: Theme.px(34); person: one.person }
            Column {
                x: 18 + Theme.px(34)
                width: parent.width - x - 16 - Theme.px(18)
                anchors.verticalCenter: parent.verticalCenter
                Text { width: parent.width; elide: Text.ElideRight; text: one.person.name ?? ""; textFormat: Text.PlainText; color: Theme.text; font.pixelSize: Theme.px(13); font.weight: one.on ? Font.DemiBold : Font.Normal }
                Text { width: parent.width; elide: Text.ElideRight; text: [one.person.note, sheet.app.whereIs(one.person.book)].filter(t => t).join("  ·  "); textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: Theme.px(11) }
            }
            Glyph { visible: one.on; anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter } size: Theme.px(18); name: "check"; color: Theme.accent }
            MouseArea { id: press; anchors.fill: parent; hoverEnabled: true; onClicked: one.choose() }
        }
    }
    Text { topPadding: 6; text: qsTr("This is how it will be"); color: Theme.dim; font.pixelSize: Theme.px(12); font.weight: Font.DemiBold }
    Row {
        visible: !!sheet.result
        spacing: 12
        width: parent.width
        Face { size: Theme.px(44); person: ({ id: sheet.ids.find(id => sheet.app.mirror.people.one(id).photo === sheet.result?.photo) ?? 0, name: sheet.result?.name, photo: sheet.ids.some(id => sheet.app.mirror.people.one(id).photo === sheet.result?.photo) ? sheet.result?.photo : "" }) }
        Column {
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - 12 - Theme.px(44)
            Text { width: parent.width; wrapMode: Text.Wrap; text: sheet.result?.name ?? ""; textFormat: Text.PlainText; color: Theme.text; font.pixelSize: Theme.px(16); font.weight: Font.DemiBold }
            Text { visible: text !== ""; width: parent.width; wrapMode: Text.Wrap; text: sheet.result ? Say.work(sheet.result) : ""; textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: Theme.px(12) }
        }
    }
    Facts { width: parent.width; app: sheet.app; plain: true; person: sheet.result ?? {} }
    Words { text: qsTr("Nothing of the others is lost: what has no place of its own goes to the notes. The others are deleted, on their servers too. You can undo it, now or later in the preferences.") }
    buttons: [
        PillButton { primary: true; enabled: !sheet.busy && !!sheet.result; text: qsTr("Merge"); onClicked: sheet.go() },
        PillButton { enabled: !sheet.busy; text: qsTr("Cancel"); onClicked: sheet.dismiss() }
    ]
}
