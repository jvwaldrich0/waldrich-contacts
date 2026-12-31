// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// A contact that was changed on both sides, one beside the other.
Sheet {
    id: sheet
    required property var app
    property var conflict: ({ mine: {}, theirs: {} })
    glyph: "merge"
    light: true
    cardWidth: Theme.px(560)
    title: qsTr("Changed here and on the server")
    onDismissed: app.rest()
    function show(conflict) { sheet.conflict = conflict; open = true; }
    function choose(how) { open = false; app.rest(); app.mirror.act("Resolve", [conflict.id, how], () => app.toast(how === "both" ? qsTr("Both were kept") : qsTr("Saved"))); }
    component Version: Rectangle {
        id: version
        property string name
        property var person: ({})
        property var other: ({})
        // every fact on a line, so that what differs stands out
        function facts(p) {
            const rows = list => (list ?? []).map(one => one.value ?? Say.address(one).replace(/\n/g, ", "));
            return [p.name, p.nick, Say.work(p), ...rows(p.phones), ...rows(p.emails), ...rows(p.addresses), ...rows(p.links), ...rows(p.chats), p.birthday ? Say.mirror.write(p.birthday) : "", p.anniversary ? Say.mirror.write(p.anniversary) : "", (p.labels ?? []).join(", "), p.notes, p.photo ? qsTr("Picture") + " " + p.photo.slice(0, 4) : "", ...(p.others ?? []).map(one => one.name + ": " + one.text)].filter(t => t);
        }
        readonly property var theirs: facts(other)
        width: (parent.width - 10 * (parent.columns - 1)) / parent.columns
        height: inside.height + 24
        radius: 14
        color: Theme.row
        border.color: Theme.edge
        Column {
            id: inside
            x: 14
            y: 12
            width: parent.width - 28
            spacing: 5
            Text { text: version.name; color: Theme.dim; font.pixelSize: Theme.px(11); font.weight: Font.DemiBold }
            Repeater {
                model: version.facts(version.person)
                Text {
                    required property string modelData
                    readonly property bool same: version.theirs.includes(modelData)
                    width: parent.width
                    wrapMode: Text.Wrap
                    maximumLineCount: 6
                    elide: Text.ElideRight
                    text: modelData
                    textFormat: Text.PlainText
                    color: same ? Theme.dim : Theme.text
                    font.pixelSize: Theme.px(13)
                    font.weight: same ? Font.Normal : Font.DemiBold
                }
            }
        }
    }
    Grid {
        width: parent.width
        columns: width < Theme.px(420) ? 1 : 2
        spacing: 10
        Version { name: qsTr("Here"); person: sheet.conflict.mine ?? {}; other: sheet.conflict.theirs ?? {} }
        Version { name: qsTr("On the server"); person: sheet.conflict.theirs ?? {}; other: sheet.conflict.mine ?? {} }
    }
    buttons: [
        PillButton { primary: true; text: qsTr("Keep both"); onClicked: sheet.choose("both") },
        PillButton { text: qsTr("The one of the server"); onClicked: sheet.choose("theirs") },
        PillButton { text: qsTr("The one of here"); onClicked: sheet.choose("mine") }
    ]
}
