// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// Contacts that seem to be the same. They are only shown.
Sheet {
    id: sheet
    required property var app
    property var groups: null // of Service::Duplicates; null while it looks
    glyph: "merge"
    light: true
    cardWidth: Theme.px(540)
    title: qsTr("Repeated ones")
    onDismissed: app.rest()
    onAccepted: dismiss()
    function show() {
        open = true;
        app.mirror.act("Duplicates", [], all => groups = all);
    }
    component Words: Text { width: parent.width; wrapMode: Text.Wrap; lineHeight: 1.12; color: Theme.dim; font.pixelSize: Theme.px(12) }
    Words { text: sheet.groups === null ? qsTr("Looking…") : sheet.groups.length ? qsTr("These seem to be the same. Nothing is merged by itself: look at each one.") : qsTr("No contact seems to be there twice. To merge others, choose them in the list with Ctrl and the mouse.") }
    Repeater {
        model: (sheet.groups ?? []).slice(0, 100) // shortcut: the first 100, the next ones come when these are done
        Rectangle {
            id: group
            required property var modelData
            readonly property var those: modelData.ids.map(id => sheet.app.mirror.people.one(id)).filter(one => one.id)
            width: parent.width
            height: inside.height + 22
            radius: 14
            color: Theme.row
            border.color: Theme.edge
            Column {
                id: inside
                x: 12
                y: 11
                width: parent.width - 24
                spacing: 6
                Repeater {
                    model: group.those.slice(0, 6)
                    Row {
                        id: one
                        required property var modelData
                        width: parent.width
                        spacing: 10
                        Face { size: Theme.px(28); person: one.modelData }
                        Column {
                            width: parent.width - 10 - Theme.px(28)
                            anchors.verticalCenter: parent.verticalCenter
                            Text { width: parent.width; elide: Text.ElideRight; text: one.modelData.name; textFormat: Text.PlainText; color: Theme.text; font.pixelSize: Theme.px(13) }
                            Text { width: parent.width; elide: Text.ElideRight; text: [one.modelData.note, sheet.app.whereIs(one.modelData.book)].filter(t => t).join("  ·  "); textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: Theme.px(11) }
                        }
                    }
                }
                Flow {
                    width: parent.width
                    spacing: 6
                    PillButton { implicitHeight: Theme.px(28); primary: true; text: qsTr("Look and merge…"); onClicked: { sheet.open = false; sheet.app.merge(group.modelData.ids, () => sheet.show()); } }
                    PillButton { implicitHeight: Theme.px(28); text: qsTr("Not the same"); onClicked: sheet.app.mirror.send("Apart", group.modelData.ids, [], () => sheet.show()) }
                    Text { height: Theme.px(28); verticalAlignment: Text.AlignVCenter; text: ({ email: qsTr("same e-mail"), phone: qsTr("same phone"), name: qsTr("same name") })[group.modelData.why] ?? ""; color: Theme.dim; font.pixelSize: Theme.px(11) }
                }
            }
        }
    }
    buttons: PillButton { text: qsTr("Close"); onClicked: sheet.dismiss() }
}
