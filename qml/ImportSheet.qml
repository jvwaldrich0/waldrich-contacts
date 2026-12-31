// SPDX-License-Identifier: GPL-3.0-or-later
import QtCore
import QtQuick
import QtQuick.Dialogs

// Contacts to a file, and from one.
Sheet {
    id: sheet
    required property var app
    property string path
    property string book
    property var inside: ({}) // see Service::Look
    property bool busy: false
    readonly property url documents: StandardPaths.writableLocation(StandardPaths.DocumentsLocation)
    readonly property var books: (app.state.books ?? []).filter(b => !b.readOnly && b.state !== "gone")
    glyph: "download"
    dismissable: !busy
    title: qsTr("Import")
    subtitle: path.split("/").pop()
    onAccepted: bring(false)
    onDismissed: app.rest()

    function save(book, ids) {
        const name = (app.state.books ?? []).find(b => b.id === book)?.name.replace(/[\/\\:*?"<>|\x00-\x1f]/g, "") || qsTr("contacts");
        out.active = true;
        out.item.book = book;
        out.item.ids = ids ?? [];
        out.item.selectedFile = documents + "/" + encodeURIComponent(name + "-" + app.mirror.today) + ".vcf";
        out.item.open();
    }
    function load(book) { usual(book); from.active = true; from.item.open(); }
    function drop(path) { usual(""); look(path); }
    function usual(book) { sheet.book = book || app.state.settings?.book || ""; }
    function look(path) {
        sheet.path = path;
        busy = true;
        app.mirror.act("Look", [path, book], found => {
            busy = false;
            if (found.problem)
                return app.toast(found.problem, "error");
            inside = found;
            open = true;
        });
    }
    function bring(update) {
        if (busy)
            return;
        busy = true;
        app.mirror.act("Import", [path, book, update], out => {
            busy = open = false;
            app.rest();
            if (out.problem)
                return app.toast(out.problem, "error");
            const said = [qsTr("%n added", "", out.added), out.updated ? qsTr("%n updated", "", out.updated) : "", out.kept ? qsTr("%n already here", "", out.kept) : "", out.bad ? qsTr("%n not understood", "", out.bad) : ""].filter(t => t).join(", ");
            out.undo ? app.undoable(said, out.undo) : app.toast(said);
        });
    }
    Connections { target: sheet.app.mirror; function onFailed() { sheet.busy = false; } }
    Loader { // made when it is needed: the dialog of KDE takes a while
        id: out
        active: false
        sourceComponent: FileDialog { property string book; property var ids: []; currentFolder: sheet.documents; title: qsTr("Export"); fileMode: FileDialog.SaveFile; defaultSuffix: "vcf"; nameFilters: [qsTr("Contacts (*.vcf)")]; onAccepted: sheet.app.mirror.act("Export", [sheet.app.mirror.local(selectedFile), book, JSON.stringify(ids)], count => sheet.app.toast(qsTr("Exported: %n contact(s)", "", +count))) }
    }
    Loader {
        id: from
        active: false
        sourceComponent: FileDialog { currentFolder: sheet.documents; title: qsTr("Import"); nameFilters: [qsTr("Contacts (*.vcf *.vcard)"), qsTr("All files (*)")]; onAccepted: sheet.look(sheet.app.mirror.local(selectedFile)) }
    }
    component Words: Text { width: parent.width; wrapMode: Text.Wrap; lineHeight: 1.12; textFormat: Text.PlainText; color: Theme.text; font.pixelSize: Theme.px(13) }
    Words { text: [qsTr("%n new contact(s)", "", sheet.inside.fresh ?? 0), sheet.inside.same ? qsTr("%n already here", "", sheet.inside.same) : "", sheet.inside.changed ? qsTr("%n here in another version", "", sheet.inside.changed) : ""].filter(t => t).join(", ") + "." }
    Text { text: qsTr("To the address book"); color: Theme.dim; font.pixelSize: Theme.px(12) }
    Flow {
        width: parent.width
        spacing: 6
        Repeater {
            model: sheet.books
            Chip { required property var modelData; enabled: !sheet.busy; glyph: "contacts"; text: sheet.app.whereIs(modelData.id); tint: Theme.accent; set: sheet.book === modelData.id; onClicked: { sheet.book = modelData.id; sheet.look(sheet.path); } }
        }
    }
    buttons: [
        PillButton { primary: true; enabled: !sheet.busy && (sheet.inside.fresh ?? 0) > 0; text: sheet.busy ? qsTr("Working…") : qsTr("Bring the new ones"); onClicked: sheet.bring(false) },
        PillButton { visible: (sheet.inside.changed ?? 0) > 0; enabled: !sheet.busy; text: qsTr("Also update the others"); onClicked: sheet.bring(true) },
        PillButton { enabled: !sheet.busy; text: qsTr("Cancel"); onClicked: sheet.dismiss() }
    ]
}
