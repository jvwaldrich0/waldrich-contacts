// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// The picture of a contact, or the first letters.
Item {
    id: face
    property var person: ({}) // {id, name, photo}
    property int size: Theme.px(36)
    readonly property string name: person?.name ?? ""
    readonly property string letters: {
        const words = name.split(/\s+/).map(word => word.replace(/^[^0-9A-Za-z\u00aa-\uffff]+/, "")).filter(word => word), first = word => [...word][0] ?? "";
        return (words.length > 1 && words[0] < "\u0530" /* with capitals */ ? first(words[0]) + first(words[words.length - 1]) : first(words[0] ?? "")).toUpperCase();
    }
    readonly property var colors: ["#3b82f6", "#10a37f", "#e5484d", "#d97706", "#8b5cf6", "#db2777", "#0d9488", "#78716c"]
    readonly property color tint: colors[[...name].reduce((sum, c) => (sum * 31 + c.codePointAt(0)) % 9973, 7) % colors.length]
    implicitWidth: size
    implicitHeight: size
    Rectangle {
        anchors.fill: parent
        visible: picture.status !== Image.Ready
        radius: width / 2
        color: Qt.alpha(face.tint, Theme.dark ? 0.32 : 0.2)
        Text { visible: face.letters !== ""; anchors.centerIn: parent; text: face.letters; textFormat: Text.PlainText; color: Theme.dark ? Qt.lighter(face.tint, 1.5) : Qt.darker(face.tint, 1.35); font.pixelSize: Math.round(face.size * 0.38); font.weight: Font.DemiBold }
        Glyph { visible: face.letters === ""; anchors.centerIn: parent; size: face.size * 0.55; name: "person"; color: Theme.dim }
    }
    Image {
        id: picture
        anchors.fill: parent
        sourceSize: Qt.size(Math.ceil(face.size * Screen.devicePixelRatio), Math.ceil(face.size * Screen.devicePixelRatio))
        source: face.person?.photo ? "image://photo/" + (face.person.id ?? 0) + "/" + face.person.photo : ""
        asynchronous: true
    }
}
