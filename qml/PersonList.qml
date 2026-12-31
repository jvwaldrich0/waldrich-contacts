// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// The contacts, and the search above them.
Item {
    id: pane
    required property var app
    readonly property var people: app.mirror.people
    readonly property alias list: list
    readonly property alias search: search.input
    readonly property bool picking: people.picked.length > 0
    property int anchor: 0
    function find(text) { search.text = text ?? ""; search.input.forceActiveFocus(); search.input.deselect(); search.input.cursorPosition = search.text.length; app.mirror.search(search.text); }
    function clear() { search.text = ""; app.mirror.search(""); }
    function step(by) {
        const to = Math.max(0, Math.min(list.count - 1, (list.currentIndex < 0 ? (by > 0 ? -1 : list.count) : list.currentIndex) + by));
        if (list.count)
            app.current = people.idAt(to);
    }
    function reveal() { // where the chosen one is now
        list.currentIndex = people.rowOf(app.current);
        if (list.currentIndex >= 0)
            list.positionViewAtIndex(list.currentIndex, ListView.Contain);
    }
    Connections { target: pane.app; function onCurrentChanged() { pane.reveal(); } }
    Connections { target: pane.people; function onChanged() { list.currentIndex = pane.people.rowOf(pane.app.current); } function onScopeChanged() { list.positionViewAtBeginning(); } }

    TextBox {
        id: search
        width: parent.width
        implicitHeight: Theme.px(34)
        hint: qsTr("Search")
        room: Theme.px(22)
        onEdited: { pane.app.mirror.search(text); list.positionViewAtBeginning(); }
        input.Keys.onDownPressed: { pane.step(1); list.forceActiveFocus(); }
        input.Keys.onEscapePressed: { pane.clear(); list.forceActiveFocus(); }
        onAccepted: { if (list.count) { pane.app.look(pane.people.idAt(Math.max(0, list.currentIndex))); if (!pane.app.compact) list.forceActiveFocus(); } }
        GlyphButton { anchors { right: parent.right; rightMargin: 3; verticalCenter: parent.verticalCenter } size: Theme.px(15); glyph: search.text ? "close" : "search"; label: search.text ? qsTr("Clear") : qsTr("Search"); activeFocusOnTab: false; onClicked: search.text ? pane.clear() : search.input.forceActiveFocus() }
    }
    ListView {
        id: list
        anchors { fill: parent; topMargin: search.height + 8; bottomMargin: bar.shown ? bar.height + 8 : 0 }
        acceptedButtons: Qt.NoButton
        clip: true
        reuseItems: true
        boundsBehavior: Flickable.StopAtBounds
        currentIndex: -1
        activeFocusOnTab: true
        highlightFollowsCurrentItem: false
        model: pane.people
        section.property: "letter"
        section.delegate: Item {
            required property string section
            width: list.width
            height: section ? Theme.px(26) : 0
            Text { visible: parent.section !== ""; x: 10; anchors.bottom: parent.bottom; anchors.bottomMargin: 4; text: parent.section; textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: Theme.px(11); font.weight: Font.DemiBold }
        }
        Accessible.role: Accessible.List
        Accessible.name: qsTr("Contacts")
        Keys.onUpPressed: pane.step(-1)
        Keys.onDownPressed: pane.step(1)
        Keys.onReturnPressed: pane.app.look(pane.app.current)
        Keys.onEnterPressed: pane.app.look(pane.app.current)
        Keys.onDeletePressed: pane.app.remove(pane.app.chosen())
        Keys.onMenuPressed: if (currentItem) currentItem.menu({ x: 40, y: 40 })
        Keys.onEscapePressed: { pane.people.pickNone(); pane.clear(); }
        Keys.onPressed: event => {
            const page = Math.max(1, Math.floor(height / Theme.px(54)) - 1);
            if (event.key === Qt.Key_PageDown || event.key === Qt.Key_PageUp)
                pane.step(event.key === Qt.Key_PageDown ? page : -page);
            else if (event.key === Qt.Key_Home || event.key === Qt.Key_End)
                pane.step(event.key === Qt.Key_End ? count : -count);
            else if (event.key === Qt.Key_Space)
                pane.people.pick(currentIndex);
            else if (event.matches(StandardKey.Copy))
                pane.app.copyOf(pane.app.person);
            else if (event.matches(StandardKey.SelectAll))
                pane.people.pickTo(0, count - 1);
            else if (event.text && !(event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier)) && event.text >= " " && event.key !== Qt.Key_Delete)
                pane.find(event.text); // typing is searching
            else
                return;
            event.accepted = true;
        }
        delegate: Item {
            id: row
            required property int index
            required property double person
            required property string name
            required property string note
            required property string photo
            required property bool picked
            readonly property bool on: ListView.isCurrentItem
            width: list.width - 8
            height: Theme.px(54)
            Accessible.role: Accessible.ListItem
            Accessible.name: name + (note ? ", " + note : "")
            Accessible.selected: on
            Accessible.onPressAction: pane.app.look(person)
            function menu(at) { pane.app.current = person; pane.app.personMenu({ id: person, name: name }, mapToItem(null, at.x, at.y)); }
            Rectangle {
                anchors { fill: parent; topMargin: 1; bottomMargin: 1 }
                radius: 11
                color: row.picked || row.on ? Qt.alpha(Theme.accent, Theme.dark ? 0.26 : 0.18) : over.containsMouse ? Theme.hover : "transparent"
                border.width: row.on && list.activeFocus ? 1.5 : 0
                border.color: Theme.accent
            }
            Face { id: face; x: 8; anchors.verticalCenter: parent.verticalCenter; size: Theme.px(36); person: ({ id: row.person, name: row.name, photo: row.photo }) }
            Rectangle { // chosen to do something with more than one
                visible: row.picked || (pane.picking && over.containsMouse)
                anchors { right: face.right; bottom: face.bottom; margins: -3 }
                width: Theme.px(17)
                height: Theme.px(17)
                radius: height / 2
                color: row.picked ? Theme.accent : Theme.popup
                border.color: Theme.line
                Glyph { visible: row.picked; anchors.centerIn: parent; size: Theme.px(13); name: "check"; color: Theme.accentText }
            }
            Column {
                x: 18 + Theme.px(36)
                width: parent.width - x - 6
                anchors.verticalCenter: parent.verticalCenter
                spacing: 1
                Text { width: parent.width; elide: Text.ElideRight; text: row.name; textFormat: Text.PlainText; color: Theme.text; font.pixelSize: Theme.px(14) }
                Text { visible: text !== ""; width: parent.width; elide: Text.ElideRight; text: row.note; textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: Theme.px(11) }
            }
            MouseArea {
                id: over
                anchors.fill: parent
                hoverEnabled: true
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onClicked: mouse => {
                    list.forceActiveFocus();
                    if (mouse.button === Qt.RightButton)
                        return row.menu(mouse);
                    if (mouse.modifiers & Qt.ShiftModifier)
                        return pane.people.pickTo(pane.anchor, row.index);
                    pane.anchor = row.index;
                    if (mouse.modifiers & Qt.ControlModifier || pane.picking)
                        pane.people.pick(row.index);
                    else
                        pane.app.look(row.person);
                }
                onPressAndHold: { list.forceActiveFocus(); pane.anchor = row.index; pane.people.pick(row.index); }
            }
        }
    }
    Thumb { list: list }
    Empty {
        readonly property bool none: !pane.people.all && !search.text
        shown: pane.app.mirror.ready && !list.count
        glyph: none ? "contacts" : "search"
        text: none ? qsTr("Your contacts stay on this computer. Write the first one, bring a file, or connect an account.") : search.text ? qsTr("Nobody found") : pane.people.scope === "days" ? qsTr("No birthdays yet") : qsTr("Nobody here")
        action: none ? qsTr("New contact") : ""
        onAct: pane.app.create()
    }
    Rectangle {
        id: bar
        property bool shown: pane.picking
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: Theme.px(44)
        radius: 14
        visible: shown
        color: Theme.popup
        border.color: Theme.line
        Text { anchors { left: parent.left; leftMargin: 14; right: does.left; verticalCenter: parent.verticalCenter } elide: Text.ElideRight; text: qsTr("%n chosen", "", pane.people.picked.length); color: Theme.text; font.pixelSize: Theme.px(12) }
        Row {
            id: does
            anchors { right: parent.right; rightMargin: 6; verticalCenter: parent.verticalCenter }
            GlyphButton { above: true; visible: pane.people.picked.length > 1; glyph: "merge"; label: qsTr("Merge"); onClicked: pane.app.merge(pane.people.picked) }
            GlyphButton { above: true; glyph: "upload"; label: qsTr("Export"); onClicked: pane.app.saveFile("", pane.people.picked) }
            GlyphButton { above: true; glyph: "delete"; tint: Theme.danger; label: qsTr("Delete"); onClicked: pane.app.remove(pane.people.picked) }
            GlyphButton { above: true; glyph: "close"; label: qsTr("Choose none"); onClicked: pane.people.pickNone() }
        }
    }
}
