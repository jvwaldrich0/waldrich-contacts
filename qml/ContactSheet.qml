// SPDX-License-Identifier: GPL-3.0-or-later
import QtCore
import QtQuick
import QtQuick.Dialogs

// A new contact, or another version of one.
Sheet {
    id: sheet
    required property var app
    property var was: ({}) // as Service::Contact gives it
    property string book
    property var labels: []
    property var picture: undefined // base64 of a new one, "" to take it away
    property int turn: 0 // so that the new picture is seen
    property bool more: false
    property bool busy: false
    readonly property var books: (app.state.books ?? []).filter(b => !b.readOnly && b.state !== "gone")
    readonly property bool dirty: open && Object.keys(changes()).length > 0
    glyph: was.id ? "edit" : "person"
    title: was.id ? qsTr("Edit contact") : qsTr("New contact")
    cardWidth: Theme.px(520)
    first: firstName.input
    onAccepted: save(false)
    onDismissed: app.rest()
    function dismiss() { // of the sheet too, but nothing that was written goes without a question
        if (busy)
            return;
        const leave = () => { open = false; app.rest(); };
        Object.keys(changes()).length ? app.ask(qsTr("Leave without saving?"), "", [{ name: qsTr("Go on writing"), glyph: "edit", act: () => firstName.input.forceActiveFocus() }, { name: qsTr("Throw the changes away"), glyph: "delete", danger: true, act: leave }], "warning") : leave();
    }
    readonly property var texts: ({ first: firstName, last: lastName, prefix: prefix, middle: middle, suffix: suffix, nick: nick, company: company, department: department, title: job, role: role })
    readonly property var lists: ({ phones: phones, emails: emails, addresses: addresses, links: links, chats: chats })
    function show(person, start) {
        was = person ?? {};
        busy = false;
        picture = undefined;
        book = was.book ?? ((app.state.books ?? []).find(b => "book:" + b.id === app.mirror.people.scope && books.some(one => one.id === b.id))?.id ?? app.state.settings?.book ?? "");
        labels = was.labels ?? (app.mirror.people.scope.startsWith("label:") ? [app.mirror.people.scope.slice(6)] : []);
        for (const key in texts)
            texts[key].text = was[key] ?? start?.[key] ?? "";
        for (const key in lists)
            lists[key].load(was[key]);
        birthday.text = was.birthday ? app.mirror.typed(was.birthday) : "";
        anniversary.text = was.anniversary ? app.mirror.typed(was.anniversary) : "";
        notes.text = was.notes ?? "";
        label.text = "";
        more = !!(was.prefix || was.middle || was.suffix || was.nick || was.department || was.role);
        open = true;
        if (!was.id) {
            phones.append(null);
            emails.append(null);
        }
    }
    function day(box, before) { return box.text.trim() === (before ? app.mirror.typed(before) : "") ? before ?? "" : box.text.trim() ? app.mirror.readDay(box.text) || null : ""; } // null: it isn't one
    function changes() {
        const out = {}, put = (key, now) => { if (now !== (was[key] ?? "")) out[key] = now; };
        for (const key in texts)
            put(key, texts[key].text.trim());
        put("notes", notes.text.trim());
        put("birthday", day(birthday, was.birthday));
        put("anniversary", day(anniversary, was.anniversary));
        for (const key in lists) {
            const all = lists[key].changes();
            if (all.length)
                out[key] = all;
        }
        if (JSON.stringify(labels) !== JSON.stringify(was.labels ?? []) && (was.id || labels.length))
            out.labels = labels;
        if (picture !== undefined)
            out.picture = picture;
        if (was.id && book !== was.book)
            out.book = book;
        return out;
    }
    function save(force) {
        if (busy)
            return;
        addLabel();
        const fields = changes();
        if (fields.birthday === null || fields.anniversary === null) {
            (fields.birthday === null ? birthday : anniversary).input.forceActiveFocus();
            return app.toast(qsTr("This isn't a day. Like this: %1").arg(app.mirror.example()), "error");
        }
        if (!Object.keys(fields).length) {
            open = false;
            return app.rest();
        }
        if (was.id) {
            fields.id = was.id;
            if (!force) // what the person saw, so that a change from another device isn't written over
                fields.was = Say.pairs(Object.keys(fields).filter(key => (key in texts || ["notes", "birthday", "anniversary", "labels"].includes(key)) && key in was).map(key => [key, was[key]]));
        } else {
            fields.book = book;
        }
        busy = true;
        app.mirror.tell("Save", fields, out => {
            busy = false;
            if (out.clash)
                return app.ask(qsTr("Changed in the meantime"), qsTr("This contact changed while you wrote, by a synchronization or another window."), [{ name: qsTr("Save mine over it"), glyph: "check", act: () => save(true) }, { name: qsTr("Go on writing"), glyph: "edit", act: () => {} }], "warning");
            open = false;
            app.rest();
            app.current = out.id;
            if (out.undo)
                app.undoable(was.id ? qsTr("Saved") : qsTr("Created"), out.undo);
        });
    }
    function addLabel() {
        const name = label.text.trim();
        if (name && !labels.includes(name))
            labels = [...labels, name];
        label.text = "";
    }
    Connections { target: sheet.app.mirror; function onFailed() { sheet.busy = false; } }
    Loader {
        id: from
        active: false
        sourceComponent: FileDialog {
            currentFolder: StandardPaths.writableLocation(StandardPaths.PicturesLocation)
            title: qsTr("Choose a picture")
            nameFilters: [qsTr("Pictures (*.jpg *.jpeg *.png *.webp *.gif *.bmp *.avif *.heic *.jxl *.tif *.tiff)"), qsTr("All files (*)")]
            onAccepted: sheet.app.mirror.picture(selectedFile, data => { if (!data) return sheet.app.toast(qsTr("This file isn't a picture that can be opened."), "error"); sheet.picture = data; ++sheet.turn; })
        }
    }
    component Head: Text { width: parent.width; topPadding: 6; color: Theme.dim; font.pixelSize: Theme.px(12); font.weight: Font.DemiBold }

    Item {
        width: parent.width
        height: Theme.px(72)
        Face { id: face; size: Theme.px(68); person: ({ id: sheet.picture ? 0 : sheet.was.id, name: [firstName.text, lastName.text].join(" ").trim() || company.text, photo: sheet.picture ? "new" + sheet.turn : sheet.picture === "" ? "" : sheet.was.photo }) }
        Flow {
            anchors { left: face.right; leftMargin: 14; right: parent.right; verticalCenter: parent.verticalCenter }
            spacing: 6
            PillButton { implicitHeight: Theme.px(30); glyph: "photo-camera"; text: qsTr("Picture…"); onClicked: { from.active = true; from.item.open(); } }
            PillButton { visible: !!sheet.picture || (sheet.picture === undefined && !!sheet.was.photo); implicitHeight: Theme.px(30); text: qsTr("Without"); onClicked: sheet.picture = sheet.was.photo ? "" : undefined }
        }
    }
    TextBox { id: firstName; width: parent.width; label: qsTr("First name") }
    TextBox { id: lastName; width: parent.width; label: qsTr("Last name") }
    TextBox { id: middle; visible: sheet.more; width: parent.width; label: qsTr("Middle name") }
    TextBox { id: prefix; visible: sheet.more; width: parent.width; label: qsTr("Before the name"); hint: qsTr("Dr.") }
    TextBox { id: suffix; visible: sheet.more; width: parent.width; label: qsTr("After the name"); hint: qsTr("Jr.") }
    TextBox { id: nick; visible: sheet.more; width: parent.width; label: qsTr("Nickname") }
    TextBox { id: company; width: parent.width; label: qsTr("Company") }
    TextBox { id: department; visible: sheet.more; width: parent.width; label: qsTr("Department") }
    TextBox { id: job; width: parent.width; label: qsTr("Job") }
    TextBox { id: role; visible: sheet.more; width: parent.width; label: qsTr("Role") }
    PillButton { visible: !sheet.more; implicitHeight: Theme.px(28); glyph: "keyboard-arrow-down"; text: qsTr("More of the name"); onClicked: { sheet.more = true; middle.input.forceActiveFocus(); } }
    Several { id: phones; app: sheet.app; width: parent.width; title: qsTr("Phone"); glyph: "call"; hint: qsTr("Number"); kinds: ["mobile", "home", "work", "main", "fax", "pager", "school", "other"] }
    Several { id: emails; app: sheet.app; width: parent.width; title: qsTr("E-mail"); glyph: "mail"; hint: qsTr("Address"); kinds: ["home", "work", "school", "other"] }
    Several { id: addresses; app: sheet.app; width: parent.width; title: qsTr("Address"); glyph: "location-on"; address: true; kinds: ["home", "work", "school", "other"] }
    Several { id: links; app: sheet.app; width: parent.width; title: qsTr("Link"); glyph: "link"; hint: "https://…"; kinds: ["home", "work", "other"] }
    Several { id: chats; app: sheet.app; width: parent.width; title: qsTr("Chat"); glyph: "sms"; hint: "xmpp:name@example.org"; kinds: ["home", "work", "other"] }
    TextBox { id: birthday; width: parent.width; label: qsTr("Birthday"); hint: sheet.app.mirror.example() }
    TextBox { id: anniversary; width: parent.width; label: qsTr("Anniversary"); hint: sheet.app.mirror.example() }
    Head { text: qsTr("Labels") }
    Flow {
        width: parent.width
        spacing: 6
        Repeater {
            model: [...new Set([...sheet.app.mirror.people.labels.map(one => one.name), ...sheet.labels])]
            Chip { required property string modelData; glyph: "label"; text: modelData; tint: Theme.accent; set: sheet.labels.includes(modelData); onClicked: sheet.labels = set ? sheet.labels.filter(one => one !== modelData) : [...sheet.labels, modelData] }
        }
        TextBox { id: label; width: Theme.px(150); implicitHeight: Theme.px(28); hint: qsTr("New label"); onAccepted: sheet.addLabel() }
    }
    Head { text: qsTr("Notes") }
    TextArea { id: notes; width: parent.width; radius: 14; least: 64; most: 200; enterSends: false }
    Head { visible: sheet.books.length > 1; text: qsTr("Address book") }
    Flow {
        visible: sheet.books.length > 1
        width: parent.width
        spacing: 6
        Repeater { model: sheet.books; Chip { required property var modelData; glyph: "contacts"; text: sheet.app.whereIs(modelData.id); tint: Theme.accent; set: sheet.book === modelData.id; onClicked: sheet.book = modelData.id } }
    }
    buttons: [
        PillButton { primary: true; enabled: !sheet.busy; text: qsTr("Save"); onClicked: sheet.save(false) },
        PillButton { enabled: !sheet.busy; text: qsTr("Cancel"); onClicked: sheet.dismiss() }
    ]
}
