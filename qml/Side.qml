// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// Which contacts are listed: all, by address book, by label.
Item {
    id: side
    required property var app
    readonly property var mirror: app.mirror
    readonly property var rows: {
        const people = mirror.people, books = app.state.books ?? [], out = [{ scope: "all", name: qsTr("All"), glyph: "group", count: people.all }, { scope: "days", name: qsTr("Birthdays"), glyph: "celebration", count: people.birthdays }, { act: "twins", name: qsTr("Repeated ones"), glyph: "merge" }];
        if (people.labels.length)
            out.push({ head: qsTr("Labels") }, ...people.labels.map(one => ({ scope: "label:" + one.name, name: one.name, glyph: "label", count: one.count })));
        const own = books.filter(b => !b.account);
        out.push({ head: qsTr("Address books") }, ...own.map(b => ({ scope: "book:" + b.id, name: b.name, glyph: "contacts", count: b.contacts, book: b })));
        for (const account of app.state.accounts ?? [])
            out.push({ head: account.name, account: account }, ...books.filter(b => b.account === account.id).map(b => ({ scope: "book:" + b.id, name: b.name, glyph: "contacts", count: b.contacts, book: b })));
        return out;
    }
    ListView {
        id: list
        anchors { fill: parent; bottomMargin: 8 + Theme.px(30) }
        clip: true
        acceptedButtons: Qt.NoButton
        boundsBehavior: Flickable.StopAtBounds
        model: side.rows
        delegate: Item {
            id: row
            required property var modelData
            readonly property bool head: modelData.head !== undefined
            readonly property bool on: !!modelData.scope && side.mirror.people.scope === modelData.scope
            readonly property bool off: modelData.book?.hidden === true
            readonly property string trouble: head && modelData.account && ["error", "password", "offline"].includes(modelData.account.state) ? modelData.account.state : ""
            function choose() { modelData.act ? side.app.twins() : side.app.go(modelData.scope); }
            function menu(at) {
                const point = row.mapToItem(null, at?.x ?? 30, at?.y ?? row.height);
                head ? modelData.account && side.app.accountMenu(modelData.account, point) : modelData.book ? side.app.bookMenu(modelData.book, point) : 0;
            }
            width: list.width
            height: Theme.px(head ? 34 : 32)
            activeFocusOnTab: !head
            Accessible.role: head ? Accessible.StaticText : Accessible.Button
            Accessible.name: head ? modelData.head : modelData.name
            Accessible.selected: on
            Accessible.onPressAction: if (!head) choose()
            Keys.onSpacePressed: choose()
            Keys.onReturnPressed: choose()
            Keys.onMenuPressed: menu()
            Keys.onDownPressed: nextItemInFocusChain(true).forceActiveFocus()
            Keys.onUpPressed: nextItemInFocusChain(false).forceActiveFocus()
            Rectangle { visible: !row.head; anchors { fill: parent; topMargin: 1; bottomMargin: 1 } radius: 10; color: row.on ? Qt.alpha(Theme.accent, Theme.dark ? 0.26 : 0.18) : over.containsMouse ? Theme.hover : "transparent"; border.width: row.activeFocus ? 2 : 0; border.color: Theme.accent }
            Text { visible: row.head; anchors { left: parent.left; leftMargin: 10; right: state.left; bottom: parent.bottom; bottomMargin: 6 } elide: Text.ElideRight; text: row.modelData.head ?? ""; textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: Theme.px(11); font.weight: Font.DemiBold }
            Glyph { visible: !row.head; x: 9; anchors.verticalCenter: parent.verticalCenter; size: Theme.px(17); name: row.off ? "visibility-off" : row.modelData.glyph ?? ""; color: row.on ? Theme.accent : Theme.dim }
            Text { visible: !row.head; anchors { left: parent.left; leftMargin: 18 + Theme.px(17); right: state.left; rightMargin: 4; verticalCenter: parent.verticalCenter } elide: Text.ElideRight; text: row.modelData.name ?? ""; textFormat: Text.PlainText; color: row.off ? Theme.dim : Theme.text; font.pixelSize: Theme.px(13) }
            MouseArea { id: over; anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.LeftButton | Qt.RightButton; onClicked: mouse => mouse.button === Qt.RightButton ? row.menu(mouse) : row.head ? 0 : row.choose() }
            Row {
                id: state
                anchors { right: parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter; verticalCenterOffset: row.head ? 4 : 0 }
                Glyph { visible: row.modelData.book?.readOnly === true || row.modelData.book?.state === "gone"; anchors.verticalCenter: parent.verticalCenter; size: Theme.px(13); name: row.modelData.book?.state === "gone" ? "cloud-off" : "lock"; color: Theme.faint }
                GlyphButton {
                    visible: row.head && !!row.modelData.account
                    size: Theme.px(15)
                    glyph: row.trouble === "offline" ? "cloud-off" : row.trouble ? "sync-problem" : "sync"
                    spinning: row.modelData.account?.state === "syncing"
                    tint: row.trouble && row.trouble !== "offline" ? Theme.warning : Theme.dim
                    label: row.modelData.account?.problem || (row.modelData.account?.last ? qsTr("Synchronized: %1").arg(side.mirror.moment(row.modelData.account.last)) : qsTr("Synchronize"))
                    onClicked: row.trouble === "password" ? side.app.password(row.modelData.account) : side.mirror.act("SyncNow")
                }
                Text { visible: !dots.visible && (row.modelData.count ?? 0) > 0; anchors.verticalCenter: parent.verticalCenter; rightPadding: 6; text: row.modelData.count ?? ""; color: Theme.dim; font.pixelSize: Theme.px(11); font.features: ({ "tnum": 1 }) }
                GlyphButton { id: dots; property bool hovered: false; visible: (over.containsMouse || hovered || row.activeFocus) && !!(row.modelData.account || row.modelData.book); activeFocusOnTab: false; HoverHandler { onHoveredChanged: dots.hovered = hovered } size: Theme.px(16); glyph: "more-horiz"; label: qsTr("More"); onClicked: row.menu({ x: row.width - 20, y: row.height }) }
            }
        }
    }
    Thumb { list: list }
    PillButton { anchors { left: parent.left; bottom: parent.bottom } implicitHeight: Theme.px(30); glyph: "add"; text: qsTr("Account"); onClicked: side.app.addMenu(mapToItem(null, 0, -Theme.px(160))) }
}
