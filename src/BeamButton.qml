import QtQuick
import QtQuick.Controls
// The Omarchy 4.6 shell button: borderless at rest, alpha state fills that fade,
// and a small press scale. `highlighted` is the one solid primary action in a
// region; `bordered` keeps a quiet outline for secondary actions that sit alone;
// `danger` turns a checked button red (Blackout).
Button {
    id: control
    property bool bordered: false
    property bool danger: false
    readonly property color fg: theme.colors.foreground
    readonly property color solid: danger && checked ? theme.colors.red : theme.accent
    readonly property bool filled: (highlighted && !checkable) || (checkable && checked && (danger || highlighted))
    readonly property int motion: theme.animations ? 1 : 0
    font.family: "monospace"
    font.pixelSize: theme.fontSize
    implicitHeight: Math.max(28, Math.round(theme.fontSize * 2.33))
    // Rounded up with a pixel of slack: fractional glyph advances otherwise elide the last letter.
    implicitWidth: Math.max(implicitHeight, Math.ceil(contentItem.implicitWidth) + 2 + leftPadding + rightPadding)
    padding: 6; leftPadding: Math.round(theme.fontSize * .83); rightPadding: leftPadding
    topInset: 0; bottomInset: 0; leftInset: 0; rightInset: 0
    scale: down ? .97 : 1
    Behavior on scale { NumberAnimation { duration: 160 * control.motion; easing.type: Easing.Bezier; easing.bezierCurve: [.23, 1, .32, 1, 1, 1] } }
    contentItem: Text {
        text: control.text; font: control.font; textFormat: Text.PlainText
        // Light themes carry a deep red that takes white; dark themes a pale one that takes the ground.
        color: control.filled ? (control.danger && control.checked ? (theme.light ? "white" : theme.colors.background) : theme.accentForeground) : control.fg
        opacity: control.enabled ? 1 : .4
        horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        Behavior on color { ColorAnimation { duration: 120 * control.motion } }
    }
    background: Rectangle {
        radius: Math.min(4, theme.radius)
        color: control.filled ? Qt.alpha(control.solid, !control.enabled ? .35 : control.down ? .82 : control.hovered ? .9 : 1)
             : Qt.alpha(control.fg, control.down ? .22 : control.hovered || control.visualFocus ? .08
                 : control.checked ? .18 : control.bordered ? .04 : 0)
        border.width: control.visualFocus ? 2 : (control.bordered || control.hovered) && !control.filled ? 1 : 0
        border.color: control.visualFocus ? theme.accent : Qt.alpha(control.fg, control.hovered ? .25 : control.enabled ? .4 : .16)
        Behavior on color { ColorAnimation { duration: 120 * control.motion } }
    }
}
