import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 800; height: 580
    minimumWidth: 620; minimumHeight: 540
    visible: true; title: "Beam"
    color: theme.colors.background
    font.family: "monospace"; font.pixelSize: theme.fontSize
    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent; Material.primary: theme.colors.background
    Material.foreground: theme.colors.foreground; Material.roundedScale: theme.radius
    property bool allowClose: false
    readonly property color modalScrim: "#99000000"
    // Chromecast preparation note for a playlist row; empty when nothing to say.
    function castNote(item) {
        if (backend.localOutput || !item) return ""
        switch (item.castStatus) {
        case "needed": return qsTr("Needs preparing for Chromecast")
        case "queued": return qsTr("Waiting to prepare for Chromecast")
        case "preparing": return qsTr("Preparing for Chromecast · %1%").arg(Math.floor((item.castProgress || 0)*100))
        case "ready": return qsTr("Prepared for Chromecast")
        case "failed": return qsTr("Preparing for Chromecast failed")
        }
        return ""
    }
    function castPending() { return backend.playlist.some(i => i.castStatus === "needed" || i.castStatus === "failed") }
    function titleAt(i) { return i >= 0 && i < backend.playlist.length ? backend.playlist[i].title : qsTr("No media selected") }
    function openPlaylist() { if (backend.dirty) discard.open(); else backend.choosePlaylist("open") }
    Shortcut { sequence: "?"; context: Qt.ApplicationShortcut; onActivated: help.open() }
    Shortcut { sequence: "Q"; context: Qt.ApplicationShortcut; onActivated: win.close() }
    Shortcut { sequence: "Ctrl+O"; context: Qt.ApplicationShortcut; onActivated: backend.chooseFiles() }
    Shortcut { sequence: "Space"; context: Qt.ApplicationShortcut; onActivated: backend.togglePause() }
    Shortcut { sequence: "S"; context: Qt.ApplicationShortcut; onActivated: backend.stop() }
    Shortcut { sequence: "B"; context: Qt.ApplicationShortcut; onActivated: backend.blackout = !backend.blackout }
    Shortcut { sequence: "Ctrl+Right"; context: Qt.ApplicationShortcut; onActivated: backend.next() }
    Shortcut { sequence: "Ctrl+Left"; context: Qt.ApplicationShortcut; onActivated: backend.previous() }
    Shortcut { sequence: "Right"; context: Qt.ApplicationShortcut; onActivated: backend.seek(backend.position+5) }
    Shortcut { sequence: "Left"; context: Qt.ApplicationShortcut; onActivated: backend.seek(backend.position-5) }
    Shortcut { sequence: "M"; context: Qt.ApplicationShortcut; enabled: !backend.volumeFixed; onActivated: backend.muted = !backend.muted }
    Shortcut { sequence: "Escape"; context: Qt.ApplicationShortcut; onActivated: { backend.dismissIdentify(); backend.stop() } }
    onClosing: close => { if (backend.dirty && !allowClose) { close.accepted = false; quitConfirm.open() } }
    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true
        ColumnLayout {
            anchors.fill: parent; anchors.margins: 16; spacing: 8
            RowLayout {
                Layout.fillWidth: true
                Label { text: "Beam"; font.pixelSize: theme.fontSize+4; font.weight: Font.DemiBold }
                Label { text: backend.outputState; color: backend.blackout ? theme.colors.red : theme.colors.light_foreground; Layout.fillWidth: true; leftPadding: 8; font.weight: backend.blackout ? Font.Bold : Font.Normal }
                BeamButton { visible: backend.localOutput; text: qsTr("Blackout"); checkable: true; checked: backend.blackout; highlighted: checked; enabled: backend.projecting; onClicked: backend.blackout = !backend.blackout }
                BeamButton { visible: backend.localOutput; text: qsTr("Preview"); checkable: true; checked: backend.previewEnabled; onClicked: { backend.previewEnabled = !backend.previewEnabled; if (backend.previewEnabled) win.height = Math.max(win.height,740) } }
                BeamButton { text: qsTr("Settings"); checkable: true; checked: settings.opened; onClicked: settings.opened ? settings.close() : settings.open() }
            }
            RowLayout {
                Layout.fillWidth: true; spacing: 8
                BeamComboBox {
                    objectName: "outputMode"; implicitWidth: 220
                    model: [qsTr("Connected display"), qsTr("Wireless · Chromecast")]
                    currentIndex: backend.localOutput ? 0 : 1
                    enabled: !backend.projecting && !backend.discovering
                    Accessible.name: qsTr("Output type")
                    onActivated: backend.outputMode = currentIndex === 0 ? "local" : "chromecast"
                }
                BeamComboBox {
                    visible: backend.localOutput; Layout.fillWidth: true; model: backend.screenLabels
                    currentIndex: backend.screens.indexOf(backend.screen); enabled: !backend.projecting
                    displayText: currentIndex < 0 ? qsTr("Unavailable: %1").arg(backend.screen) : currentText
                    Accessible.name: qsTr("Output display")
                    onActivated: backend.screen = backend.screens[currentIndex]
                }
                BeamComboBox {
                    objectName: "receiver"; visible: !backend.localOutput; Layout.fillWidth: true
                    model: backend.receivers.map(d => d.label)
                    currentIndex: backend.receivers.map(d => d.id).indexOf(backend.receiver)
                    enabled: !backend.projecting && !backend.discovering
                    displayText: currentIndex < 0 ? qsTr("Choose receiver") : currentText
                    Accessible.name: qsTr("Chromecast receiver")
                    onActivated: backend.receiver = backend.receivers[currentIndex].id
                }
                BeamButton {
                    visible: !backend.localOutput; text: backend.discovering ? qsTr("Searching…") : qsTr("Search")
                    enabled: !backend.projecting && !backend.discovering; onClicked: backend.discoverReceivers()
                }
                BeamButton { visible: backend.localOutput; text: backend.projecting ? qsTr("End projection") : qsTr("Start projection"); highlighted: !backend.projecting; enabled: backend.screens.indexOf(backend.screen) >= 0; onClicked: backend.projecting ? backend.endProjection() : backend.project() }
            }
            RowLayout {
                visible: !backend.localOutput; Layout.fillWidth: true
                Label {
                    text: qsTr("Same local network required. Preparing a cue stays private; switching videos may take a moment.")
                    wrapMode: Text.WordWrap; Layout.fillWidth: true; color: theme.colors.light_foreground
                }
                BeamButton {
                    text: backend.projecting ? qsTr("Disconnect") : qsTr("Connect")
                    highlighted: !backend.projecting
                    enabled: backend.projecting || (!backend.discovering && backend.receivers.map(d => d.id).indexOf(backend.receiver) >= 0)
                    onClicked: backend.projecting ? backend.endProjection() : backend.project()
                }
            }
            Rectangle {
                visible: backend.error.length > 0; Layout.fillWidth: true; implicitHeight: errorRow.implicitHeight+12
                color: Qt.alpha(theme.colors.red,.1)
                RowLayout { id: errorRow; anchors.fill: parent; anchors.margins: 6
                    Label { text: backend.error; color: theme.colors.red; wrapMode: Text.WordWrap; Layout.fillWidth: true; maximumLineCount: 3; elide: Text.ElideRight }
                    BeamButton { flat: true; text: qsTr("Dismiss"); onClicked: backend.dismissError() }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Label { text: backend.playlistName + (backend.dirty ? " *" : ""); font.weight: Font.DemiBold; Layout.fillWidth: true; elide: Text.ElideMiddle }
                BeamButton { text: qsTr("Open…"); onClicked: win.openPlaylist() }
                BeamButton { text: qsTr("Save…"); onClicked: backend.choosePlaylist("save") }
                BeamButton { text: qsTr("Add media…"); onClicked: backend.chooseFiles() }
            }
            Rectangle {
                Layout.fillWidth: true; Layout.fillHeight: true; Layout.minimumHeight: 80
                color: theme.colors.background; border.width: 1; border.color: Qt.alpha(theme.colors.foreground,.16)
                ListView {
                    id: queue; objectName: "queue"; anchors.fill: parent; anchors.margins: 1; clip: true
                    model: backend.playlist; currentIndex: backend.cueIndex
                    ScrollBar.vertical: ScrollBar {}
                    delegate: Rectangle {
                        id: row; required property int index; required property var modelData
                        width: queue.width; height: 44
                        color: index === backend.cueIndex ? theme.colors.selection : rowHover.hovered ? Qt.alpha(theme.colors.foreground,.08) : "transparent"
                        HoverHandler { id: rowHover }
                        RowLayout {
                            anchors.fill: parent; anchors.leftMargin: 8; anchors.rightMargin: 4; spacing: 4
                            Item {
                                width: 20; Layout.fillHeight: true
                                Text { anchors.centerIn: parent; text: String(row.index+1); color: theme.colors.light_foreground; font: win.font }
                                MouseArea {
                                    id: drag; objectName: "reorder"+row.index; anchors.fill: parent; cursorShape: Qt.SizeVerCursor; preventStealing: true
                                    property real originY: 0
                                    onPressed: mouse => { originY = mapToItem(queue,0,mouse.y).y }
                                    onReleased: mouse => { const target = Math.max(0,Math.min(backend.playlist.length-1,Math.floor((mapToItem(queue,0,mouse.y).y+queue.contentY)/44))); backend.move(row.index,target) }
                                    Accessible.name: qsTr("Drag to reorder")
                                }
                            }
                            IconButton { symbol: "play"; label: qsTr("Play this video"); highlighted: backend.mediaActive && row.index === backend.current; onClicked: backend.play(row.index) }
                            Item {
                                Layout.fillWidth: true; Layout.fillHeight: true
                                ColumnLayout {
                                    anchors.fill: parent; anchors.topMargin: 5; anchors.bottomMargin: 5; spacing: 2
                                    Label { text: row.modelData.title; elide: Text.ElideRight; Layout.fillWidth: true; font.weight: row.index === backend.current && backend.mediaActive ? Font.DemiBold : Font.Normal; color: row.modelData.missing ? theme.colors.red : theme.colors.foreground }
                                    Label {
                                        objectName: "castNote"+row.index
                                        text: row.modelData.missing ? qsTr("File missing · Relink in settings") : win.castNote(row.modelData) || row.modelData.path
                                        elide: Text.ElideMiddle; Layout.fillWidth: true; font.pixelSize: theme.fontSize-1
                                        color: !row.modelData.missing && row.modelData.castStatus === "failed" && !backend.localOutput ? theme.colors.red : theme.colors.light_foreground
                                    }
                                }
                                MouseArea { objectName: "cueRow"+row.index; anchors.fill: parent; onClicked: backend.cue(row.index) }
                            }
                            Label { text: backend.clock(row.modelData.duration); color: theme.colors.light_foreground; font.pixelSize: theme.fontSize-1 }
                            IconButton { symbol: "up"; label: qsTr("Move up"); enabled: row.index > 0; onClicked: backend.move(row.index,row.index-1) }
                            IconButton { symbol: "down"; label: qsTr("Move down"); enabled: row.index+1 < backend.playlist.length; onClicked: backend.move(row.index,row.index+1) }
                            IconButton { symbol: "remove"; label: qsTr("Remove from playlist"); onClicked: backend.remove(row.index) }
                        }
                    }
                }
                Column {
                    anchors.centerIn: parent; spacing: 8; visible: backend.playlist.length === 0
                    Label { anchors.horizontalCenter: parent.horizontalCenter; text: qsTr("Your next screening starts here"); font.pixelSize: theme.fontSize+1 }
                    Label { anchors.horizontalCenter: parent.horizontalCenter; text: qsTr("Drop local videos here, or choose Add media."); color: theme.colors.light_foreground }
                }
                DropArea { anchors.fill: parent; onDropped: drop => { if (drop.hasUrls) { backend.addFiles(drop.urls); drop.acceptProposedAction() } } }
            }
            RowLayout {
                Layout.fillWidth: true; spacing: 8
                Label { text: backend.totalDuration; color: theme.colors.light_foreground; Layout.fillWidth: true; elide: Text.ElideRight }
                BeamCheckBox { text: qsTr("Auto next"); checked: backend.continuous; onToggled: backend.continuous = checked }
                BeamCheckBox { text: qsTr("Repeat"); checked: backend.repeat; onToggled: backend.repeat = checked }
            }
            RowLayout {
                Layout.fillWidth: true
                Label { text: qsTr("Cue: %1").arg(win.titleAt(backend.cueIndex)); Layout.fillWidth: true; elide: Text.ElideRight; color: backend.cueItem.missing ? theme.colors.red : theme.colors.foreground }
                Label { text: qsTr("Start") }
                TextField {
                    objectName: "cueStart"; implicitWidth: 65; implicitHeight: 28; padding: 5
                    text: backend.cueItem.start !== undefined ? Number(backend.cueItem.start).toFixed(1) : "0.0"
                    color: theme.colors.foreground; font: win.font; selectByMouse: true
                    validator: DoubleValidator { bottom: 0; locale: "C" }
                    Accessible.name: qsTr("Cue start in seconds")
                    onEditingFinished: backend.setCueSetting("start",Number(text))
                    background: Rectangle { color: Qt.alpha(theme.colors.foreground,.04); border.color: Qt.alpha(theme.colors.foreground,.4) }
                }
                BeamButton { text: qsTr("Play cue"); highlighted: true; enabled: backend.cueIndex >= 0 && !backend.cueItem.missing; onClicked: backend.playCue() }
            }
            BeamSlider {
                Layout.fillWidth: true; from: 0; to: Math.max(1,backend.cueItem.duration || 0); value: backend.cueItem.start || 0
                enabled: backend.cueIndex >= 0 && backend.cueItem.duration > 0
                Accessible.name: qsTr("Private cue position"); onMoved: backend.setCueSetting("start",value)
            }
            RowLayout {
                visible: backend.previewEnabled; Layout.fillWidth: true
                Label { text: qsTr("Output preview"); color: theme.colors.light_foreground; Layout.fillWidth: true }
                BeamComboBox {
                    objectName: "previewMode"; implicitWidth: 240
                    model: [qsTr("Low · 1–2 fps"), qsTr("Smooth · up to 12 fps")]
                    currentIndex: backend.previewMode === "smooth" ? 1 : 0
                    Accessible.name: qsTr("Output preview refresh rate")
                    onActivated: backend.previewMode = currentIndex === 1 ? "smooth" : "low"
                }
            }
            RowLayout {
                visible: backend.previewEnabled; Layout.fillWidth: true; Layout.preferredHeight: visible ? 140 : 0; Layout.maximumHeight: 140; spacing: 8
                Rectangle {
                    Layout.fillWidth: true; Layout.fillHeight: true; color: "black"
                    Image {
                        anchors.fill: parent; anchors.margins: 2; fillMode: Image.PreserveAspectFit; cache: false; sourceSize: Qt.size(640,360)
                        source: !backend.projecting || backend.blackout ? "" : !backend.mediaActive && !backend.testing ? (backend.placeholder.length ? "file://"+backend.placeholder : "") : backend.livePreview
                    }
                    Label { anchors.top: parent.top; anchors.left: parent.left; padding: 5; text: qsTr("Output · %1").arg(backend.outputState); color: "white"; background: Rectangle { color: "#cc000000" } }
                    Label { anchors.centerIn: parent; width: parent.width-16; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap; text: backend.projecting && backend.mediaActive && !backend.blackout && !backend.livePreview.length ? backend.previewMessage : ""; color: "white" }
                }
                Rectangle {
                    Layout.fillWidth: true; Layout.fillHeight: true; color: "black"
                    Image { anchors.fill: parent; anchors.margins: 2; fillMode: Image.PreserveAspectFit; cache: false; source: backend.cuePreview }
                    Label { anchors.top: parent.top; anchors.left: parent.left; padding: 5; text: qsTr("Private cue · %1").arg(backend.clock(backend.cueItem.start || 0)); color: "white"; background: Rectangle { color: "#cc000000" } }
                    Label { anchors.centerIn: parent; visible: !backend.cuePreview.length; text: qsTr("Cue frame unavailable / loading"); color: "white"; width: parent.width-16; wrapMode: Text.WordWrap; horizontalAlignment: Text.AlignHCenter }
                }
            }
            Rectangle { Layout.fillWidth: true; height: 1; color: Qt.alpha(theme.colors.foreground,.12) }
            RowLayout {
                Layout.fillWidth: true
                Label { text: qsTr("Live: %1").arg(win.titleAt(backend.current)); font.weight: Font.DemiBold; elide: Text.ElideRight; Layout.fillWidth: true }
                Label { text: backend.outputState; color: backend.blackout ? theme.colors.red : theme.colors.light_foreground }
                BeamComboBox {
                    visible: backend.localOutput; model: ["0.5×","0.75×","1×","1.25×","1.5×","2×"]; property var speeds: [.5,.75,1,1.25,1.5,2]
                    currentIndex: speeds.indexOf(backend.speed); implicitWidth: 78; Accessible.name: qsTr("Playback speed"); onActivated: backend.speed = speeds[currentIndex]
                }
            }
            RowLayout {
                Layout.fillWidth: true; spacing: 8
                Label { text: backend.clock(timeline.pressed ? timeline.value : backend.position); color: theme.colors.light_foreground }
                BeamSlider { id: timeline; Layout.fillWidth: true; from: 0; to: Math.max(1,backend.duration); value: backend.position; enabled: backend.mediaActive && backend.duration > 0; Accessible.name: qsTr("Playback position"); onPressedChanged: if (!pressed) backend.seek(value) }
                Label { text: backend.clock(backend.duration-backend.position) + " / " + backend.clock(backend.duration); color: theme.colors.light_foreground }
            }
            RowLayout {
                Layout.fillWidth: true; spacing: 8
                IconButton { symbol: "previous"; label: qsTr("Previous video"); enabled: backend.playlist.length > 0; onClicked: backend.previous() }
                IconButton { symbol: backend.playing ? "pause" : "play"; label: backend.playing ? qsTr("Pause") : qsTr("Play"); highlighted: true; enabled: backend.playlist.length > 0; onClicked: backend.togglePause() }
                IconButton { symbol: "next"; label: qsTr("Next video"); enabled: backend.playlist.length > 0; onClicked: backend.next() }
                IconButton { symbol: "stop"; label: backend.localOutput ? qsTr("Stop to standby") : qsTr("Stop"); enabled: backend.mediaActive || backend.testing; onClicked: backend.stop() }
                Item { Layout.fillWidth: true }
                // Fixed-volume receivers are adjusted with the TV remote; Beam sends nothing.
                IconButton { symbol: backend.muted ? "muted" : "volume"; label: backend.volumeFixed ? qsTr("Volume is set with the TV remote") : backend.muted ? qsTr("Unmute") : qsTr("Mute"); enabled: !backend.volumeFixed; onClicked: backend.muted = !backend.muted }
                BeamSlider { objectName: "masterVolume"; from: 0; to: 100; value: backend.volume; enabled: !backend.volumeFixed; Layout.preferredWidth: 100; Accessible.name: qsTr("Master volume"); onMoved: backend.volume = Math.round(value) }
                Label { text: backend.volumeFixed ? qsTr("TV") : (translator.language, backend.volume.toLocaleString(Qt.locale(),'f',0)) + "%"; Layout.preferredWidth: 42; color: theme.colors.light_foreground }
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
        Rectangle { visible: section.divided; Layout.fillWidth: true; Layout.bottomMargin: 10; implicitHeight: 1; color: Qt.alpha(theme.colors.foreground,.12) }
        Label { text: section.title; font.weight: Font.DemiBold; Layout.fillWidth: true; elide: Text.ElideRight }
        Label {
            visible: section.note.length > 0; text: section.note; Layout.fillWidth: true; Layout.bottomMargin: 2
            wrapMode: Text.WordWrap; color: theme.colors.light_foreground; font.pixelSize: theme.fontSize-1; lineHeight: 1.15
        }
    }
    component FieldLabel: Label { color: theme.colors.light_foreground; Layout.alignment: Qt.AlignVCenter; Layout.rightMargin: 4 }
    Drawer {
        id: settings; objectName: "settings"; edge: Qt.RightEdge; width: Math.min(440,win.width-40); height: win.height; padding: 16; leftPadding: 20; rightPadding: 16; topPadding: 14; bottomPadding: 16
        background: Rectangle {
            color: theme.colors.background
            Rectangle { width: 1; height: parent.height; color: Qt.alpha(theme.colors.foreground,.24) }
        }
        Overlay.modal: Rectangle { color: win.modalScrim }
        contentItem: ColumnLayout {
            spacing: 0
            RowLayout {
                Layout.fillWidth: true; Layout.bottomMargin: 12; spacing: 8
                Label { text: qsTr("Settings"); font.pixelSize: theme.fontSize+2; font.weight: Font.DemiBold; Layout.fillWidth: true; elide: Text.ElideRight }
                BeamButton { flat: true; text: qsTr("Close"); onClicked: settings.close() }
            }
            Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Qt.alpha(theme.colors.foreground,.12) }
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
                            // Mirrors the playlist's selected-row colour so it is clear which cue is being edited.
                            Layout.fillWidth: true; implicitHeight: 32
                            color: backend.cueIndex >= 0 ? theme.colors.selection : Qt.alpha(theme.colors.foreground,.04)
                            Label {
                                anchors.fill: parent; leftPadding: 10; rightPadding: 10; verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight
                                text: backend.cueIndex >= 0 ? String(backend.cueIndex+1) + "  " + win.titleAt(backend.cueIndex) : win.titleAt(backend.cueIndex)
                                font.weight: backend.cueIndex >= 0 ? Font.DemiBold : Font.Normal
                                color: backend.cueItem.missing ? theme.colors.red : backend.cueIndex >= 0 ? theme.colors.foreground : theme.colors.light_foreground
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
                                BeamCheckBox { text: qsTr("Inherit master volume"); enabled: !backend.volumeFixed; checked: backend.cueItem.volume === undefined || backend.cueItem.volume < 0; onToggled: backend.setCueSetting("volume",checked ? -1 : backend.volume) }
                                RowLayout {
                                    Layout.fillWidth: true; spacing: 8
                                    BeamSlider { Layout.fillWidth: true; leftPadding: 0; from: 0; to: 100; value: Math.max(0,backend.cueItem.volume || 0); enabled: !backend.volumeFixed && backend.cueItem.volume >= 0; onMoved: backend.setCueSetting("volume",Math.round(value)); Accessible.name: qsTr("Cue volume override") }
                                    Label { text: backend.cueItem.volume >= 0 ? backend.cueItem.volume + "%" : qsTr("Master"); color: theme.colors.light_foreground; horizontalAlignment: Text.AlignRight; Layout.minimumWidth: 42 }
                                }
                            }
                        }
                        Label {
                            visible: !backend.localOutput; Layout.fillWidth: true; wrapMode: Text.WordWrap
                            text: qsTr("Chromecast chooses the video’s audio, subtitles and aspect. Stop uses the receiver’s idle screen.") + (backend.cueItem.castStatus && !["ok","unknown"].includes(backend.cueItem.castStatus) ? " " + qsTr("This video is converted to a Chromecast-ready copy before playing; the original is untouched.") : "") + (backend.volumeFixed ? " " + qsTr("This receiver’s volume is set with the TV remote.") : "")
                            color: theme.colors.light_foreground; font.pixelSize: theme.fontSize-1
                        }
                        Flow {
                            Layout.fillWidth: true; Layout.topMargin: 2; spacing: 8
                            BeamButton {
                                objectName: "prepareCue"
                                visible: !backend.localOutput && ["needed","failed","queued","preparing"].includes(backend.cueItem.castStatus)
                                text: ["queued","preparing"].includes(backend.cueItem.castStatus) ? qsTr("Cancel preparing") : qsTr("Prepare for Chromecast")
                                onClicked: ["queued","preparing"].includes(backend.cueItem.castStatus) ? backend.cancelCastPrep(backend.cueIndex) : backend.prepareForCast(backend.cueIndex)
                            }
                            BeamButton { text: qsTr("Relink cue…"); enabled: backend.cueIndex >= 0; onClicked: backend.choosePlaylist("relink") }
                            BeamButton { text: qsTr("Reset cue settings"); enabled: backend.cueIndex >= 0; onClicked: backend.resetCueSettings() }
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
                            BeamButton { text: qsTr("Refresh devices"); onClicked: backend.refreshAudioDevices() }
                        }
                        BeamCheckBox { text: qsTr("Audio continues during blackout"); checked: backend.blackoutAudio; onToggled: backend.blackoutAudio = checked }
                    }

                    SettingsSection {
                        visible: backend.localOutput; title: qsTr("Display setup")
                        note: qsTr("Connect the intended display, choose its connector, then Start projection. Display loss closes output; reconnect and restart explicitly.")
                        Flow {
                            Layout.fillWidth: true; spacing: 8
                            BeamButton { text: qsTr("Identify displays"); onClicked: backend.identifyDisplays() }
                            BeamButton { text: backend.testing ? qsTr("Return to standby") : qsTr("Test pattern"); enabled: backend.ready && !backend.mediaActive; onClicked: backend.testing ? backend.stop() : backend.testPattern() }
                        }
                    }

                    SettingsSection {
                        visible: backend.localOutput; title: qsTr("Standby image")
                        RowLayout {
                            Layout.fillWidth: true; spacing: 10
                            Rectangle {
                                // What the audience sees between videos.
                                implicitWidth: 64; implicitHeight: 36; color: "black"
                                border.width: 1; border.color: Qt.alpha(theme.colors.foreground,.24)
                                Image { anchors.fill: parent; anchors.margins: 1; fillMode: Image.PreserveAspectCrop; asynchronous: true; sourceSize: Qt.size(128,72); source: backend.placeholder.length ? "file://"+backend.placeholder : "" }
                            }
                            Label { Layout.fillWidth: true; elide: Text.ElideMiddle; text: backend.placeholder.length ? backend.placeholder.split("/").pop() : qsTr("Black screen") }
                        }
                        Flow {
                            Layout.fillWidth: true; spacing: 8
                            BeamButton { text: qsTr("Choose image…"); onClicked: backend.chooseFiles(true) }
                            BeamButton { text: qsTr("Use black"); visible: backend.placeholder.length > 0; onClicked: backend.clearPlaceholder() }
                        }
                    }

                    SettingsSection {
                        title: qsTr("Playlist")
                        Flow {
                            Layout.fillWidth: true; spacing: 8
                            BeamButton { text: qsTr("Import M3U…"); onClicked: win.openPlaylist() }
                            BeamButton { text: qsTr("Export M3U…"); onClicked: backend.choosePlaylist("export") }
                            BeamButton { text: qsTr("Shuffle"); onClicked: backend.shuffle() }
                            BeamButton { visible: !backend.localOutput; text: qsTr("Prepare all for Chromecast"); enabled: win.castPending(); onClicked: backend.prepareAllForCast() }
                        }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true; Layout.bottomMargin: 8; spacing: 10
                        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Qt.alpha(theme.colors.foreground,.12) }
                        BeamButton { text: qsTr("Keyboard shortcuts") + "  ?"; onClicked: help.open() }
                    }
                }
            }
        }
    }
    Popup {
        Overlay.modal: Rectangle { color: win.modalScrim }
        id: discard; anchors.centerIn: parent; width: Math.min(460,win.width-48); modal: true; focus: true; padding: 16
        background: Rectangle { color: theme.colors.background; border.color: Qt.alpha(theme.colors.foreground,.4) }
        ColumnLayout { anchors.fill: parent; Label { text: qsTr("Unsaved playlist changes"); font.weight: Font.DemiBold } Label { Layout.fillWidth: true; wrapMode: Text.WordWrap; text: qsTr("Save first, or discard changes when opening another playlist.") } RowLayout { BeamButton { text: qsTr("Save…"); onClicked: { discard.close(); backend.choosePlaylist("save") } } BeamButton { text: qsTr("Discard and open…"); onClicked: { discard.close(); backend.choosePlaylist("open-discard") } } BeamButton { text: qsTr("Cancel"); onClicked: discard.close() } } }
    }
    Popup {
        Overlay.modal: Rectangle { color: win.modalScrim }
        id: quitConfirm; objectName: "quitConfirm"; anchors.centerIn: parent; width: Math.min(460,win.width-48); modal: true; focus: true; padding: 16
        background: Rectangle { color: theme.colors.background; border.color: Qt.alpha(theme.colors.foreground,.4) }
        ColumnLayout { anchors.fill: parent; Label { text: qsTr("Save named playlist before quitting?") } Label { Layout.fillWidth: true; wrapMode: Text.WordWrap; text: qsTr("Session recovery is saved automatically. The named playlist has unsaved changes.") } RowLayout { BeamButton { text: qsTr("Save…"); onClicked: { quitConfirm.close(); backend.choosePlaylist("save") } } BeamButton { objectName: "quitWithoutSaving"; text: qsTr("Quit"); onClicked: { win.allowClose = true; quitConfirm.close(); win.close() } } BeamButton { text: qsTr("Cancel"); onClicked: quitConfirm.close() } } }
    }
    Popup {
        Overlay.modal: Rectangle { color: win.modalScrim }
        id: help; objectName: "shortcuts"; anchors.centerIn: parent; width: Math.min(500,win.width-48); modal: true; focus: true; padding: 16
        background: Rectangle { color: theme.colors.background; border.color: Qt.alpha(theme.colors.foreground,.4) }
        ColumnLayout { anchors.fill: parent; spacing: 8
            Label { text: qsTr("Keyboard shortcuts"); font.pixelSize: theme.fontSize+2 }
            Label { text: qsTr("Space    Play / pause\nB    Toggle blackout\nS / Esc    Stop to standby\nLeft / Right    Seek 5 seconds\nCtrl + Left / Right    Previous / next\nM    Mute / unmute\nCtrl + O    Add media\n?    Show shortcuts\nQ    Quit and close output"); lineHeight: 1.6 }
            BeamButton { text: qsTr("Close"); onClicked: help.close() }
        }
    }
}
