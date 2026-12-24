// SPDX-License-Identifier: GPL-3.0-or-later
pragma Singleton
import QtQuick

// What numbers, addresses and what happened are called.
QtObject {
    property var mirror // set by the window

    function kind(name) {
        return ({ mobile: qsTr("Mobile"), home: qsTr("Home"), work: qsTr("Work"), main: qsTr("Main"), fax: qsTr("Fax"), pager: qsTr("Pager"), school: qsTr("School"), other: qsTr("Other") })[name] ?? "";
    }
    function pairs(list) { const out = {}; for (const [key, value] of list) out[key] = value; return out; } // Object.fromEntries, which QML doesn't have
    function of(row, usual) { return row.label || kind(row.kind) || usual; } // what a number or an address is for
    function address(row) { // as it goes on an envelope
        const city = [row.code, row.city].filter(t => t).join(" ");
        return [row.street, row.extra, row.box, [city, row.region].filter(t => t).join(", "), row.country].filter(t => t).join("\n");
    }
    function work(person) { return [person.title, person.department, person.company].filter(t => t && t !== person.name).join("  ·  "); }
    function birthday(day) { // "turns 40 in 12 days"
        const left = mirror.until(day), age = mirror.turns(day);
        if (left < 0)
            return "";
        if (left === 0)
            return age ? qsTr("%n year(s) today", "", age) : qsTr("today");
        const when = left === 1 ? qsTr("tomorrow") : qsTr("in %n day(s)", "", left);
        return age ? qsTr("%1: %n year(s)", "", age).arg(when) : when;
    }
    function lines(names) { // of a vCard that a server doesn't keep
        const known = { "NICKNAME": qsTr("nickname"), "PHOTO": qsTr("picture"), "IMPP": qsTr("chats"), "CATEGORIES": qsTr("labels"), "BDAY": qsTr("birthday"), "NOTE": qsTr("notes"), "URL": qsTr("links"), "ADR": qsTr("addresses"), "TEL": qsTr("phones"), "EMAIL": qsTr("e-mails"), "ORG": qsTr("company"), "TITLE": qsTr("job"), "ROLE": qsTr("role"), "X-ABDATE": qsTr("anniversary"), "ANNIVERSARY": qsTr("anniversary"), "X-ANNIVERSARY": qsTr("anniversary") };
        return names.map(name => known[name] ?? name).join(", ");
    }
    function name(text) { return "“" + (text || qsTr("Without a name")) + "”"; }
    function notice(one) {
        return ({ recovered: one.day ? qsTr("The file with your contacts was damaged. This is the copy of %1: see if everything is there.").arg(mirror.write(one.day)) : qsTr("The file with your contacts was damaged. Its second copy is in use, and nothing should be missing."),
            lost: qsTr("The file with your contacts was damaged, and there was no copy yet. It is still in the folder of Vitro Contacts."),
            back: qsTr("%1 was deleted here, but changed on the server after that. It is back.").arg(name(one.title)),
            kept: qsTr("%1 was deleted on the server, but changed here. It was kept, and goes back to the server.").arg(name(one.title)),
            refused: qsTr("The server didn't accept %1. %2").arg(name(one.title)).arg(one.problem ?? ""),
            revoke: qsTr("The Google account left this computer, but Google couldn't be told. You can take the permission back yourself, at myaccount.google.com/connections."),
            folder: qsTr("The address book %1 isn't on the server any more. What it had was kept here.").arg(name(one.name)) })[one.kind] ?? "";
    }
}
