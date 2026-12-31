// SPDX-License-Identifier: GPL-3.0-or-later
import QtCore
import QtQuick
import QtQuick.Window

Window {
    id: window
    required property var mirror // Mirror
    readonly property var state: mirror.state
    readonly property bool filled: visibility === Window.Maximized || visibility === Window.FullScreen
    readonly property bool compact: width < Theme.px(760) // one thing at a time, and the side comes over it
    readonly property int sideWidth: compact ? 0 : Theme.px(212)
    readonly property bool sheetOpen: [form, merging, repeated, account, google, conflict, preferences, files, question, picker, drawer].some(s => s.open)
    property bool looking: false // in a narrow window: the contact and not the list
    property double current: 0 // id
    property var person: null // everything of it, see Service::Contact
    readonly property string scopeName: {
        const scope = mirror.people.scope;
        return scope === "days" ? qsTr("Birthdays") : scope.startsWith("label:") ? scope.slice(6) : scope.startsWith("book:") ? whereIs(scope.slice(5)) : qsTr("Contacts");
    }
    // what the person should know or decide, one after the other
    readonly property var troubles: {
        const out = [], act = (method, args) => () => mirror.act(method, args);
        for (const one of (state.books ?? []).filter(b => b.doubt?.gone))
            out.push({ text: qsTr("The server suddenly has %1 fewer contacts in %2, of %3. Nothing was removed here. Were they really deleted?").arg(one.doubt.gone).arg(Say.name(one.name)).arg(one.doubt.all), actions: [{ name: qsTr("Keep them"), act: act("Answer", [one.id, false]) }, { name: qsTr("Remove them here too"), danger: true, act: act("Answer", [one.id, true]) }] });
        for (const one of state.conflicts ?? [])
            out.push({ text: qsTr("%1 was changed here and on the server.").arg(Say.name(one.name)), actions: [{ name: qsTr("Compare"), act: () => conflict.show(one) }] });
        for (const one of (state.accounts ?? []).filter(a => a.state === "password"))
            out.push({ text: one.name + ": " + (one.problem || qsTr("The server doesn't accept this name and password.")), actions: [{ name: one.kind === "google" ? qsTr("Sign in again") : qsTr("Type the password"), act: () => password(one) }] });
        for (const one of (state.accounts ?? []).filter(a => a.page))
            out.push({ text: one.name + ": " + one.problem, actions: [{ name: qsTr("Open its page"), act: () => mirror.visit(one.page) }, { name: qsTr("Try again"), act: act("SyncNow", []) }] });
        for (const one of state.refused ?? [])
            out.push({ text: qsTr("The server didn't accept %1. %2").arg(Say.name(one.name)).arg(one.problem), actions: [{ name: qsTr("Try again"), act: act("Retry", [one.id]) }] });
        for (const one of (state.notices ?? []).filter(n => n.kind !== "refused" || !(state.refused ?? []).length))
            out.push({ text: Say.notice(one), actions: [], close: act("ClearNotice", [one.id]) });
        return out;
    }

    flags: Qt.Window | Qt.FramelessWindowHint
    color: "transparent"
    title: (person?.name ? person.name + " — " : "") + "Contacts"
    width: 1040
    height: 700
    minimumWidth: Math.max(340, Theme.px(340))
    minimumHeight: Math.max(480, Math.min(Theme.px(480), Screen.desktopAvailableHeight * 0.9))
    visible: true

    function come(id, file) {
        visibility === Window.Minimized ? showNormal() : show();
        raise();
        requestActivate();
        if (file)
            files.drop(file);
        else if (id)
            look(id);
    }
    // ---- The contact that is shown
    onCurrentChanged: read()
    function read() {
        const id = current;
        if (!id)
            return void (person = null);
        mirror.act("Contact", [id], full => {
            if (id !== current)
                return;
            person = full.id ? full : null;
            if (!full.id) {
                current = 0;
                looking = false;
            }
        });
    }
    function look(id) {
        if (!id)
            return;
        current = id;
        looking = true;
    }
    function chosen() { return mirror.people.picked.length ? mirror.people.picked : current ? [current] : []; }
    function whereIs(id) { // of an address book, with the account when it has one
        const book = (state.books ?? []).find(b => b.id === id), owner = (state.accounts ?? []).find(a => a.id === book?.account);
        return !book ? "" : owner ? owner.name + (owner.name === book.name ? "" : " / " + book.name) : book.name;
    }
    function rest() { looking && compact ? detail.forceActiveFocus() : pane.list.forceActiveFocus(); }
    function go(scope) { drawer.open = false; pane.clear(); mirror.people.scope = scope; looking = false; rest(); }
    function toast(text, glyph, action, run) { note.show(text, glyph, action, run); }
    function menu(all, at) { picker.show(all, -1, i => all[i].act(), at); }
    function ask(title, text, answers, glyph) { question.ask(title, text, answers, glyph); }
    function copy(text) { mirror.copy(text); toast(qsTr("Copied: %1").arg(text.split("\n")[0]), "content-copy"); }
    function copyOf(person) { const one = person?.phones?.[0] ?? person?.emails?.[0]; if (one) copy(one.value); }
    function writeTo(person) { mirror.visit("mailto:" + encodeURIComponent(person.emails[0].value).replace("%40", "@")); }

    property string lastUndo
    function undoable(text, token, glyph) {
        lastUndo = token;
        toast(text, glyph, qsTr("Undo"), undo);
    }
    function undo() {
        const token = lastUndo;
        lastUndo = "";
        if (token)
            takeBack(token);
    }
    function takeBack(token, force) {
        mirror.act("Undo", [token, force === true], out => out.changed
            ? ask(qsTr("Changed after that"), qsTr("%1 was changed after that. Undoing brings back how it was before, without that change.").arg(Say.name(out.changed)), [{ name: qsTr("Undo all the same"), glyph: "history", danger: true, act: () => takeBack(token, true) }], "warning")
            : toast(qsTr("Undone")));
    }

    // ---- Contacts
    function create() {
        if (!(state.books ?? []).some(b => !b.readOnly && b.state !== "gone"))
            return toast(qsTr("There is no address book that can be changed."), "error");
        form.show(null);
    }
    function edit() {
        if (person?.readOnly)
            return toast(qsTr("This contact can't be changed."), "lock");
        if (person)
            form.show(person);
    }
    function remove(ids) {
        if (!ids.length)
            return;
        const go = () => mirror.send("Remove", ids, [], out => { mirror.people.pickNone(); looking = false; rest(); undoable(ids.length > 1 ? qsTr("Deleted: %n contact(s)", "", ids.length) : qsTr("Deleted"), out.undo, "delete"); });
        ids.length > 1 ? ask(qsTr("Delete %n contact(s)?", "", ids.length), qsTr("They are deleted on their servers too. You can undo it."), [{ name: qsTr("Delete them"), glyph: "delete", danger: true, act: go }], "delete") : go();
    }
    function merge(ids, then) { merging.show(ids, then); }
    function twins() { drawer.open = false; repeated.show(); }
    function personMenu(one, at) {
        const other = () => mirror.act("Contact", [one.id], full => { if (full.id) { current = full.id; person = full; edit(); } });
        menu([{ name: qsTr("Edit"), glyph: "edit", act: other }, { name: qsTr("Choose"), glyph: "check", act: () => { looking = false; mirror.people.pick(mirror.people.rowOf(one.id)); toast(qsTr("Now choose the others in the list"), "check"); } }, { name: qsTr("Export"), glyph: "upload", act: () => saveFile("", [one.id]) }, { name: qsTr("Delete"), glyph: "delete", danger: true, line: true, act: () => remove([one.id]) }], at);
    }

    // ---- Address books and accounts
    function password(one) { one.kind === "google" ? google.show(one) : account.show("password", one); }
    function compare(id) { const one = (state.conflicts ?? []).find(c => c.id === id); if (one) conflict.show(one); }
    function saveFile(book, ids) { files.save(book, ids); }
    function loadFile(book) { files.load(book); }
    function addMenu(at) {
        menu([{ name: qsTr("Google contacts"), glyph: "contacts", act: () => google.show(null) }, { name: qsTr("Account of a server"), glyph: "cloud", act: () => account.show("dav") }, { name: qsTr("Import a file"), glyph: "download", line: true, act: () => loadFile("") }], at);
    }
    function bookMenu(one, at) {
        const gone = one.state === "gone";
        menu([{ name: one.hidden ? qsTr("Show in the list") : qsTr("Hide from the list"), glyph: one.hidden ? "visibility" : "visibility-off", act: () => mirror.tell("SaveBook", { id: one.id, hidden: !one.hidden }) }, { name: qsTr("Import a file"), glyph: "download", off: one.readOnly || gone, act: () => loadFile(one.id) }, { name: qsTr("Export"), glyph: "upload", act: () => saveFile(one.id, []) },
            ...(gone ? [{ name: qsTr("Delete"), glyph: "delete", danger: true, line: true, act: () => ask(qsTr("Delete %1").arg(Say.name(one.name)), one.contacts ? qsTr("It has %n contact(s). A copy of everything is made before.", "", one.contacts) : "", [{ name: qsTr("Delete it"), glyph: "delete", danger: true, act: () => mirror.act("RemoveBook", [one.id]) }], "delete") }] : [])], at);
    }
    function accountMenu(one, at) {
        menu([{ name: qsTr("Synchronize now"), glyph: "sync", act: () => mirror.act("SyncNow") }, { name: one.kind === "google" ? qsTr("Sign in again") : qsTr("Change the password"), glyph: "key", act: () => password(one) }, { name: qsTr("Take away"), glyph: "delete", danger: true, line: true, act: () => dropAccount(one) }], at);
    }
    function dropAccount(one) {
        ask(qsTr("Take %1 away").arg(Say.name(one.name)), (one.unsent ? qsTr("%n change(s) didn't get to the server yet, and would be lost.", "", one.unsent) + " " : "") + (one.kind === "google" ? qsTr("Its contacts leave this computer, and the permission is given back to Google. In your account there nothing changes. Other programs with the same client ID, like Waldrich Calendar, have to sign in again.") : qsTr("Its contacts and its password leave this computer. On the server nothing changes.")), [{ name: qsTr("Take it away"), glyph: "delete", danger: true, act: () => mirror.act("RemoveAccount", [one.id]) }], one.unsent ? "warning" : "delete");
    }

    Component.onCompleted: { Say.mirror = mirror; rest(); }
    Connections { target: window.mirror; function onFailed(text) { window.toast(text, "error"); } function onListed() { window.read(); } }
    Frame { id: frame; window: window; radius: 12 }

    component Key: Shortcut { enabled: !window.sheetOpen }
    Shortcut { sequences: [StandardKey.Quit, StandardKey.Close]; onActivated: window.close() }
    Key { sequences: [StandardKey.New]; onActivated: window.create() }
    Key { sequences: ["F2", "Ctrl+E"]; onActivated: window.edit() }
    Key { sequence: "Ctrl+,"; onActivated: preferences.open = true }
    Key { sequences: [StandardKey.Find]; onActivated: { window.looking = false; pane.search.forceActiveFocus(); } }
    Key { sequences: [StandardKey.Undo]; onActivated: window.undo() }
    Key { sequence: "Ctrl+I"; onActivated: window.loadFile("") }
    Key { sequence: "Ctrl+Shift+E"; onActivated: window.saveFile("", window.mirror.people.picked) }
    Key { sequence: "Ctrl+D"; onActivated: window.twins() }
    Key { sequence: "Ctrl+M"; onActivated: if (window.mirror.people.picked.length > 1) window.merge(window.mirror.people.picked) }
    Key { sequence: "Ctrl+Shift+C"; onActivated: if (window.person?.emails?.length) window.copy(window.person.emails[0].value) }
    Key { sequence: "Ctrl+1"; onActivated: window.go("all") }
    Key { sequence: "Ctrl+2"; onActivated: window.go("days") }
    Key { sequences: [StandardKey.Refresh]; onActivated: window.mirror.act("SyncNow") }

    Rectangle {
        anchors.fill: parent
        radius: window.filled ? 0 : 12
        color: Theme.glass(frame.blur)
        border.width: window.filled ? 0 : 1
        border.color: Theme.dark ? Qt.rgba(1, 1, 1, 0.13) : Qt.rgba(0, 0, 0, 0.1)
    }
    Rectangle {
        visible: !window.compact
        anchors { left: parent.left; top: parent.top; bottom: parent.bottom; margins: window.filled ? 0 : 1 }
        width: window.sideWidth - 1
        topLeftRadius: window.filled ? 0 : 11
        bottomLeftRadius: topLeftRadius
        color: Theme.side()
        Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Theme.line }
    }
    MouseArea { // any empty spot moves the window
        anchors.fill: parent
        property point from
        onPressed: mouse => { from = Qt.point(mouse.x, mouse.y); window.rest(); }
        onPositionChanged: mouse => {
            if (pressed && Math.hypot(mouse.x - from.x, mouse.y - from.y) > 5)
                window.startSystemMove();
        }
        onDoubleClicked: mouse => {
            if (mouse.y < 48)
                window.filled ? window.showNormal() : window.showMaximized();
        }
    }
    Loader { // beside
        active: !window.compact
        enabled: !window.sheetOpen // or Tab would leave the sheet
        anchors { left: parent.left; leftMargin: 10; top: parent.top; topMargin: 36 + Theme.px(14); bottom: parent.bottom; bottomMargin: 12 }
        width: window.sideWidth - 20
        sourceComponent: Side { app: window }
    }

    Item {
        id: main
        enabled: !window.sheetOpen
        anchors { fill: parent; leftMargin: window.sideWidth + (window.compact ? 10 : 14); rightMargin: window.compact ? 10 : 12; topMargin: 12; bottomMargin: 12 }
        readonly property bool one: window.compact && window.looking
        GlyphButton { id: back; visible: main.one; x: 72; y: 1; glyph: "arrow-back"; size: Theme.px(19); label: qsTr("Back"); onClicked: { window.looking = false; window.rest(); } }
        Text { x: window.compact ? (main.one ? 78 + Theme.px(28) : 78) : 4; width: parent.width - x - tools.width - 8; height: Theme.px(30); elide: Text.ElideRight; verticalAlignment: Text.AlignVCenter; text: main.one ? window.person?.name ?? "" : window.scopeName; textFormat: Text.PlainText; color: Theme.text; font.pixelSize: Theme.px(window.compact ? 14 : 17); font.weight: Font.DemiBold }
        Row {
            id: tools
            anchors.right: parent.right
            y: 1
            spacing: 2
            GlyphButton { visible: window.compact && !main.one; glyph: "contacts"; label: qsTr("Address books"); onClicked: drawer.open = true }
            GlyphButton { visible: !window.compact; glyph: "settings"; label: qsTr("Preferences"); onClicked: preferences.open = true }
            GlyphButton { visible: !main.one; glyph: "add"; size: Theme.px(21); tint: Theme.accent; label: qsTr("New contact"); onClicked: window.create() }
        }
        Rectangle { // what has to be known or decided
            id: bar
            readonly property var one: window.troubles[0] ?? null
            property var last: ({ text: "", actions: [] })
            onOneChanged: if (one) last = one
            y: 10 + Theme.px(30)
            width: parent.width
            height: one ? inside.height + 16 : 0
            Behavior on height { NumberAnimation { duration: Theme.calm; easing.type: Easing.OutCubic } }
            clip: true
            radius: 12
            color: Qt.alpha(Theme.warning, 0.14)
            border.width: one ? 1 : 0
            border.color: Qt.alpha(Theme.warning, 0.35)
            Accessible.role: Accessible.AlertMessage
            Accessible.name: last.text
            Glyph { x: 12; y: 10; size: Theme.px(18); name: "warning"; color: Theme.warning }
            Flow {
                id: inside
                x: 22 + Theme.px(18)
                y: 8
                width: parent.width - x - 12 - Theme.px(28)
                spacing: 8
                Text { width: Math.min(implicitWidth, inside.width); height: Math.max(implicitHeight, Theme.px(24)); verticalAlignment: Text.AlignVCenter; wrapMode: Text.Wrap; lineHeight: 1.12; text: bar.last.text + (window.troubles.length > 1 ? " " + qsTr("(and %n more)", "", window.troubles.length - 1) : ""); textFormat: Text.PlainText; color: Theme.text; font.pixelSize: Theme.px(12) }
                Repeater { model: bar.last.actions; PillButton { required property var modelData; implicitHeight: Theme.px(24); danger: modelData.danger === true; text: modelData.name; onClicked: modelData.act() } }
            }
            GlyphButton { visible: !!bar.last.close; anchors { right: parent.right; rightMargin: 6 } y: 5; glyph: "close"; label: qsTr("I saw it"); onClicked: bar.last.close() }
        }
        Item {
            id: holder
            anchors { fill: parent; topMargin: bar.y + bar.height + (bar.height > 0 ? 10 : 0) }
            clip: window.compact
            readonly property real over: window.compact ? shift : 0 // in a narrow window the contact comes over the list
            property real shift: main.one ? 1 : 0
            Behavior on shift { NumberAnimation { duration: Theme.slow; easing.type: Easing.OutCubic } }
            PersonList {
                id: pane
                app: window
                width: window.compact ? parent.width : Math.min(Theme.px(330), Math.round(parent.width * 0.4))
                height: parent.height
                x: -60 * holder.over
                opacity: 1 - holder.over
                visible: opacity > 0
                enabled: !main.one
            }
            Rectangle { visible: !window.compact; x: pane.width + 7; width: 1; height: parent.height; color: Theme.line }
            Detail {
                id: detail
                app: window
                x: window.compact ? parent.width * (1 - holder.over) : pane.width + 16
                width: window.compact ? parent.width : parent.width - x
                height: parent.height
                visible: !window.compact || holder.over > 0
                enabled: !window.compact || main.one
                Keys.onEscapePressed: { window.looking = false; window.rest(); }
            }
        }
    }
    WindowButtons { x: 18; y: 2.5 + Theme.px(15); window: window }
    DropArea { // a file of contacts
        anchors.fill: parent
        enabled: !window.sheetOpen
        keys: ["text/uri-list"]
        onDropped: drop => { if (drop.urls.length) files.drop(window.mirror.local(drop.urls[0])); }
        Rectangle { anchors { fill: parent; margins: 6 } visible: parent.containsDrag; radius: 10; color: Qt.alpha(Theme.accent, 0.12); border { width: 2; color: Theme.accent } }
    }

    Item { // the side over a narrow window
        id: drawer
        property bool open: false
        property real shown: open ? 1 : 0
        Behavior on shown { NumberAnimation { duration: Theme.calm; easing.type: Easing.OutCubic } }
        anchors.fill: parent
        visible: shown > 0
        z: 5
        onOpenChanged: open ? drawer.forceActiveFocus() : window.rest()
        Keys.onEscapePressed: open = false
        Connections { target: window; function onCompactChanged() { drawer.open = false; } }
        MouseArea { anchors.fill: parent; hoverEnabled: true; onClicked: drawer.open = false; onWheel: {} }
        Rectangle { anchors.fill: parent; radius: window.filled ? 0 : 12; color: Theme.dark ? Qt.rgba(0, 0, 0, 0.5) : Qt.rgba(0, 0, 0, 0.24); opacity: drawer.shown }
        Rectangle {
            x: parent.width - width * drawer.shown - 8
            y: 8
            width: Math.min(parent.width - 16, Theme.px(252))
            height: parent.height - 16
            radius: 16
            opacity: drawer.shown
            color: Theme.sheet
            border.color: Theme.line
            MouseArea { anchors.fill: parent }
            Loader { active: drawer.visible; anchors { fill: parent; margins: 12 } sourceComponent: Side { app: window } }
            GlyphButton { anchors { right: parent.right; bottom: parent.bottom; margins: 12 } glyph: "settings"; above: true; label: qsTr("Preferences"); onClicked: { drawer.open = false; preferences.open = true; } }
        }
    }
    Toast { id: note; z: 60; lift: 24 }
    ContactSheet { id: form; app: window; z: 10 }
    MergeSheet { id: merging; app: window; z: 10 }
    TwinsSheet { id: repeated; app: window; z: 10 }
    AccountSheet { id: account; app: window; z: 10 }
    GoogleSheet { id: google; app: window; z: 10 }
    ConflictSheet { id: conflict; app: window; z: 10 }
    PreferencesSheet { id: preferences; app: window; z: 10 }
    ImportSheet { id: files; app: window; z: 10 }
    AskSheet { id: question; app: window }
    Picker { id: picker; onClosed: if (!drawer.open && !form.open) window.rest() }

    Repeater { // the edges resize the window
        model: window.filled ? [] : [Qt.TopEdge, Qt.BottomEdge, Qt.LeftEdge, Qt.RightEdge, Qt.TopEdge | Qt.LeftEdge, Qt.TopEdge | Qt.RightEdge, Qt.BottomEdge | Qt.LeftEdge, Qt.BottomEdge | Qt.RightEdge]
        MouseArea {
            required property int modelData
            readonly property bool atLeft: modelData & Qt.LeftEdge
            readonly property bool atRight: modelData & Qt.RightEdge
            readonly property bool atTop: modelData & Qt.TopEdge
            readonly property bool atBottom: modelData & Qt.BottomEdge
            readonly property bool corner: (atLeft || atRight) && (atTop || atBottom)
            readonly property int thick: corner ? 10 : 5
            x: atRight ? window.width - thick : atLeft ? 0 : 10
            y: atBottom ? window.height - thick : atTop ? 0 : 10
            width: atLeft || atRight ? thick : window.width - 20
            height: atTop || atBottom ? thick : window.height - 20
            cursorShape: !corner ? (atLeft || atRight ? Qt.SizeHorCursor : Qt.SizeVerCursor) : atLeft === atTop ? Qt.SizeFDiagCursor : Qt.SizeBDiagCursor
            onPressed: window.startSystemResize(modelData)
        }
    }
}
