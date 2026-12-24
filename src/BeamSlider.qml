import QtQuick
import QtQuick.Controls
// The shell's panel slider: a rounded track whose fill glides to new values and a
// circular knob that grows under the pointer. `accent` colours the fill for the
// live timeline; dragging follows the pointer without easing.
Slider {
    id: control
    property bool accent: false
    readonly property int motion: theme.animations ? 1 : 0
    readonly property bool hot: hovered || pressed || visualFocus
    implicitHeight: 24; leftPadding: 7; rightPadding: 7
    background: Rectangle {
        x: control.leftPadding; y: (control.height - height) / 2
        width: control.availableWidth; height: 4; radius: 2
        color: Qt.alpha(theme.colors.foreground, .16)
        Rectangle {
            id: fill
            // Fill grows from the start edge, which is the right edge when mirrored.
            // Whole pixels: a clock that moves less than one has nothing to redraw.
            width: Math.round(control.position * parent.width); x: control.mirrored ? parent.width - width : 0
            height: parent.height; radius: 2
            color: !control.enabled ? Qt.alpha(theme.colors.foreground, .25) : control.accent ? theme.accent : Qt.alpha(theme.colors.foreground, .8)
            // Jumps glide; a clock's own small steps would keep the window animating forever.
            Behavior on width { id: glide; enabled: !control.pressed && Math.abs(glide.targetValue - fill.width) > 4; NumberAnimation { duration: 140 * control.motion; easing.type: Easing.OutCubic } }
        }
    }
    handle: Rectangle {
        id: knob
        x: Math.round(control.leftPadding + control.visualPosition * (control.availableWidth - width))
        y: (control.height - height) / 2; width: 14; height: 14; radius: 7
        visible: control.enabled
        color: theme.colors.foreground
        border.width: control.visualFocus ? 2 : 0; border.color: theme.accent
        scale: control.hot ? 1.15 : 1
        Behavior on x { id: slide; enabled: !control.pressed && Math.abs(slide.targetValue - knob.x) > 4; NumberAnimation { duration: 140 * control.motion; easing.type: Easing.OutCubic } }
        Behavior on scale { NumberAnimation { duration: 110 * control.motion; easing.type: Easing.OutCubic } }
    }
}
