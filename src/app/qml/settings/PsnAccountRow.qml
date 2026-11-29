import QtQuick
import QtQuick.Layouts
import MFPlay

// One PSN account signed in on this PC: its name, ID and sign-in state, and
// the button that forgets it.
RowLayout {
    id: row

    required property string name
    required property string detail
    required property bool signedIn

    signal forgetRequested

    spacing: Theme.space3

    Icon {
        Layout.alignment: Qt.AlignVCenter
        name: row.signedIn ? "user-check" : "user-x"
        size: 18
        color: row.signedIn ? Theme.ready : Theme.offline
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 2

        AppText {
            Layout.fillWidth: true
            text: row.name
            textStyle: "labelLarge"
            elide: Text.ElideRight
        }

        AppText {
            Layout.fillWidth: true
            text: row.detail
            textStyle: "bodyMedium"
            color: Theme.textMuted
            wrapMode: Text.WordWrap
        }
    }

    ActionButton {
        Layout.alignment: Qt.AlignVCenter
        variant: "danger"
        iconName: "trash"
        text: "Esquecer"
        Accessible.name: `Esquecer ${row.name}`
        onClicked: row.forgetRequested()
    }
}
