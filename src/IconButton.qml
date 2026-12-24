import QtQuick
import QtQuick.Controls
// Vector action in the shell's icon-button shape. `filled` makes the large round
// primary transport button (foreground disc, background glyph); `highlighted`
// tints the glyph with the accent.
ToolButton {
    id: control
    property string symbol
    property string label
    property bool filled: false
    property bool accentFill: false
    property int size: 28
    readonly property int motion: theme.animations ? 1 : 0
    icon.source: "qrc:/icons/" + symbol + ".svg"
    readonly property int glyph: filled || accentFill ? 18 : 16
    icon.width: glyph; icon.height: glyph
    icon.color: accentFill ? theme.accentForeground : filled ? theme.colors.background
              : Qt.alpha(highlighted ? theme.accent : theme.colors.foreground, enabled ? 1 : .35)
    implicitWidth: size; implicitHeight: size
    padding: (size - glyph) / 2
    Accessible.name: label
    // The only arrow that points somewhere on screen: from Cue to Output, which trade places when mirrored.
    Binding { target: control.contentItem; property: "rotation"; value: control.symbol === "take" && control.mirrored ? 180 : 0 }
    ToolTip.visible: hovered && label.length > 0; ToolTip.text: label; ToolTip.delay: 400
    scale: down ? (filled || accentFill ? .92 : .97) : 1
    Behavior on scale { NumberAnimation { duration: 160 * control.motion; easing.type: Easing.Bezier; easing.bezierCurve: [.23, 1, .32, 1, 1, 1] } }
    background: Rectangle {
        radius: control.filled || control.accentFill ? width / 2 : Math.min(4, theme.radius)
        color: control.accentFill ? Qt.alpha(theme.accent, !control.enabled ? .3 : control.hovered ? .88 : 1)
             : control.filled ? Qt.alpha(theme.colors.foreground, !control.enabled ? .3 : control.hovered ? .85 : 1)
             : Qt.alpha(theme.colors.foreground, control.down ? .22 : control.hovered || control.visualFocus ? .08 : 0)
        border.width: control.visualFocus ? 2 : 0; border.color: theme.accent
        Behavior on color { ColorAnimation { duration: 120 * control.motion } }
    }
}
