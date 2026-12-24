import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Beam 1.0
// One monitor: a section label with its own tools, then a black 16:9 well that
// plays the picture in real time or, without one, a slate that says one thing at a time.
// The slate crossfades when its message changes; Blackout closes an iris over
// the picture. Media wells stay black/white in every theme for screen confidence.
ColumnLayout {
    id: monitor
    property string label
    property string detail
    property bool live: false
    property bool blackout: false
    // A still for standby; `view` is the moving picture.
    property string source
    property alias view: view
    readonly property bool hasPicture: view.hasFrame || (frame.status === Image.Ready && source.length > 0)
    property string slateTitle
    property string slateDetail
    property string badge
    property real progress: -1
    property real wellHeight: 140
    property alias tools: toolRow.data
    readonly property alias well: well
    readonly property int motion: theme.animations ? 1 : 0
    readonly property var easeOut: [.23, 1, .32, 1, 1, 1]
    spacing: 6

    RowLayout {
        Layout.fillWidth: true; Layout.preferredHeight: 28; spacing: 6
        Rectangle {
            // On-air tally: lit while the audience sees this monitor's picture.
            visible: monitor.live || monitor.blackout
            implicitWidth: 8; implicitHeight: 8; radius: 4
            color: monitor.blackout ? theme.colors.red : theme.accent
            // Breathes in small steps: an animation would redraw the whole window at the
            // display's full rate for as long as a video plays.
            property int step: 0
            opacity: .675 + .325 * Math.cos(step * Math.PI / 9)
            Timer {
                running: monitor.live && !monitor.blackout && theme.animations
                interval: 100; repeat: true
                onTriggered: parent.step = (parent.step + 1) % 18
                onRunningChanged: parent.step = 0
            }
        }
        Label {
            text: translator.upper(monitor.label); Accessible.name: monitor.label
            font.pixelSize: Math.max(11, Math.round(theme.fontSize * .92)); font.letterSpacing: translator.joined ? 0 : 1.2
            font.weight: Font.DemiBold
            color: monitor.blackout ? theme.colors.red : monitor.live ? theme.accent : theme.colors.light_foreground
            Behavior on color { ColorAnimation { duration: 240 * monitor.motion } }
        }
        Label {
            Layout.fillWidth: true; text: monitor.detail; horizontalAlignment: Text.AlignLeft; textFormat: Text.PlainText; elide: Text.ElideRight
            font.pixelSize: Math.max(11, Math.round(theme.fontSize * .92)); color: theme.colors.light_foreground
        }
        RowLayout { id: toolRow; spacing: 4 }
    }

    Item {
        Layout.fillWidth: true; Layout.preferredHeight: monitor.wellHeight
        Rectangle {
            // Accent frame while on air, drawn just outside the picture.
            anchors.fill: well; anchors.margins: -3
            color: "transparent"; radius: Math.min(4, theme.radius) + 3
            border.width: 2; border.color: monitor.blackout ? theme.colors.red : theme.accent
            opacity: monitor.live || monitor.blackout ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: 240 * monitor.motion; easing.type: Easing.Bezier; easing.bezierCurve: monitor.easeOut } }
            Behavior on border.color { ColorAnimation { duration: 160 * monitor.motion } }
        }
        Rectangle {
            id: well
            // Keeps a true 16:9 picture; when height is scarce the well narrows and centres.
            anchors.top: parent.top; anchors.bottom: parent.bottom; anchors.horizontalCenter: parent.horizontalCenter
            width: Math.min(parent.width, Math.round(parent.height * 16 / 9))
            color: "black"; clip: true
            radius: Math.min(4, theme.radius)
            Image {
                id: frame
                anchors.fill: parent; fillMode: Image.PreserveAspectFit; cache: false
                asynchronous: true; sourceSize: Qt.size(640, 360)
                source: monitor.source
                opacity: status === Image.Ready ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: 180 * monitor.motion } }
            }
            MpvView { id: view; anchors.fill: parent }
            Column {
                id: slate
                anchors.centerIn: parent; width: parent.width - 32; spacing: 4
                // Waits a moment when a picture is on its way, so changing items
                // cuts straight from one to the next instead of flashing text.
                property bool waited: true
                readonly property bool loading: view.source.length > 0 && !view.failed && !view.hasFrame
                onLoadingChanged: { waited = !loading; if (loading) patience.restart(); else patience.stop() }
                Timer { id: patience; interval: 400; onTriggered: slate.waited = true }
                visible: !monitor.hasPicture && waited
                Label {
                    id: slateTitle; objectName: "slateTitle"
                    width: parent.width; horizontalAlignment: Text.AlignHCenter; elide: Text.ElideRight
                    // A state may be long in some languages; with a badge and a detail around it there is one line.
                    wrapMode: monitor.badge.length && monitor.slateDetail.length ? Text.NoWrap : Text.WordWrap; maximumLineCount: 2
                    textFormat: Text.PlainText
                    text: monitor.slateTitle; color: monitor.blackout ? "#ff5c6c" : "white"
                    font.pixelSize: theme.fontSize + 2; font.weight: Font.DemiBold
                    font.letterSpacing: monitor.blackout && !translator.joined ? 2 : 0
                    Behavior on text {
                        SequentialAnimation {
                            NumberAnimation { target: slate; property: "opacity"; to: 0; duration: 90 * monitor.motion }
                            PropertyAction {}
                            NumberAnimation { target: slate; property: "opacity"; to: 1; duration: 200 * monitor.motion; easing.type: Easing.Bezier; easing.bezierCurve: monitor.easeOut }
                        }
                    }
                }
                Label {
                    width: parent.width; horizontalAlignment: Text.AlignHCenter
                    visible: text.length > 0 && well.height > 90
                    wrapMode: Text.WordWrap; maximumLineCount: 2; elide: Text.ElideRight
                    text: monitor.slateDetail; textFormat: Text.PlainText; color: Qt.rgba(1, 1, 1, .72)
                    font.pixelSize: Math.max(11, Math.round(theme.fontSize * .92))
                }
            }
            Rectangle {
                // Blackout iris: a black disc that grows from the centre over the picture.
                anchors.centerIn: parent
                readonly property real full: Math.sqrt(parent.width * parent.width + parent.height * parent.height)
                width: monitor.blackout ? full : 0; height: width; radius: width / 2
                color: "black"
                Behavior on width { NumberAnimation { duration: 260 * monitor.motion; easing.type: Easing.Bezier; easing.bezierCurve: monitor.easeOut } }
            }
            Label {
                anchors.centerIn: parent
                text: qsTr("BLACKOUT"); color: "#ff5c6c"
                font.pixelSize: theme.fontSize + 2; font.weight: Font.Bold; font.letterSpacing: translator.joined ? 0 : 2
                opacity: monitor.blackout ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: 200 * monitor.motion } }
            }
            Label {
                visible: monitor.badge.length > 0
                anchors.left: parent.left; anchors.top: parent.top; anchors.margins: 8
                leftPadding: 7; rightPadding: 7; topPadding: 3; bottomPadding: 3
                text: monitor.badge; textFormat: Text.PlainText; color: monitor.live ? theme.accentForeground : "white"
                font.pixelSize: Math.max(11, Math.round(theme.fontSize * .92))
                background: Rectangle { color: monitor.live ? theme.accent : "#b8000000"; radius: Math.min(3, theme.radius) }
            }
            Rectangle {
                visible: monitor.progress >= 0 && !monitor.blackout
                anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom
                height: 3; color: Qt.rgba(1, 1, 1, .18)
                Rectangle {
                    height: parent.height; color: theme.accent
                    // Whole pixels: between them there is nothing to redraw.
                    width: Math.round(parent.width * Math.max(0, Math.min(1, monitor.progress)))
                    id: played
                    Behavior on width { id: glide; enabled: Math.abs(glide.targetValue - played.width) > 4; NumberAnimation { duration: 240 * monitor.motion } }
                }
            }
        }
    }
}
