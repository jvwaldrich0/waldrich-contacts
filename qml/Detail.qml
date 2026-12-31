// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// The contact that is chosen.
Item {
    id: detail
    required property var app
    readonly property var person: app.person ?? ({})
    readonly property bool there: !!person.id
    readonly property var book: (app.state.books ?? []).find(b => b.id === person.book)
    Column {
        visible: !detail.there && detail.app.mirror.people.all > 0
        anchors.centerIn: parent
        spacing: 10
        Glyph { anchors.horizontalCenter: parent.horizontalCenter; size: Theme.px(44); name: "person"; color: Theme.faint }
        Text { text: qsTr("Choose a contact"); color: Theme.dim; font.pixelSize: Theme.px(13) }
    }
    Flickable {
        id: flick
        visible: detail.there
        acceptedButtons: Qt.NoButton
        anchors.fill: parent
        contentHeight: column.height + 24
        boundsBehavior: Flickable.StopAtBounds
        clip: contentHeight > height
        Connections { target: detail.app; function onCurrentChanged() { flick.contentY = 0; } }
        Column {
            id: column
            readonly property bool wide: width > Theme.px(430)
            x: Math.max(4, (flick.width - width) / 2)
            y: 8
            width: Math.min(flick.width - 14, Theme.px(620))
            spacing: 10
            Item {
                width: parent.width
                height: 4 + face.height + (column.wide ? 0 : words.height + 8)
                Face { id: face; x: column.wide ? 4 : (parent.width - width) / 2; size: Theme.px(88); person: detail.person }
                Column {
                    id: words
                    x: column.wide ? 22 + face.width : 0
                    y: column.wide ? (4 + face.height - height) / 2 : 10 + face.height
                    width: parent.width - x
                    spacing: 3
                    Text { width: parent.width; horizontalAlignment: column.wide ? Text.AlignLeft : Text.AlignHCenter; wrapMode: Text.Wrap; maximumLineCount: 3; elide: Text.ElideRight; text: detail.person.name ?? ""; textFormat: Text.PlainText; color: Theme.text; font.pixelSize: Theme.px(21); font.weight: Font.DemiBold; Accessible.role: Accessible.Heading; Accessible.name: text }
                    Text { visible: text !== ""; width: parent.width; horizontalAlignment: column.wide ? Text.AlignLeft : Text.AlignHCenter; wrapMode: Text.Wrap; maximumLineCount: 2; elide: Text.ElideRight; text: Say.work(detail.person); textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: Theme.px(13) }
                    Text { visible: (detail.app.state.books ?? []).length > 1; width: parent.width; horizontalAlignment: column.wide ? Text.AlignLeft : Text.AlignHCenter; elide: Text.ElideRight; text: detail.app.whereIs(detail.person.book) + (detail.person.readOnly ? "  ·  " + qsTr("only to read") : ""); textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: Theme.px(11) }
                }
            }
            Flow {
                readonly property real need: [number, write, change, dots].reduce((sum, one) => one.visible ? sum + one.width + spacing : sum, 0)
                x: column.wide ? 0 : Math.max(0, (parent.width - need) / 2)
                width: parent.width - x
                spacing: 8
                PillButton { id: number; visible: !!detail.person.phones?.length; glyph: "call"; text: qsTr("Copy number"); onClicked: detail.app.copy(detail.person.phones[0].value) }
                PillButton { id: write; visible: !!detail.person.emails?.length; glyph: "mail"; text: qsTr("Write"); onClicked: detail.app.writeTo(detail.person) }
                PillButton { id: change; visible: detail.person.readOnly === false; glyph: "edit"; text: qsTr("Edit"); onClicked: detail.app.edit() }
                GlyphButton { id: dots; glyph: "more-horiz"; size: Theme.px(20); label: qsTr("More"); onClicked: detail.app.personMenu(detail.person, mapToItem(null, 0, height)) }
            }
            Rectangle {
                visible: detail.person.conflict === true
                width: parent.width
                height: differs.height + 20
                radius: 12
                color: Qt.alpha(Theme.warning, 0.14)
                Text { id: differs; x: 14; y: 10; width: parent.width - 28 - compare.width; wrapMode: Text.Wrap; text: qsTr("This contact was changed here and on the server."); color: Theme.text; font.pixelSize: Theme.px(12) }
                PillButton { id: compare; anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter } implicitHeight: Theme.px(26); text: qsTr("Compare"); onClicked: detail.app.compare(detail.person.id) }
            }
            Facts { width: parent.width; app: detail.app; person: detail.person }
            PillButton { visible: !!detail.person.photoAt; glyph: "download"; text: qsTr("Load the picture from %1").arg(detail.person.photoAt ?? ""); onClicked: detail.app.mirror.act("LoadPhoto", [detail.person.id], out => { if (out.problem) detail.app.toast(out.problem, "error"); }) }
            Text { visible: !!detail.person.onlyHere?.length; width: parent.width; wrapMode: Text.Wrap; text: qsTr("The server doesn't keep this, so it is only on this computer: %1").arg(Say.lines(detail.person.onlyHere ?? [])); textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: Theme.px(11) }
        }
    }
    Thumb { list: flick }
}
