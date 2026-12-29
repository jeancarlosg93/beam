import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 960; height: 740
    minimumWidth: 620; minimumHeight: 540
    visible: true; title: "Beam"
    color: theme.colors.background
    font.family: "monospace"; font.pixelSize: theme.fontSize
    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent; Material.primary: theme.colors.background
    Material.foreground: theme.colors.foreground; Material.roundedScale: theme.radius
    readonly property color modalScrim: "#99000000"
    // Shell type scale and motion grammar, derived from base-size and Hyprland's
    // animations toggle so every size and duration follows the desktop live.
    readonly property int small: Math.max(11, Math.round(theme.fontSize * .92))
    readonly property int titleSize: Math.round(theme.fontSize * 1.17)
    readonly property int heading: Math.round(theme.fontSize * 1.33)
    readonly property int motion: theme.animations ? 1 : 0
    readonly property var easeOut: [.23, 1, .32, 1, 1, 1]
    readonly property color rule: Qt.alpha(theme.colors.foreground, .12)
    readonly property int rowHeight: 44
    // Titles, paths and device names keep their own direction but start where the
    // layout starts, which is what an explicit AlignLeft means: mirroring flips it.
    readonly property bool rtl: Qt.application.layoutDirection === Qt.RightToLeft
    // The control whose dropdown list is open, if any; BeamComboBox sets it.
    property var openMenu: null
    // Escape closes what is on top and only stops the show when nothing is.
    function closeTop() {
        if (openMenu) { openMenu.popup.close(); return true }
        for (const popup of [help, discard, settings])
            if (popup.visible) { popup.close(); return true }
        return false
    }
    // Chromecast preparation note for a playlist row; empty when nothing to say.
    function castNote(status) {
        // A copy being made is always shown, so it can always be cancelled.
        if (backend.localOutput && !["queued","preparing"].includes(status)) return ""
        switch (status) {
        case "needed": return qsTr("Needs preparing for the receiver")
        case "queued": return qsTr("Waiting to prepare for the receiver")
        case "preparing": return qsTr("Preparing for the receiver · %1%").arg(Math.floor(backend.castProgress*100))
        case "streaming": return qsTr("Playing while converting · %1% · No seeking yet").arg(Math.floor(backend.castProgress*100))
        case "ready": return qsTr("Prepared for the receiver")
        case "failed": return qsTr("Preparing for the receiver failed")
        }
        return ""
    }
    // Written the way the language does: 80%, 80 % or %80.
    function percent(value) { return qsTr("%1%").arg(Number(value).toLocaleString(Qt.locale(), "f", 0)) }
    // Chinese and Japanese full stops bring their own space.
    function sentences(texts) { return texts.filter(t => t).join(" ").replace(/。 /g, "。") }
    function titleAt(i) { return backend.mediaTitle(i) || qsTr("No media selected") }
    function openPlaylist() { if (backend.dirty) discard.open(); else backend.choosePlaylist("open") }
    // Take: a ghost of what is being sent flies into the Output monitor while the
    // audience action happens at once; the motion never delays playback.
    function take(fromItem, index) {
        const target = output.well
        if (motion && fromItem && target.width > 0) {
            const a = fromItem.mapToItem(win.contentItem, 0, 0)
            const b = target.mapToItem(win.contentItem, 0, 0)
            ghost.title = titleAt(index)
            ghost.frame = index === backend.cueIndex ? backend.cuePreview : ""
            ghost.x = a.x; ghost.y = a.y; ghost.width = fromItem.width; ghost.height = fromItem.height
            ghostFly.to = Qt.rect(b.x, b.y, target.width, target.height)
            ghostFly.restart()
        }
        cue.rolling = false
        backend.play(index)
    }
    Shortcut { id: helpKey; sequence: "?"; context: Qt.ApplicationShortcut; onActivated: help.open() }
    Shortcut { id: quitKey; sequence: "Q"; context: Qt.ApplicationShortcut; onActivated: win.close() }
    Shortcut { sequence: "Ctrl+O"; context: Qt.ApplicationShortcut; onActivated: backend.chooseFiles() }
    Shortcut { id: spaceKey; sequence: "Space"; context: Qt.ApplicationShortcut; onActivated: backend.togglePause() }
    Shortcut { id: stopKey; sequence: "S"; context: Qt.ApplicationShortcut; onActivated: backend.stop() }
    Shortcut { id: blackoutKey; sequence: "B"; context: Qt.ApplicationShortcut; onActivated: backend.blackout = !backend.blackout }
    Shortcut { sequence: "Ctrl+Right"; context: Qt.ApplicationShortcut; onActivated: backend.next() }
    Shortcut { sequence: "Ctrl+Left"; context: Qt.ApplicationShortcut; onActivated: backend.previous() }
    Shortcut { sequence: "Right"; context: Qt.ApplicationShortcut; onActivated: backend.seekBy(5) }
    Shortcut { sequence: "Left"; context: Qt.ApplicationShortcut; onActivated: backend.seekBy(-5) }
    Shortcut { id: muteKey; sequence: "M"; context: Qt.ApplicationShortcut; enabled: !backend.volumeFixed; onActivated: backend.muted = !backend.muted }
    Shortcut { sequence: "Escape"; context: Qt.ApplicationShortcut; onActivated: { if (queue.dragging) { queue.cancelDrag(); return } if (win.closeTop()) return; if (cueStart.activeFocus) { cueStart.text = cueStart.shown; root.forceActiveFocus(); return } backend.dismissIdentify(); backend.stop() } }

    Connections { target: backend; function onDiscardNeeded() { discard.waiting = true; discard.open() } }

    // Reusable pieces in the shell's vocabulary.
    component SectionLabel: Label {
        property string title
        text: translator.upper(title); Accessible.name: title
        font.pixelSize: win.small; font.letterSpacing: translator.joined ? 0 : 1.2; font.weight: Font.DemiBold
        color: theme.accent
    }
    // A press that travels lifts its playlist row; one that does not is a tap.
    component RowDrag: MouseArea {
        required property Item row
        property real pressY: 0
        property bool lifted: false
        signal tapped()
        anchors.fill: parent; preventStealing: true
        onPressed: mouse => { root.forceActiveFocus(); pressY = mouse.y; lifted = false }
        onPositionChanged: mouse => {
            // The row moves under the pointer, so measure in the list instead.
            const inView = mapToItem(queue, 0, mouse.y).y
            if (!lifted && queue.count > 1 && Math.abs(mouse.y - pressY) > 6) {
                lifted = true
                queue.startDrag(row.index, mapToItem(row, 0, pressY).y, inView)
            } else if (lifted && queue.dragFrom === row.index && !queue.settling)
                queue.dragPointer = inView
        }
        onReleased: if (lifted && queue.dragFrom === row.index) queue.dropDrag()
        onCanceled: if (lifted) queue.cancelDrag()
        onClicked: if (!lifted) tapped()
    }
    component Rule: Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: win.rule }
    component ShellPopup: Popup {
        id: shellPopup
        anchors.centerIn: parent; modal: true; focus: true; padding: 18
        Overlay.modal: Rectangle { color: win.modalScrim }
        background: Rectangle { color: theme.colors.background; border.color: theme.accent; border.width: 2; radius: Math.min(4, theme.radius) }
        enter: Transition { ParallelAnimation {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 180 * win.motion; easing.type: Easing.Bezier; easing.bezierCurve: win.easeOut }
            NumberAnimation { property: "scale"; from: .97; to: 1; duration: 180 * win.motion; easing.type: Easing.Bezier; easing.bezierCurve: win.easeOut } } }
        exit: Transition { ParallelAnimation {
            NumberAnimation { property: "opacity"; to: 0; duration: 120 * win.motion }
            NumberAnimation { property: "scale"; to: .97; duration: 120 * win.motion } } }
    }

    Item {
        id: root
        anchors.fill: parent
        LayoutMirroring.enabled: win.rtl
        LayoutMirroring.childrenInherit: true
        // Content appears once the window has its real size, like Folio.
        opacity: 0
        Component.onCompleted: opacity = 1
        Behavior on opacity { NumberAnimation { duration: 180 * win.motion; easing.type: Easing.Bezier; easing.bezierCurve: win.easeOut } }

        ColumnLayout {
            anchors.fill: parent; spacing: 0

            // ---------------------------------------------------------- header
            RowLayout {
                Layout.fillWidth: true; Layout.preferredHeight: 52
                Layout.leftMargin: 18; Layout.rightMargin: 14; spacing: 8
                Label { text: "Beam"; font.pixelSize: win.heading; font.weight: Font.DemiBold; Layout.rightMargin: 6 }
                Rectangle {
                    // Route state: accent while the audience sees media, red on blackout,
                    // a hollow ring while the output is off.
                    readonly property bool onAir: backend.projecting && backend.ready && (backend.mediaActive || backend.testing)
                    implicitWidth: 8; implicitHeight: 8; radius: 4; Layout.leftMargin: 4
                    color: backend.blackout ? theme.colors.red : onAir ? theme.accent : backend.projecting ? theme.colors.light_foreground : "transparent"
                    border.width: backend.projecting ? 0 : 1; border.color: Qt.alpha(theme.colors.foreground, .5)
                    Behavior on color { ColorAnimation { duration: 240 * win.motion } }
                    Accessible.role: Accessible.Indicator; Accessible.name: backend.outputState
                }
                BeamComboBox {
                    objectName: "outputMode"; quiet: true
                    Layout.fillWidth: true; Layout.minimumWidth: 72; Layout.maximumWidth: 210
                    readonly property var modes: ["local", "chromecast", "dlna"]
                    model: [qsTr("Connected display"), qsTr("Wireless · Chromecast"), qsTr("Wireless · DLNA TV")]
                    currentIndex: modes.indexOf(backend.outputMode)
                    enabled: !backend.projecting && !backend.discovering
                    Accessible.name: qsTr("Output type")
                    onActivated: { backend.outputMode = modes[currentIndex]; if (currentIndex > 0) backend.discoverReceivers() }
                }
                BeamComboBox {
                    visible: backend.localOutput; quiet: true
                    Layout.fillWidth: true; Layout.minimumWidth: 72; Layout.maximumWidth: 360
                    model: backend.screenLabels
                    currentIndex: backend.screens.indexOf(backend.screen); enabled: !backend.projecting
                    displayText: currentIndex < 0 ? qsTr("Unavailable: %1").arg(backend.screen) : currentText
                    Accessible.name: qsTr("Output display")
                    onActivated: backend.screen = backend.screens[currentIndex]
                }
                BeamComboBox {
                    objectName: "receiver"; visible: !backend.localOutput; quiet: true
                    Layout.fillWidth: true; Layout.minimumWidth: 72; Layout.maximumWidth: 360
                    model: backend.receivers.map(d => d.label)
                    currentIndex: backend.receivers.map(d => d.id).indexOf(backend.receiver)
                    enabled: !backend.projecting && !backend.discovering
                    displayText: currentIndex < 0 ? qsTr("Choose receiver") : currentText
                    Accessible.name: qsTr("Receiver")
                    onActivated: backend.receiver = backend.receivers[currentIndex].id
                }
                BeamButton {
                    visible: !backend.localOutput; text: backend.discovering ? qsTr("Searching…") : qsTr("Search")
                    enabled: !backend.projecting && !backend.discovering; onClicked: backend.discoverReceivers()
                }
                Item { Layout.fillWidth: true }
                BeamButton {
                    visible: backend.localOutput; Layout.minimumWidth: implicitWidth
                    text: backend.projecting ? qsTr("End projection") : qsTr("Start projection")
                    highlighted: !backend.projecting; bordered: backend.projecting
                    enabled: backend.screens.indexOf(backend.screen) >= 0
                    onClicked: backend.projecting ? backend.endProjection() : backend.project()
                }
                BeamButton {
                    visible: !backend.localOutput; Layout.minimumWidth: implicitWidth
                    text: backend.projecting ? qsTr("Disconnect") : qsTr("Connect")
                    highlighted: !backend.projecting; bordered: backend.projecting
                    enabled: backend.projecting || (!backend.discovering && backend.receivers.map(d => d.id).indexOf(backend.receiver) >= 0)
                    onClicked: backend.projecting ? backend.endProjection() : backend.project()
                }
                IconButton { symbol: "settings"; label: qsTr("Settings"); highlighted: settings.opened; onClicked: settings.opened ? settings.close() : settings.open() }
                IconButton { symbol: "help"; label: qsTr("Keyboard shortcuts"); onClicked: help.open() }
            }
            Rule {}

            // ---------------------------------------------------------- error
            Item {
                id: errorBand
                readonly property bool shown: backend.error.length > 0
                Layout.fillWidth: true; clip: true
                property real openHeight: shown ? errorRow.implicitHeight + 14 : 0
                Behavior on openHeight { NumberAnimation { duration: 240 * win.motion; easing.type: Easing.Bezier; easing.bezierCurve: win.easeOut } }
                Layout.preferredHeight: openHeight
                Rectangle { anchors.fill: parent; color: Qt.alpha(theme.colors.red, .1) }
                RowLayout {
                    id: errorRow; anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top
                    anchors.margins: 7; anchors.leftMargin: 18; anchors.rightMargin: 14
                    opacity: errorBand.shown ? 1 : 0
                    Behavior on opacity { NumberAnimation { duration: 200 * win.motion } }
                    Label { text: backend.error; textFormat: Text.PlainText; horizontalAlignment: Text.AlignLeft; color: theme.colors.red; wrapMode: Text.WordWrap; Layout.fillWidth: true; maximumLineCount: 3; elide: Text.ElideRight }
                    BeamButton { text: qsTr("Dismiss"); onClicked: backend.dismissError() }
                }
            }

            // ---------------------------------------------------------- monitors
            RowLayout {
                id: stage
                Layout.fillWidth: true; Layout.leftMargin: 18; Layout.rightMargin: 18; Layout.topMargin: 12
                spacing: 8
                // Monitors keep 16:9 but give up height so the playlist always shows rows.
                readonly property real column: (win.width - 36 - takeColumn.width - 2 * spacing) / 2
                readonly property real wellHeight: Math.round(Math.max(84, Math.min(column * 9 / 16, (win.height - 330) * .55)))

                MonitorWell {
                    id: cue
                    Layout.fillWidth: true; Layout.preferredWidth: stage.column; Layout.alignment: Qt.AlignTop
                    wellHeight: stage.wellHeight
                    label: qsTr("Cue")
                    detail: backend.cueIndex >= 0 ? qsTr("Private · starts %1").arg(backend.clock(backend.cueItem.start || 0)) : qsTr("Private")
                    property bool rolling: false
                    readonly property bool canRoll: backend.previewEnabled && backend.cueItem.duration > .1 && !backend.cueItem.missing
                    readonly property string itemId: backend.cueItem.id || ""
                    onItemIdChanged: rolling = false
                    onCanRollChanged: if (!canRoll) rolling = false
                    view.source: backend.previewEnabled && backend.cueIndex >= 0 && !backend.cueItem.missing ? backend.cueItem.path : ""
                    view.start: backend.cueItem.start || 0
                    view.subtitle: backend.cueItem.subtitle || "no"
                    view.aspect: backend.cueItem.aspect || "preserve"
                    view.playing: rolling
                    Connections { target: cue.view; function onEnded() { cue.rolling = false } }
                    badge: backend.cueIndex < 0 ? "" : rolling ? (backend.cueIndex + 1) + " · " + backend.clock(view.time) : String(backend.cueIndex + 1)
                    slateTitle: win.titleAt(backend.cueIndex)
                    slateDetail: backend.cueIndex < 0 ? qsTr("Select a playlist row to prepare it privately.")
                               : backend.cueItem.missing ? qsTr("File missing · Relink in settings")
                               : backend.previewEnabled ? (view.failed ? qsTr("Preview unavailable for this file") : qsTr("Loading preview…"))
                               : backend.localOutput ? qsTr("Turn on Preview to see it here.") : ""
                    tools: [
                        BeamButton {
                            visible: backend.localOutput; text: qsTr("Preview"); checkable: true; checked: backend.previewEnabled
                            implicitHeight: 26; font.pixelSize: win.small
                            Accessible.name: qsTr("Show live video in both monitors")
                            onClicked: backend.previewEnabled = !backend.previewEnabled
                        },
                        IconButton {
                            objectName: "rollCue"; visible: backend.localOutput && backend.previewEnabled; size: 26
                            symbol: cue.rolling ? "pause" : "play"; enabled: cue.canRoll
                            label: cue.rolling ? qsTr("Pause private playback") : qsTr("Play privately, without sound")
                            onClicked: {
                                // Rolling again after the end starts over from the cue point.
                                if (!cue.rolling && cue.view.atEnd) cue.view.restart()
                                cue.rolling = !cue.rolling
                            }
                        }
                    ]
                    RowLayout {
                        Layout.fillWidth: true; Layout.preferredHeight: 28; spacing: 8
                        Label {
                            text: win.titleAt(backend.cueIndex); Layout.fillWidth: true; horizontalAlignment: Text.AlignLeft; textFormat: Text.PlainText; elide: Text.ElideRight
                            font.weight: Font.DemiBold
                            color: backend.cueItem.missing ? theme.colors.red : backend.cueIndex >= 0 ? theme.colors.foreground : theme.colors.light_foreground
                        }
                        Label { text: qsTr("Start"); color: theme.colors.light_foreground }
                        TextField {
                            id: cueStart; objectName: "cueStart"; implicitWidth: 62; implicitHeight: 26
                            topPadding: 0; bottomPadding: 0; leftPadding: 8; rightPadding: 8
                            verticalAlignment: TextInput.AlignVCenter
                            enabled: backend.cueIndex >= 0
                            readonly property string shown: Number(backend.cueItem.start || 0).toFixed(1)
                            // What is being typed is never replaced; leaving the field shows the cue again.
                            Binding on text { value: cueStart.shown; when: !cueStart.activeFocus; restoreMode: Binding.RestoreNone }
                            color: theme.colors.foreground; font: win.font; selectByMouse: true
                            horizontalAlignment: Text.AlignRight
                            validator: DoubleValidator { bottom: 0; locale: "C" }
                            Accessible.name: qsTr("Cue start in seconds")
                            // Only a number belongs here. A text field claims every letter, so hand
                            // them on: Blackout must work even with the cursor in this field.
                            Keys.priority: Keys.BeforeItem
                            Keys.onPressed: event => {
                                const shortcut = {" ": spaceKey, "b": blackoutKey, "s": stopKey, "m": muteKey, "q": quitKey, "?": helpKey}[event.text.toLowerCase()]
                                event.accepted = shortcut !== undefined
                                if (shortcut && shortcut.enabled && !event.isAutoRepeat) shortcut.activated()
                            }
                            onEditingFinished: { if (text !== shown) backend.setCueSetting("start",Number(text)); if (activeFocus) root.forceActiveFocus() }
                            background: Rectangle {
                                radius: Math.min(4, theme.radius)
                                color: Qt.alpha(theme.colors.foreground, parent.activeFocus ? .08 : .04)
                                border.width: parent.activeFocus ? 2 : 1
                                border.color: parent.activeFocus ? theme.accent : Qt.alpha(theme.colors.foreground, .4)
                            }
                        }
                    }
                    BeamSlider {
                        LayoutMirroring.enabled: false
                        Layout.fillWidth: true; leftPadding: 7; rightPadding: 7
                        from: 0; to: Math.max(1,backend.cueItem.duration || 0); value: backend.cueItem.start || 0
                        enabled: backend.cueIndex >= 0 && backend.cueItem.duration > 0
                        Accessible.name: qsTr("Private cue position"); onMoved: backend.setCueSetting("start",value)
                    }
                }

                ColumnLayout {
                    id: takeColumn
                    Layout.preferredWidth: 76; Layout.alignment: Qt.AlignTop
                    Layout.topMargin: 34 + stage.wellHeight / 2 - 30
                    spacing: 6
                    IconButton {
                        id: takeButton
                        Layout.alignment: Qt.AlignHCenter
                        symbol: "take"; accentFill: true; size: 44
                        label: qsTr("Play cue")
                        enabled: backend.cueIndex >= 0 && !backend.cueItem.missing
                        onClicked: win.take(cue.well, backend.cueIndex)
                    }
                    Label {
                        objectName: "takeCaption"
                        Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter
                        text: qsTr("Play cue"); font.pixelSize: win.small; wrapMode: Text.WordWrap; maximumLineCount: 2; elide: Text.ElideRight
                        color: takeButton.enabled ? theme.colors.foreground : theme.colors.light_foreground
                        opacity: takeButton.enabled ? 1 : .6
                    }
                }

                MonitorWell {
                    id: output; objectName: "output"
                    Layout.fillWidth: true; Layout.preferredWidth: stage.column; Layout.alignment: Qt.AlignTop
                    wellHeight: stage.wellHeight
                    label: qsTr("Output")
                    detail: backend.localOutput ? backend.screen
                          : backend.receivers.map(d => d.id).indexOf(backend.receiver) >= 0
                            ? backend.receivers[backend.receivers.map(d => d.id).indexOf(backend.receiver)].label : ""
                    live: backend.projecting && backend.ready && (backend.mediaActive || backend.testing) && !backend.blackout
                    blackout: backend.blackout
                    source: backend.projecting && !backend.blackout && !backend.mediaActive && !backend.testing ? backend.placeholderUrl : ""
                    view.source: backend.previewEnabled ? backend.liveView.path : ""
                    view.serial: backend.liveView.serial
                    view.start: backend.liveView.start
                    view.subtitle: backend.liveView.subtitle
                    view.aspect: backend.liveView.aspect
                    view.playing: backend.playing
                    view.speed: backend.speed
                    view.position: backend.mediaActive && backend.duration > 0 ? backend.position : -1
                    badge: backend.projecting && !backend.blackout ? backend.outputState : ""
                    progress: backend.mediaActive && backend.duration > 0 ? backend.position / backend.duration : -1
                    slateTitle: backend.blackout ? "" : backend.mediaActive ? win.titleAt(backend.current) : backend.outputState
                    slateDetail: !backend.projecting
                                 ? (backend.localOutput ? qsTr("Start projection to open the output.")
                                    : qsTr("Same local network required. Preparing a cue stays private; switching videos may take a moment."))
                               : backend.mediaActive ? (!backend.localOutput ? "" : !backend.previewEnabled ? qsTr("Turn on Preview to see it here.") : view.failed ? qsTr("Preview unavailable for this file") : qsTr("Loading preview…"))
                               : backend.localOutput ? (backend.placeholder.length ? backend.placeholder.split("/").pop() : qsTr("Black screen")) : ""
                    tools: [
                        BeamButton {
                            visible: backend.localOutput; text: qsTr("Blackout"); danger: true
                            checkable: true; checked: backend.blackout; enabled: backend.projecting
                            implicitHeight: 26; font.pixelSize: win.small; bordered: !checked
                            onClicked: backend.blackout = !backend.blackout
                        }
                    ]
                    RowLayout {
                        Layout.fillWidth: true; Layout.preferredHeight: 28; spacing: 8
                        Label {
                            text: win.titleAt(backend.current); Layout.fillWidth: true; horizontalAlignment: Text.AlignLeft; textFormat: Text.PlainText; elide: Text.ElideRight
                            font.weight: Font.DemiBold
                            color: backend.mediaActive ? theme.colors.foreground : theme.colors.light_foreground
                        }
                        Label {
                            // Signed remaining time only while something plays; idle has nothing to count down.
                            text: backend.mediaActive && backend.duration > 0 ? "−" + backend.clock(Math.max(0, backend.duration-backend.position)) : ""
                            color: theme.colors.light_foreground; font.features: { "tnum": 1 }
                        }
                    }
                    RowLayout {
                        LayoutMirroring.enabled: false; LayoutMirroring.childrenInherit: true
                        Layout.fillWidth: true; spacing: 6
                        Label { text: backend.clock(timeline.pressed ? timeline.value : backend.position); color: theme.colors.light_foreground; font.features: { "tnum": 1 } }
                        BeamSlider {
                            id: timeline; objectName: "timeline"; accent: true; Layout.fillWidth: true
                            from: 0; to: Math.max(1,backend.duration)
                            // Held, the knob belongs to the hand and not to the clock.
                            Binding on value { value: backend.position; when: !timeline.pressed; restoreMode: Binding.RestoreNone }
                            enabled: backend.mediaActive && backend.duration > 0 && backend.seekable
                            property int heldLoad: -1
                            Accessible.name: qsTr("Playback position")
                            // Letting go after the next video has started must not move that one.
                            onPressedChanged: if (pressed) heldLoad = backend.liveView.serial; else if (heldLoad === backend.liveView.serial) backend.seek(value)
                        }
                    }
                }
            }

            // ---------------------------------------------------------- transport
            RowLayout {
                Layout.fillWidth: true; Layout.leftMargin: 14; Layout.rightMargin: 18; Layout.topMargin: 6; Layout.bottomMargin: 8
                spacing: 6
                RowLayout {
                    // Time runs left to right in every language, as it does for the arrow keys.
                    LayoutMirroring.enabled: false; LayoutMirroring.childrenInherit: true; spacing: 6
                    IconButton { symbol: "previous"; label: qsTr("Previous video"); enabled: backend.count > 0; onClicked: backend.previous() }
                    IconButton {
                        symbol: backend.playing ? "pause" : "play"; filled: true; size: 40
                        label: backend.playing ? qsTr("Pause") : qsTr("Play"); enabled: backend.count > 0
                        onClicked: backend.togglePause()
                    }
                    IconButton { symbol: "next"; label: qsTr("Next video"); enabled: backend.count > 0; onClicked: backend.next() }
                    IconButton { symbol: "stop"; label: backend.localOutput ? qsTr("Stop to standby") : qsTr("Stop"); enabled: backend.mediaActive || backend.testing; onClicked: backend.stop() }
                }
                Item { Layout.fillWidth: true }
                BeamComboBox {
                    objectName: "speed"; visible: backend.localOutput; quiet: true
                    model: ["0.5×","0.75×","1×","1.25×","1.5×","2×"]; property var speeds: [.5,.75,1,1.25,1.5,2]
                    currentIndex: speeds.indexOf(backend.speed); implicitWidth: 80; Accessible.name: qsTr("Playback speed")
                    onActivated: backend.speed = speeds[currentIndex]
                }
                // Fixed-volume receivers are adjusted with the TV remote; Beam sends nothing.
                IconButton { symbol: backend.muted ? "muted" : "volume"; label: backend.volumeFixed ? qsTr("Volume is set with the TV remote") : backend.muted ? qsTr("Unmute") : qsTr("Mute"); enabled: !backend.volumeFixed; onClicked: backend.muted = !backend.muted }
                BeamSlider { objectName: "masterVolume"; from: 0; to: 100; value: backend.volume; enabled: !backend.volumeFixed; Layout.preferredWidth: 110; Accessible.name: qsTr("Master volume"); onMoved: backend.volume = Math.round(value) }
                Label { text: backend.volumeFixed ? qsTr("TV") : win.percent(backend.volume); Layout.preferredWidth: 40; color: theme.colors.light_foreground; font.features: { "tnum": 1 } }
            }
            Rule {}

            // ---------------------------------------------------------- playlist
            RowLayout {
                Layout.fillWidth: true; Layout.preferredHeight: 44; Layout.leftMargin: 18; Layout.rightMargin: 14; spacing: 8
                RowLayout {
                    // The buttons keep their words in every language. What room they leave goes to
                    // the name first, then the running time, then the label.
                    id: about; objectName: "about"
                    Layout.fillWidth: true; Layout.minimumWidth: 0; Layout.preferredWidth: 0; spacing: 8
                    readonly property real nameRoom: Math.min(playlistName.implicitWidth, 110) + 2
                    readonly property real timeRoom: nameRoom + spacing + totalTime.implicitWidth
                    SectionLabel { id: playlistLabel; title: qsTr("Playlist"); visible: about.width >= about.timeRoom + about.spacing + implicitWidth }
                    Label { id: playlistName; horizontalAlignment: Text.AlignLeft; text: backend.playlistName + (backend.dirty ? " *" : ""); textFormat: Text.PlainText; font.weight: Font.DemiBold; elide: Text.ElideRight; Layout.maximumWidth: Math.ceil(implicitWidth) + 1; Layout.fillWidth: true }
                    Label { id: totalTime; text: backend.totalDuration; visible: about.width >= about.timeRoom; color: theme.colors.light_foreground; Layout.minimumWidth: implicitWidth; font.features: { "tnum": 1 } }
                    Item { Layout.fillWidth: true }
                }
                BeamButton {
                    visible: !backend.localOutput && backend.castPending; bordered: true
                    text: qsTr("Prepare all"); Accessible.name: qsTr("Prepare all for the receiver")
                    onClicked: backend.prepareAllForCast()
                }
                BeamButton { text: qsTr("Open…"); onClicked: win.openPlaylist() }
                BeamButton { text: qsTr("Save…"); onClicked: backend.choosePlaylist("save") }
                BeamButton { text: qsTr("Add media…"); bordered: true; onClicked: backend.chooseFiles() }
            }
            Item {
                Layout.fillWidth: true; Layout.fillHeight: true; Layout.minimumHeight: 96
                ListView {
                    id: queue; objectName: "queue"
                    anchors.fill: parent; anchors.leftMargin: 10; anchors.rightMargin: 10; clip: true
                    model: backend.queue
                    // The current row outlives scrolling, so a long drag keeps the one in hand.
                    currentIndex: dragging ? dragFrom : backend.cueIndex
                    highlightFollowsCurrentItem: !dragging
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ScrollBar {}
                    // The id of a row the operator just moved; it stays lit until it has been seen.
                    property string litId: ""
                    add: Transition { enabled: !queue.placing; ParallelAnimation {
                        NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 240 * win.motion; easing.type: Easing.Bezier; easing.bezierCurve: win.easeOut }
                        NumberAnimation { property: "x"; from: 16; to: 0; duration: 240 * win.motion; easing.type: Easing.Bezier; easing.bezierCurve: win.easeOut } } }
                    displaced: Transition { enabled: !queue.placing; NumberAnimation { properties: "x,y"; duration: 240 * win.motion; easing.type: Easing.Bezier; easing.bezierCurve: win.easeOut } }
                    move: Transition { enabled: !queue.placing; NumberAnimation { properties: "x,y"; duration: 240 * win.motion; easing.type: Easing.Bezier; easing.bezierCurve: win.easeOut } }
                    // Reordering by hand. The row follows the pointer, the others make room, and
                    // nothing is committed until it is dropped; Escape puts it back.
                    property int dragFrom: -1
                    property int dragTo: -1
                    property real dragPointer: 0
                    property real dragGrab: 0
                    property bool settling: false
                    property bool placing: false // A dropped row is already where it belongs.
                    property string dragId: ""
                    property string dragTitle: ""
                    readonly property bool dragging: dragFrom >= 0
                    readonly property real dragTop: Math.max(0, Math.min((count - 1) * win.rowHeight, dragPointer + contentY - dragGrab))
                    onDragTopChanged: if (dragging && !settling) dragTo = Math.round(dragTop / win.rowHeight)
                    function startDrag(from, grab, pointer) {
                        settling = false; dragGrab = grab; dragPointer = pointer
                        dragId = backend.mediaId(from); dragTitle = win.titleAt(from)
                        dragFrom = from; dragTo = Math.round(dragTop / win.rowHeight)
                    }
                    function keepPlace(change) {
                        const at = contentY
                        placing = true; change(); forceLayout(); placing = false
                        contentY = Math.max(0, Math.min(at, Math.max(0, contentHeight - height)))
                    }
                    function cancelDrag() { keepPlace(() => { settleTimer.stop(); dragFrom = -1; dragTo = -1; settling = false }) }
                    function dropDrag() {
                        if (!dragging || settling) return
                        settling = true
                        if (win.motion) settleTimer.restart(); else commitDrag()
                    }
                    function commitDrag() { const from = dragFrom, to = dragTo; keepPlace(() => { cancelDrag(); placing = true; moveRow(from, to) }) }
                    Timer { id: settleTimer; interval: 130; onTriggered: queue.commitDrag() }
                    Timer {
                        // Holding a row near an edge scrolls a long playlist.
                        running: queue.dragging && !queue.settling; interval: 16; repeat: true
                        onTriggered: {
                            const edge = 30, y = queue.dragPointer
                            const step = y < edge ? -Math.min(9, (edge - y) / 3) : y > queue.height - edge ? Math.min(9, (y - queue.height + edge) / 3) : 0
                            if (step) queue.contentY = Math.max(0, Math.min(Math.max(0, queue.contentHeight - queue.height), queue.contentY + step))
                        }
                    }
                    // Rows added, removed or moved elsewhere: the drag no longer means anything.
                    Connections {
                        target: backend.queue
                        function gone() { if (queue.dragging) queue.cancelDrag() }
                        function onRowsInserted() { gone() }
                        function onRowsRemoved() { gone() }
                        function onRowsMoved() { gone() }
                        function onModelReset() { gone() }
                    }
                    function moveRow(from, to) {
                        if (from === to || from < 0 || to < 0) return
                        litId = backend.mediaId(from)
                        litTimer.restart()
                        backend.move(from, to)
                    }
                    Timer { id: litTimer; interval: 2600; onTriggered: queue.litId = "" }
                    delegate: Item {
                        id: row; required property int index
                        required property string itemId; required property string title; required property string path
                        required property bool missing; required property real duration; required property string castStatus
                        width: queue.width; height: win.rowHeight
                        readonly property bool cued: index === backend.cueIndex
                        readonly property bool isLive: backend.mediaActive && index === backend.current
                        readonly property bool lit: queue.litId.length > 0 && itemId === queue.litId
                        readonly property bool dragged: index === queue.dragFrom
                        readonly property real makeRoom: !queue.dragging || dragged ? 0
                            : index > queue.dragFrom && index <= queue.dragTo ? -win.rowHeight
                            : index < queue.dragFrom && index >= queue.dragTo ? win.rowHeight : 0
                        z: dragged ? 2 : 0
                        transform: [
                            Translate {
                                y: row.makeRoom
                                Behavior on y { enabled: queue.dragging; NumberAnimation { duration: 160 * win.motion; easing.type: Easing.Bezier; easing.bezierCurve: win.easeOut } }
                            },
                            Translate {
                                y: !row.dragged ? 0 : (queue.settling ? queue.dragTo * win.rowHeight : queue.dragTop) - row.index * win.rowHeight
                                Behavior on y { enabled: queue.settling; NumberAnimation { duration: 120 * win.motion; easing.type: Easing.Bezier; easing.bezierCurve: win.easeOut } }
                            }
                        ]
                        // While lifted, `lifted` below shows it at the pointer instead.
                        opacity: dragged ? 0 : 1
                        HoverHandler { id: rowHover; onHoveredChanged: if (hovered && row.lit) queue.litId = "" }
                        Rectangle {
                            anchors.fill: parent; radius: Math.min(4, theme.radius)
                            color: row.cued ? Qt.alpha(theme.accent, .16) : row.lit ? Qt.alpha(theme.colors.yellow || theme.accent, .18)
                                 : rowHover.hovered ? Qt.alpha(theme.colors.foreground, .06) : "transparent"
                            Behavior on color { ColorAnimation { duration: (row.lit ? 120 : 600) * win.motion } }
                        }
                        Rectangle {
                            // A thin full-width track under the row that is on air, filling as it plays.
                            visible: row.isLive
                            anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom
                            anchors.leftMargin: 36; anchors.rightMargin: 8; height: 2
                            color: Qt.alpha(theme.colors.foreground, .12)
                            Rectangle {
                                height: parent.height; color: theme.accent
                                width: Math.round(parent.width * (row.isLive && backend.duration > 0 ? Math.min(1, backend.position / backend.duration) : 0))
                                id: played
                                Behavior on width { id: glide; enabled: Math.abs(glide.targetValue - played.width) > 4; NumberAnimation { duration: 240 * win.motion } }
                            }
                        }
                        RowLayout {
                            anchors.fill: parent; anchors.leftMargin: 4; anchors.rightMargin: 4; spacing: 6
                            Item {
                                implicitWidth: 26; Layout.fillHeight: true
                                Text {
                                    anchors.centerIn: parent; text: String(row.index+1); font: win.font
                                    visible: !grip.visible
                                    color: row.isLive ? theme.accent : theme.colors.light_foreground
                                }
                                Grid {
                                    // Pointing at a row turns its number into a grip.
                                    id: grip; anchors.centerIn: parent; columns: 2; spacing: 3
                                    visible: row.dragged || (rowHover.hovered && !queue.dragging && queue.count > 1)
                                    Repeater { model: 6; Rectangle { width: 3; height: 3; radius: 1.5; color: row.dragged ? theme.accent : theme.colors.light_foreground } }
                                }
                                RowDrag { objectName: "reorder"+row.index; row: row; cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor; Accessible.name: qsTr("Drag to reorder") }
                            }
                            IconButton {
                                id: rowPlay
                                symbol: "play"; label: qsTr("Play this video"); highlighted: row.isLive
                                onClicked: win.take(row, row.index)
                            }
                            Item {
                                Layout.fillWidth: true; Layout.fillHeight: true
                                ColumnLayout {
                                    anchors.fill: parent; anchors.topMargin: 5; anchors.bottomMargin: 5; spacing: 1
                                    Label {
                                        text: row.title; elide: Text.ElideRight; horizontalAlignment: Text.AlignLeft; textFormat: Text.PlainText; Layout.fillWidth: true
                                        font.weight: row.isLive || row.cued ? Font.DemiBold : Font.Normal
                                        color: row.missing ? theme.colors.red : theme.colors.foreground
                                    }
                                    Label {
                                        objectName: "castNote"+row.index
                                        text: row.missing ? qsTr("File missing · Relink in settings") : win.castNote(row.castStatus) || row.path
                                        textFormat: Text.PlainText; horizontalAlignment: Text.AlignLeft
                                        elide: Text.ElideMiddle; Layout.fillWidth: true; font.pixelSize: win.small
                                        color: !row.missing && row.castStatus === "failed" && !backend.localOutput ? theme.colors.red : theme.colors.light_foreground
                                    }
                                }
                                RowDrag { objectName: "cueRow"+row.index; row: row; cursorShape: row.dragged ? Qt.ClosedHandCursor : Qt.ArrowCursor; onTapped: backend.cue(row.index) }
                            }
                            BeamButton {
                                // Chromecast copies are made on request, one at a time; nothing
                                // needs to play first. While queued or converting this cancels.
                                objectName: "prepareRow"+row.index
                                readonly property bool busy: ["queued","preparing"].includes(row.castStatus)
                                visible: !row.missing
                                         && (busy || !backend.localOutput && ["needed","failed"].includes(row.castStatus))
                                text: busy ? qsTr("Cancel") : qsTr("Prepare")
                                bordered: !busy; implicitHeight: 26; font.pixelSize: win.small
                                Accessible.name: busy ? qsTr("Cancel preparing") : qsTr("Prepare for the receiver")
                                onClicked: busy ? backend.cancelCastPrep(row.index) : backend.prepareForCast(row.index)
                            }
                            Label { text: backend.clock(row.duration); color: theme.colors.light_foreground; font.pixelSize: win.small; font.features: { "tnum": 1 } }
                            Row {
                                // Row actions recede until the row is pointed at or cued.
                                opacity: rowHover.hovered || row.cued ? 1 : .45
                                Behavior on opacity { NumberAnimation { duration: 120 * win.motion } }
                                IconButton { symbol: "up"; label: qsTr("Move up"); enabled: row.index > 0; onClicked: queue.moveRow(row.index,row.index-1) }
                                IconButton { symbol: "down"; label: qsTr("Move down"); enabled: row.index+1 < queue.count; onClicked: queue.moveRow(row.index,row.index+1) }
                                IconButton { symbol: "remove"; label: qsTr("Remove from playlist"); onClicked: backend.remove(row.index) }
                            }
                        }
                    }
                }
                Item {
                    // The row in hand. It is drawn here because the list stops drawing rows
                    // whose own place has scrolled out of sight.
                    anchors.fill: queue; clip: true; visible: queue.dragging
                    Rectangle {
                        id: lifted; objectName: "lifted"
                        width: parent.width; height: win.rowHeight; radius: Math.min(4, theme.radius)
                        y: (queue.settling ? queue.dragTo * win.rowHeight : queue.dragTop) - queue.contentY
                        Behavior on y { enabled: queue.settling; NumberAnimation { duration: 120 * win.motion; easing.type: Easing.Bezier; easing.bezierCurve: win.easeOut } }
                        color: theme.colors.background; border.width: 2; border.color: theme.accent
                        RowLayout {
                            anchors.fill: parent; anchors.leftMargin: 4; anchors.rightMargin: 12; spacing: 40 // Titles stay in line.
                            Item {
                                implicitWidth: 26; Layout.fillHeight: true
                                Grid { anchors.centerIn: parent; columns: 2; spacing: 3; Repeater { model: 6; Rectangle { width: 3; height: 3; radius: 1.5; color: theme.accent } } }
                            }
                            Label { Layout.fillWidth: true; text: queue.dragTitle; horizontalAlignment: Text.AlignLeft; textFormat: Text.PlainText; elide: Text.ElideRight; font.weight: Font.DemiBold }
                        }
                    }
                }
                ColumnLayout {
                    anchors.centerIn: parent; spacing: 8; visible: backend.count === 0
                    width: Math.min(parent.width - 48, 420)
                    Label { Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter; text: qsTr("Your next screening starts here"); font.pixelSize: win.titleSize; font.weight: Font.DemiBold; wrapMode: Text.WordWrap }
                    Label { Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter; text: qsTr("Drop local videos here, or choose Add media."); color: theme.colors.light_foreground; wrapMode: Text.WordWrap }
                    BeamButton { Layout.alignment: Qt.AlignHCenter; Layout.topMargin: 4; text: qsTr("Add media…"); highlighted: true; onClicked: backend.chooseFiles() }
                }
                Rectangle {
                    // Drop target feedback: an accent outline while files hover.
                    anchors.fill: parent; anchors.margins: 6; color: Qt.alpha(theme.accent, .06)
                    border.width: 2; border.color: theme.accent; radius: Math.min(4, theme.radius)
                    opacity: dropZone.containsDrag ? 1 : 0
                    Behavior on opacity { NumberAnimation { duration: 140 * win.motion } }
                }
                DropArea { id: dropZone; anchors.fill: parent; onDropped: drop => { if (drop.hasUrls) { backend.addFiles(drop.urls); drop.acceptProposedAction() } } }
            }
            Rule {}
            RowLayout {
                Layout.fillWidth: true; Layout.preferredHeight: 40; Layout.leftMargin: 18; Layout.rightMargin: 14; spacing: 18
                BeamCheckBox { text: qsTr("Auto next"); checked: backend.continuous; onToggled: backend.continuous = checked }
                BeamCheckBox { text: qsTr("Repeat"); checked: backend.repeat; onToggled: backend.repeat = checked }
                Item { Layout.fillWidth: true }
                BeamButton {
                    visible: backend.localOutput; Layout.fillWidth: true; Layout.maximumWidth: Math.min(280, implicitWidth)
                    text: qsTr("Standby: %1").arg(backend.placeholder.length ? backend.placeholder.split("/").pop() : qsTr("Black screen"))
                    font.pixelSize: win.small
                    onClicked: settings.open()
                }
            }
        }

        // The Take ghost: a black card carrying the cue that flies into Output.
        Rectangle {
            id: ghost
            property string title
            property string frame
            visible: ghostFly.running; color: "black"; radius: Math.min(4, theme.radius)
            border.width: 2; border.color: theme.accent; clip: true
            Image { anchors.fill: parent; anchors.margins: 2; fillMode: Image.PreserveAspectFit; source: ghost.frame; visible: ghost.frame.length > 0 }
            Label {
                anchors.centerIn: parent; width: parent.width - 24; horizontalAlignment: Text.AlignHCenter; elide: Text.ElideRight
                visible: !ghost.frame.length; text: ghost.title; textFormat: Text.PlainText; color: "white"; font.weight: Font.DemiBold
            }
            ParallelAnimation {
                id: ghostFly
                property rect to
                NumberAnimation { target: ghost; property: "x"; to: ghostFly.to.x; duration: 420; easing.type: Easing.Bezier; easing.bezierCurve: win.easeOut }
                NumberAnimation { target: ghost; property: "y"; to: ghostFly.to.y; duration: 420; easing.type: Easing.Bezier; easing.bezierCurve: win.easeOut }
                NumberAnimation { target: ghost; property: "width"; to: ghostFly.to.width; duration: 420; easing.type: Easing.Bezier; easing.bezierCurve: win.easeOut }
                NumberAnimation { target: ghost; property: "height"; to: ghostFly.to.height; duration: 420; easing.type: Easing.Bezier; easing.bezierCurve: win.easeOut }
                SequentialAnimation {
                    PropertyAction { target: ghost; property: "opacity"; value: .95 }
                    PauseAnimation { duration: 300 }
                    NumberAnimation { target: ghost; property: "opacity"; to: 0; duration: 160 }
                }
            }
        }
    }

    // Settings drawer building blocks: a divided section with heading and optional
    // note, and a muted field label for two-column forms.
    component SettingsSection: ColumnLayout {
        id: section
        property string title
        property string note
        property bool divided: true
        Layout.fillWidth: true; spacing: 8
        Rectangle { visible: section.divided; Layout.fillWidth: true; Layout.bottomMargin: 10; implicitHeight: 1; color: win.rule }
        SectionLabel { title: section.title; Layout.fillWidth: true; elide: Text.ElideRight }
        Label {
            visible: section.note.length > 0; text: section.note; Layout.fillWidth: true; Layout.bottomMargin: 2
            wrapMode: Text.WordWrap; color: theme.colors.light_foreground; font.pixelSize: win.small; lineHeight: 1.15
        }
    }
    component FieldLabel: Label { color: theme.colors.light_foreground; Layout.alignment: Qt.AlignVCenter; Layout.rightMargin: 4; Layout.maximumWidth: 180; wrapMode: Text.WordWrap }
    Drawer {
        id: settings; objectName: "settings"; edge: win.rtl ? Qt.LeftEdge : Qt.RightEdge; width: Math.min(440,win.width-40); height: win.height
        padding: 16; leftPadding: win.rtl ? 16 : 20; rightPadding: win.rtl ? 20 : 16; topPadding: 10; bottomPadding: 16
        background: Rectangle {
            color: theme.colors.background
            Rectangle { x: win.rtl ? parent.width - 1 : 0; width: 1; height: parent.height; color: Qt.alpha(theme.colors.foreground,.2) }
        }
        Overlay.modal: Rectangle { color: win.modalScrim }
        enter: Transition { NumberAnimation { property: "position"; to: 1; duration: 260 * win.motion; easing.type: Easing.Bezier; easing.bezierCurve: win.easeOut } }
        exit: Transition { NumberAnimation { property: "position"; to: 0; duration: 180 * win.motion; easing.type: Easing.OutCubic } }
        contentItem: ColumnLayout {
            spacing: 0
            LayoutMirroring.enabled: win.rtl; LayoutMirroring.childrenInherit: true // A popup does not inherit it.
            RowLayout {
                Layout.fillWidth: true; Layout.preferredHeight: 42; Layout.bottomMargin: 2; spacing: 8
                Label { text: qsTr("Settings"); font.pixelSize: win.heading; font.weight: Font.DemiBold; Layout.fillWidth: true; elide: Text.ElideRight }
                BeamButton { text: qsTr("Close"); onClicked: settings.close() }
            }
            Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: win.rule }
            ScrollView {
                id: settingsScroll; objectName: "settingsScroll"; clip: true; contentWidth: availableWidth
                Layout.fillWidth: true; Layout.fillHeight: true
                ColumnLayout {
                    width: settingsScroll.availableWidth; spacing: 22

                    SettingsSection {
                        Layout.topMargin: 16; divided: false
                        title: qsTr("Private cue settings")
                        note: qsTr("Applied on the next Play cue. Live playback is unchanged.")
                        Rectangle {
                            // Mirrors the playlist's cued-row colour so it is clear which cue is being edited.
                            Layout.fillWidth: true; implicitHeight: 34; radius: Math.min(4, theme.radius)
                            color: backend.cueIndex >= 0 ? Qt.alpha(theme.accent, .16) : Qt.alpha(theme.colors.foreground,.04)
                            RowLayout {
                                anchors.fill: parent; anchors.leftMargin: 10; anchors.rightMargin: 10; spacing: 14
                                component ChipLabel: Label {
                                    font.weight: backend.cueIndex >= 0 ? Font.DemiBold : Font.Normal
                                    color: backend.cueItem.missing ? theme.colors.red : backend.cueIndex >= 0 ? theme.colors.foreground : theme.colors.light_foreground
                                }
                                ChipLabel { visible: backend.cueIndex >= 0; text: String(backend.cueIndex + 1) }
                                ChipLabel { Layout.fillWidth: true; text: win.titleAt(backend.cueIndex); textFormat: Text.PlainText; horizontalAlignment: Text.AlignLeft; elide: Text.ElideRight }
                            }
                        }
                        GridLayout {
                            Layout.fillWidth: true; Layout.topMargin: 4; columns: 2; columnSpacing: 8; rowSpacing: 8
                            FieldLabel { visible: backend.localOutput; text: qsTr("Audio track") }
                            BeamComboBox {
                                visible: backend.localOutput; Layout.fillWidth: true
                                property var tracks: [{id:"auto",label:qsTr("Automatic audio")},{id:"no",label:qsTr("Audio off")}].concat((backend.cueItem.tracks || []).filter(t => t.type === "audio"))
                                model: tracks.map(t => t.label); currentIndex: Math.max(0,tracks.map(t => t.id).indexOf(backend.cueItem.audio)); onActivated: backend.setCueSetting("audio",tracks[currentIndex].id)
                                Accessible.name: qsTr("Cue audio track")
                            }
                            FieldLabel { visible: backend.localOutput; text: qsTr("Subtitle track") }
                            BeamComboBox {
                                visible: backend.localOutput; Layout.fillWidth: true
                                property var tracks: [{id:"no",label:qsTr("Subtitles off")},{id:"auto",label:qsTr("Automatic subtitles")}].concat((backend.cueItem.tracks || []).filter(t => t.type === "subtitle"))
                                model: tracks.map(t => t.label); currentIndex: Math.max(0,tracks.map(t => t.id).indexOf(backend.cueItem.subtitle)); onActivated: backend.setCueSetting("subtitle",tracks[currentIndex].id)
                                Accessible.name: qsTr("Cue subtitle track")
                            }
                            FieldLabel { visible: backend.localOutput; text: qsTr("Fit / aspect") }
                            BeamComboBox { visible: backend.localOutput; Layout.fillWidth: true; model: [qsTr("Preserve original aspect"),qsTr("Fill / crop"),"4:3","16:9"]; property var values: ["preserve","fill","4:3","16:9"]; currentIndex: Math.max(0,values.indexOf(backend.cueItem.aspect)); onActivated: backend.setCueSetting("aspect",values[currentIndex]); Accessible.name: qsTr("Cue aspect") }
                            FieldLabel { text: qsTr("Volume"); Layout.alignment: Qt.AlignTop; Layout.topMargin: 6 }
                            ColumnLayout {
                                Layout.fillWidth: true; spacing: 2
                                BeamCheckBox { Layout.fillWidth: true; Layout.maximumWidth: Math.ceil(implicitWidth); text: qsTr("Inherit master volume"); enabled: !backend.volumeFixed; checked: backend.cueItem.volume === undefined || backend.cueItem.volume < 0; onToggled: backend.setCueSetting("volume",checked ? -1 : backend.volume) }
                                RowLayout {
                                    Layout.fillWidth: true; spacing: 8
                                    BeamSlider { Layout.fillWidth: true; leftPadding: 0; from: 0; to: 100; value: Math.max(0,backend.cueItem.volume || 0); enabled: !backend.volumeFixed && backend.cueItem.volume >= 0; onMoved: backend.setCueSetting("volume",Math.round(value)); Accessible.name: qsTr("Cue volume override") }
                                    Label { text: backend.cueItem.volume >= 0 ? win.percent(backend.cueItem.volume) : qsTr("Master"); color: theme.colors.light_foreground; horizontalAlignment: Text.AlignRight; Layout.minimumWidth: 42 }
                                }
                            }
                        }
                        Label {
                            visible: !backend.localOutput; Layout.fillWidth: true; wrapMode: Text.WordWrap
                            text: win.sentences([qsTr("The receiver chooses the video’s audio, subtitles and aspect. Stop uses its idle screen."),
                                backend.cueItem.castStatus && !["ok","unknown"].includes(backend.cueItem.castStatus) ? qsTr("This video is converted to a copy the receiver can play; the original is untouched.") : "",
                                backend.volumeFixed ? qsTr("This receiver’s volume is set with the TV remote.") : ""])
                            color: theme.colors.light_foreground; font.pixelSize: win.small
                        }
                        Flow {
                            Layout.fillWidth: true; Layout.topMargin: 2; spacing: 8
                            BeamButton {
                                objectName: "prepareCue"; bordered: true
                                visible: !backend.localOutput && ["needed","failed","queued","preparing"].includes(backend.cueItem.castStatus)
                                text: ["queued","preparing"].includes(backend.cueItem.castStatus) ? qsTr("Cancel preparing") : qsTr("Prepare for the receiver")
                                onClicked: ["queued","preparing"].includes(backend.cueItem.castStatus) ? backend.cancelCastPrep(backend.cueIndex) : backend.prepareForCast(backend.cueIndex)
                            }
                            BeamButton { text: qsTr("Relink cue…"); bordered: true; enabled: backend.cueIndex >= 0; onClicked: backend.choosePlaylist("relink") }
                            BeamButton { text: qsTr("Reset cue settings"); bordered: true; enabled: backend.cueIndex >= 0; onClicked: backend.resetCueSettings() }
                        }
                    }

                    SettingsSection {
                        visible: backend.localOutput; title: qsTr("Audio output")
                        RowLayout {
                            Layout.fillWidth: true; spacing: 8
                            BeamComboBox {
                                Layout.fillWidth: true; model: backend.audioDevices.map(d => d.label)
                                currentIndex: backend.audioDevices.map(d => d.id).indexOf(backend.audioDevice)
                                displayText: backend.audioDeviceAvailable ? currentText : qsTr("Unavailable: %1").arg(backend.audioDevice)
                                Accessible.name: qsTr("Audio output device"); onActivated: backend.audioDevice = backend.audioDevices[currentIndex].id
                            }
                            BeamButton { text: qsTr("Refresh devices"); bordered: true; onClicked: backend.refreshAudioDevices() }
                        }
                        BeamCheckBox { Layout.fillWidth: true; Layout.maximumWidth: Math.ceil(implicitWidth); text: qsTr("Audio continues during blackout"); checked: backend.blackoutAudio; onToggled: backend.blackoutAudio = checked }
                    }

                    SettingsSection {
                        visible: backend.localOutput; title: qsTr("Display setup")
                        note: qsTr("Connect the intended display, choose its connector, then Start projection. Display loss closes output; reconnect and restart explicitly.")
                        Flow {
                            Layout.fillWidth: true; spacing: 8
                            BeamButton { text: qsTr("Identify displays"); bordered: true; onClicked: backend.identifyDisplays() }
                            BeamButton { text: backend.testing ? qsTr("Return to standby") : qsTr("Test pattern"); bordered: true; enabled: backend.ready && !backend.mediaActive; onClicked: backend.testing ? backend.stop() : backend.testPattern() }
                        }
                    }

                    SettingsSection {
                        visible: backend.localOutput; title: qsTr("Standby image")
                        RowLayout {
                            Layout.fillWidth: true; spacing: 10
                            Rectangle {
                                // What the audience sees between videos.
                                implicitWidth: 64; implicitHeight: 36; color: "black"; radius: Math.min(3, theme.radius)
                                border.width: 1; border.color: Qt.alpha(theme.colors.foreground,.24)
                                Image { anchors.fill: parent; anchors.margins: 1; fillMode: Image.PreserveAspectCrop; asynchronous: true; sourceSize: Qt.size(128,72); source: backend.placeholderUrl }
                            }
                            Label { Layout.fillWidth: true; horizontalAlignment: Text.AlignLeft; elide: Text.ElideMiddle; textFormat: Text.PlainText; text: backend.placeholder.length ? backend.placeholder.split("/").pop() : qsTr("Black screen") }
                        }
                        Flow {
                            Layout.fillWidth: true; spacing: 8
                            BeamButton { text: qsTr("Choose image…"); bordered: true; onClicked: backend.chooseFiles(true) }
                            BeamButton { text: qsTr("Use black"); bordered: true; visible: backend.placeholder.length > 0; onClicked: backend.clearPlaceholder() }
                        }
                    }

                    SettingsSection {
                        title: qsTr("Playlist")
                        Flow {
                            Layout.fillWidth: true; spacing: 8
                            BeamButton { text: qsTr("Import M3U…"); bordered: true; onClicked: win.openPlaylist() }
                            BeamButton { text: qsTr("Export M3U…"); bordered: true; onClicked: backend.choosePlaylist("export") }
                            BeamButton { text: qsTr("Shuffle"); bordered: true; onClicked: backend.shuffle() }
                            BeamButton { visible: !backend.localOutput; bordered: true; text: qsTr("Prepare all for the receiver"); enabled: backend.castPending; onClicked: backend.prepareAllForCast() }
                        }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true; Layout.bottomMargin: 8; spacing: 10
                        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: win.rule }
                        BeamButton { text: qsTr("Keyboard shortcuts") + "  ?"; onClicked: help.open() }
                    }
                }
            }
        }
    }
    ShellPopup {
        id: discard; objectName: "discard"; width: Math.min(460,win.width-48)
        property bool waiting: false // A playlist was dropped here or opened from outside.
        onClosed: waiting = false
        ColumnLayout {
            anchors.fill: parent; spacing: 10
            LayoutMirroring.enabled: win.rtl; LayoutMirroring.childrenInherit: true
            Label { Layout.fillWidth: true; wrapMode: Text.WordWrap; text: qsTr("Unsaved playlist changes"); font.pixelSize: win.titleSize; font.weight: Font.DemiBold }
            Label { Layout.fillWidth: true; wrapMode: Text.WordWrap; color: theme.colors.light_foreground; text: qsTr("Save first, or discard changes when opening another playlist.") }
            Flow {
                Layout.fillWidth: true; Layout.topMargin: 6; spacing: 8
                BeamButton { text: qsTr("Save…"); highlighted: true; onClicked: { discard.close(); backend.choosePlaylist("save") } }
                BeamButton { text: discard.waiting ? qsTr("Discard and open") : qsTr("Discard and open…"); bordered: true; onClicked: { const waiting = discard.waiting; discard.close(); if (waiting) backend.openWaiting(); else backend.choosePlaylist("open-discard") } }
                BeamButton { text: qsTr("Cancel"); onClicked: discard.close() }
            }
        }
    }
    ShellPopup {
        id: help; objectName: "shortcuts"; width: Math.min(500,win.width-48)
        ColumnLayout { anchors.fill: parent; spacing: 10
            LayoutMirroring.enabled: win.rtl; LayoutMirroring.childrenInherit: true
            Label { Layout.fillWidth: true; wrapMode: Text.WordWrap; text: qsTr("Keyboard shortcuts"); font.pixelSize: win.heading; font.weight: Font.DemiBold }
            ColumnLayout {
                // Shell key/value grammar: keys in keycaps on an aligned column, actions beside them.
                Layout.fillWidth: true; Layout.topMargin: 4; spacing: 6
                Repeater {
                    model: [
                        [qsTr("Space"), qsTr("Play / pause")], ["B", qsTr("Toggle blackout")],
                        ["S / Esc", qsTr("Stop to standby")], [qsTr("Left / Right"), qsTr("Seek 5 seconds")],
                        [qsTr("Ctrl + Left / Right"), qsTr("Previous / next")], ["M", qsTr("Mute / unmute")],
                        [qsTr("Ctrl + O"), qsTr("Add media")], ["?", qsTr("Show shortcuts")], ["Q", qsTr("Quit and close output")]
                    ]
                    delegate: Item {
                        id: shortcutRow
                        required property var modelData
                        required property int index
                        Layout.fillWidth: true; implicitHeight: 26
                        RowLayout {
                            anchors.fill: parent; spacing: 14
                            Item {
                                Layout.preferredWidth: keyMetrics.advanceWidth + 16; Layout.fillHeight: true
                                Label {
                                    anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
                                    text: shortcutRow.modelData[0]; font.weight: Font.DemiBold; font.pixelSize: win.small
                                    leftPadding: 7; rightPadding: 7; topPadding: 3; bottomPadding: 3
                                    background: Rectangle { color: Qt.alpha(theme.colors.foreground, .08); radius: Math.min(4, theme.radius) }
                                }
                            }
                            Label { text: shortcutRow.modelData[1]; color: theme.colors.light_foreground; Layout.fillWidth: true; elide: Text.ElideRight }
                        }
                    }
                }
            }
            // Measures the widest keycap so every action starts on the same line.
            TextMetrics { id: keyMetrics; font.family: "monospace"; font.pixelSize: win.small; font.weight: Font.DemiBold; text: qsTr("Ctrl + Left / Right") }
            BeamButton { text: qsTr("Close"); bordered: true; onClicked: help.close() }
        }
    }
}
