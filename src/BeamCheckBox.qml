import QtQuick
import QtQuick.Controls
// A checkable option drawn as the shell's toggle switch: the knob slides and the
// track takes the accent when on. Square unless Hyprland rounds windows.
CheckBox {
    id: control
    readonly property int motion: theme.animations ? 1 : 0
    readonly property bool rounded: theme.radius > 0
    font.family: "monospace"; font.pixelSize: theme.fontSize
    // A long label takes a second line instead of losing its end.
    implicitHeight: Math.max(28, contentItem.implicitHeight); padding: 0; spacing: 8
    indicator: Rectangle {
        id: track
        x: control.mirrored ? control.width - width : 0
        width: 38; height: 20; y: (control.height - height) / 2
        radius: control.rounded ? height / 2 : 0
        color: control.checked ? theme.accent : Qt.alpha(theme.colors.foreground, control.hovered ? .26 : .18)
        opacity: control.enabled ? 1 : .45
        border.width: control.visualFocus ? 2 : 0; border.color: Qt.alpha(theme.colors.foreground, .6)
        Behavior on color { ColorAnimation { duration: 120 * control.motion } }
        Rectangle {
            width: 14; height: 14; y: 3
            radius: control.rounded ? 7 : 0
            x: control.checked !== control.mirrored ? track.width - width - 3 : 3
            color: control.checked ? theme.accentForeground : theme.colors.background
            Behavior on x { NumberAnimation { duration: 120 * control.motion; easing.type: Easing.OutCubic } }
        }
    }
    contentItem: Text {
        text: control.text; font: control.font
        leftPadding: control.mirrored ? 0 : 46; rightPadding: control.mirrored ? 46 : 0
        color: theme.colors.foreground; opacity: control.enabled ? 1 : .45
        verticalAlignment: Text.AlignVCenter; wrapMode: Text.WordWrap
    }
}
