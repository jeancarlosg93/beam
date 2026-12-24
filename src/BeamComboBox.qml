import QtQuick
import QtQuick.Controls
import QtQuick.Shapes
// Shell dropdown. Bordered field by default; `quiet` drops the outline at rest for
// header routing. The list opens as a shell popup card: accent border, fading in
// from 97% scale.
ComboBox {
    id: control
    property bool quiet: false
    readonly property int motion: theme.animations ? 1 : 0
    implicitHeight: Math.max(28, Math.round(theme.fontSize * 2.33))
    font.family: "monospace"; font.pixelSize: theme.fontSize
    leftPadding: mirrored ? 28 : 10; rightPadding: mirrored ? 10 : 28; topPadding: 0; bottomPadding: 0
    contentItem: Text {
        text: control.displayText; textFormat: Text.PlainText; font: control.font; color: theme.colors.foreground
        opacity: control.enabled ? 1 : .45
        horizontalAlignment: Text.AlignLeft; verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight
    }
    indicator: Shape {
        x: control.mirrored ? 8 : control.width - 22; y: (control.height - 14) / 2; width: 14; height: 14
        opacity: control.enabled ? 1 : .4
        rotation: control.popup.opened ? 180 : 0
        Behavior on rotation { NumberAnimation { duration: 160 * control.motion; easing.type: Easing.Bezier; easing.bezierCurve: [.23, 1, .32, 1, 1, 1] } }
        ShapePath {
            strokeColor: theme.colors.foreground; strokeWidth: 1.3; fillColor: "transparent"
            capStyle: ShapePath.RoundCap; joinStyle: ShapePath.RoundJoin
            startX: 3; startY: 5
            PathLine { x: 7; y: 9 }
            PathLine { x: 11; y: 5 }
        }
    }
    background: Rectangle {
        radius: Math.min(4, theme.radius)
        color: Qt.alpha(theme.colors.foreground, control.pressed ? .22 : control.hovered || control.visualFocus ? .08 : control.quiet ? 0 : .04)
        border.width: control.visualFocus ? 2 : control.quiet && !control.hovered ? 0 : 1
        border.color: control.visualFocus ? theme.accent : Qt.alpha(theme.colors.foreground, control.hovered ? .25 : .4)
        Behavior on color { ColorAnimation { duration: 120 * control.motion } }
    }
    delegate: ItemDelegate {
        id: option
        required property var modelData
        required property int index
        width: ListView.view ? ListView.view.width : control.width; height: Math.max(28, Math.round(theme.fontSize * 2.33))
        highlighted: control.highlightedIndex === index
        contentItem: Text {
            text: option.modelData; textFormat: Text.PlainText; font: control.font; elide: Text.ElideRight; horizontalAlignment: Text.AlignLeft; verticalAlignment: Text.AlignVCenter
            color: option.index === control.currentIndex ? theme.accent : theme.colors.foreground
        }
        background: Rectangle {
            color: Qt.alpha(theme.colors.foreground, option.highlighted ? .18 : option.hovered ? .08 : 0)
            Behavior on color { ColorAnimation { duration: 60 * control.motion } }
        }
    }
    popup: Popup {
        y: control.height + 4; width: Math.max(control.width, 180); padding: 2
        implicitHeight: Math.min(contentItem.implicitHeight + 4, 260)
        transformOrigin: Item.Top
        // The window's Escape closes an open list before it stops anything.
        onAboutToShow: control.ApplicationWindow.window.openMenu = control
        onClosed: { const window = control.ApplicationWindow.window; if (window && window.openMenu === control) window.openMenu = null }
        enter: Transition { ParallelAnimation {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 180 * control.motion; easing.type: Easing.Bezier; easing.bezierCurve: [.23, 1, .32, 1, 1, 1] }
            NumberAnimation { property: "scale"; from: .97; to: 1; duration: 180 * control.motion; easing.type: Easing.Bezier; easing.bezierCurve: [.23, 1, .32, 1, 1, 1] } } }
        exit: Transition { ParallelAnimation {
            NumberAnimation { property: "opacity"; to: 0; duration: 120 * control.motion; easing.type: Easing.Bezier; easing.bezierCurve: [.23, 1, .32, 1, 1, 1] }
            NumberAnimation { property: "scale"; to: .97; duration: 120 * control.motion } } }
        contentItem: ListView {
            clip: true; implicitHeight: contentHeight
            LayoutMirroring.enabled: control.mirrored; LayoutMirroring.childrenInherit: true
            model: control.popup.visible ? control.delegateModel : null
            currentIndex: control.highlightedIndex
            ScrollIndicator.vertical: ScrollIndicator {}
        }
        background: Rectangle { color: theme.colors.background; border.color: theme.accent; border.width: 2; radius: Math.min(4, theme.radius) }
    }
}
