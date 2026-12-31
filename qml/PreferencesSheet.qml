// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

Sheet {
    id: sheet
    required property var app
    readonly property var settings: app.state.settings ?? ({})
    glyph: "settings"
    light: true
    title: qsTr("Preferences")
    subtitle: "Contacts " + Qt.application.version
    onAccepted: open = false
    onDismissed: app.rest()
    component Words: Text { width: parent.width; wrapMode: Text.Wrap; lineHeight: 1.12; color: Theme.dim; font.pixelSize: Theme.px(12) }
    component Group: Rectangle {
        default property alias content: inside.data
        width: parent.width
        height: inside.height + 24
        radius: 14
        color: Theme.row
        border.color: Theme.edge
        Column { id: inside; x: 14; y: 12; width: parent.width - 28; spacing: 8 }
    }
    Group {
        Text { text: qsTr("Order of the list"); color: Theme.text; font.pixelSize: Theme.px(13) }
        Flow {
            width: parent.width
            spacing: 6
            Repeater {
                model: [{ key: "first", name: qsTr("First name") }, { key: "last", name: qsTr("Last name") }]
                Chip { required property var modelData; text: modelData.name; tint: Theme.accent; set: sheet.settings.order === modelData.key; onClicked: sheet.app.mirror.tell("SetSettings", { order: modelData.key }) }
            }
        }
    }
    Group {
        visible: books.count > 1
        Text { text: qsTr("New contacts go to"); color: Theme.text; font.pixelSize: Theme.px(13) }
        Flow {
            width: parent.width
            spacing: 6
            Repeater {
                id: books
                model: (sheet.app.state.books ?? []).filter(b => !b.readOnly && b.state !== "gone")
                Chip { required property var modelData; glyph: "contacts"; text: sheet.app.whereIs(modelData.id); tint: Theme.accent; set: sheet.settings.book === modelData.id; onClicked: sheet.app.mirror.tell("SetSettings", { book: modelData.id }) }
            }
        }
    }
    Group {
        visible: past.count > 0
        Text { text: qsTr("What can still be undone"); color: Theme.text; font.pixelSize: Theme.px(13) }
        Repeater {
            id: past
            model: (sheet.app.state.undos ?? []).slice(0, 12)
            Item {
                id: one
                required property var modelData
                width: parent.width
                height: Theme.px(34)
                Column {
                    anchors { left: parent.left; right: back.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
                    Text { width: parent.width; elide: Text.ElideRight; text: one.modelData.kind === "merge" ? qsTr("Merged: %1").arg(one.modelData.title) : one.modelData.kind === "import" ? qsTr("Imported: %n contact(s)", "", one.modelData.count) : one.modelData.count > 1 ? qsTr("Deleted: %n contact(s)", "", one.modelData.count) : qsTr("Deleted: %1").arg(one.modelData.title); textFormat: Text.PlainText; color: Theme.text; font.pixelSize: Theme.px(12) }
                    Text { text: sheet.app.mirror.moment(one.modelData.at); color: Theme.dim; font.pixelSize: Theme.px(11) }
                }
                PillButton { id: back; anchors { right: parent.right; verticalCenter: parent.verticalCenter } implicitHeight: Theme.px(28); text: qsTr("Undo"); onClicked: { sheet.open = false; sheet.app.rest(); sheet.app.takeBack(one.modelData.token); } }
            }
        }
    }
    Group {
        Words { text: qsTr("A service of the system keeps your contacts on this computer, synchronizes them with or without this window, and makes a copy each day.") }
        Flow {
            width: parent.width
            spacing: 8
            PillButton { glyph: "upload"; text: qsTr("Export"); onClicked: { sheet.open = false; sheet.app.saveFile("", []); } }
            PillButton { glyph: "download"; text: qsTr("Import"); onClicked: { sheet.open = false; sheet.app.loadFile(""); } }
        }
    }
    buttons: PillButton { primary: true; text: qsTr("Done"); onClicked: sheet.dismiss() }
}
