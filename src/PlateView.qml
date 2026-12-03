import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import QtQuick3D as Q3D

Item {
    id: win

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property string mono: "monospace"
    // Shades of the foreground over the background, opaque so lines drawn in
    // them in 3D need no blending.
    readonly property color dim: Qt.tint(theme.background, Qt.alpha(theme.foreground, 0.55))
    readonly property color faint: Qt.tint(theme.background, Qt.alpha(theme.foreground, 0.13))
    readonly property color warning: theme.colors.red || "#e06c75"

    // The view circles the plate; it turns slowly by itself until dragged.
    property real yaw: 30
    property real tilt: 28
    property real zoom: 1
    // What the camera frames at zoom 1: the model with room around it, or the
    // whole plate when there's no model or it's nearly plate-sized.
    property real frameSize: backend.model === "ready"
        ? Math.max(90, Math.min(backend.bedSize, 2.4 * Math.max(backend.modelSize.x, backend.modelSize.y, backend.modelSize.z)))
        : backend.bedSize
    Behavior on frameSize { NumberAnimation { duration: 450; easing.type: Easing.OutCubic } }
    property bool spinning: true

    // After a slice the preview plays itself: it builds up layer by layer,
    // rests on the finished print, and starts over. Picking a layer by hand
    // pauses it; L plays or pauses.
    property bool playing: true
    property real playhead: 1
    readonly property real sweepSeconds: Math.max(1, backend.layers / 100)  // 100 layers a second
    readonly property real holdSeconds: 1.2
    onSlicedChanged: if (sliced) { playhead = 1; playing = true }
    function pickLayer(layer) {
        playing = false
        backend.previewLayer = layer
    }
    function togglePlay() {
        if (!playing)
            playhead = backend.previewLayer >= backend.layers ? 1 : backend.previewLayer
        playing = !playing
    }

    // Everything scales with the window: 1 at its opening size, smaller in a
    // tile, larger, within reason, on a big screen.
    readonly property real ui: Math.max(0.6, Math.min(1.8, Math.min(width / 1100, height / 760)))
    function px(size) {
        return Math.round(size * ui)
    }
    readonly property bool narrow: width < 760

    readonly property bool sliced: backend.slice === "ready"
    readonly property bool sending: backend.send === "uploading" || backend.send === "starting"
    readonly property bool canSlice: backend.model === "ready" && backend.engineReady && backend.slice !== "slicing"
    readonly property bool canPrint: sliced && backend.printerReady && !sending

    // Bare keys stay out of the way while a dialog has the keyboard.
    readonly property bool keysFree: win.visible && !printerDialog.opened && !settingsDialog.opened && !confirm.opened && !help.opened

    Shortcut { sequence: "?"; enabled: win.visible && !printerDialog.opened && !settingsDialog.opened; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Q"; enabled: win.keysFree; onActivated: Qt.quit() }
    Shortcut { sequence: "Space"; enabled: win.keysFree; onActivated: win.nextStep() }
    Shortcut { sequence: "E"; enabled: win.keysFree; onActivated: settingsDialog.open() }
    Shortcut { sequence: "P"; enabled: win.keysFree; onActivated: printerDialog.open() }
    Shortcut { sequence: "I"; enabled: win.keysFree; onActivated: backend.showInbox() }
    Shortcut { sequence: "R"; enabled: win.keysFree; onActivated: win.spinning = !win.spinning }
    Shortcut { sequence: "Escape"; enabled: win.keysFree && backend.slice === "slicing"; onActivated: backend.cancelSlice() }
    Shortcut { sequences: ["Up", "]"]; enabled: win.keysFree && win.sliced; onActivated: win.pickLayer(backend.previewLayer + 1) }
    Shortcut { sequences: ["Down", "["]; enabled: win.keysFree && win.sliced; onActivated: win.pickLayer(backend.previewLayer - 1) }
    Shortcut { sequence: "PgUp"; enabled: win.keysFree && win.sliced; onActivated: win.pickLayer(backend.previewLayer + 10) }
    Shortcut { sequence: "PgDown"; enabled: win.keysFree && win.sliced; onActivated: win.pickLayer(backend.previewLayer - 10) }
    Shortcut { sequence: "Home"; enabled: win.keysFree && win.sliced; onActivated: win.pickLayer(1) }
    Shortcut { sequence: "End"; enabled: win.keysFree && win.sliced; onActivated: win.pickLayer(backend.layers) }
    Shortcut { sequence: "L"; enabled: win.keysFree && win.sliced && backend.layers > 1; onActivated: win.togglePlay() }
    Shortcut { sequences: ["+", "="]; enabled: win.keysFree; onActivated: win.zoomBy(1.15) }
    Shortcut { sequence: "-"; enabled: win.keysFree; onActivated: win.zoomBy(1 / 1.15) }
    Shortcut { sequence: "0"; enabled: win.keysFree; onActivated: { win.zoom = 1; win.tilt = 28 } }

    function zoomBy(factor) {
        zoom = Math.max(0.5, Math.min(8, zoom * factor))
    }

    // Space walks the job forward: slice what's on the plate, then print it.
    function nextStep() {
        if (sliced) {
            if (!backend.printerReady)
                printerDialog.open()
            else if (canPrint)
                confirm.open()
        } else if (canSlice) {
            backend.sliceModel()
        }
    }

    function number(value, decimals) {
        // Reading the language makes a binding that shows a number re-render
        // when the language changes.
        return Number(value).toLocaleString(Qt.locale(translator.language), 'f', decimals || 0)
    }

    function duration(minutes) {
        return minutes >= 60 ? qsTr("%1 h %2 min").arg(number(Math.floor(minutes / 60))).arg(number(minutes % 60))
                             : qsTr("%1 min").arg(number(Math.max(1, minutes)))
    }

    readonly property string plateName: [qsTr("Textured PEI plate"), qsTr("Smooth PEI plate"), qsTr("Cool plate")][backend.plateType] || ""
    readonly property string spoolName: backend.slot < 0 ? qsTr("External spool") : qsTr("AMS lite slot %1").arg(number(backend.slot + 1))

    // The big word at the top: where the job stands.
    readonly property string activity: {
        if (backend.send === "uploading")
            return qsTr("Sending · %1%").arg(number(backend.uploadPercent))
        if (backend.send === "starting")
            return qsTr("Starting the print")
        if (backend.send === "sent")
            return qsTr("Printing")
        if (backend.send === "failed")
            return qsTr("Not sent")
        if (!backend.engineReady)
            return qsTr("No slicer")
        switch (backend.model) {
        case "none": return qsTr("Empty plate")
        case "loading": return qsTr("Loading")
        case "ready": break
        default: return qsTr("Can't read it")
        }
        switch (backend.slice) {
        case "slicing": return qsTr("Slicing")
        case "ready": return qsTr("Sliced")
        case "failed": return qsTr("Slicing failed")
        default: return backend.modelFits ? qsTr("Ready to slice") : qsTr("Too big")
        }
    }
    readonly property bool activityIsBad: backend.send === "failed" || backend.slice === "failed" || !backend.engineReady
                                          || (backend.model !== "none" && backend.model !== "loading" && backend.model !== "ready")
                                          || (backend.model === "ready" && !backend.modelFits)

    // Why, in a sentence, when something is wrong or there's nothing to show.
    readonly property string news: {
        if (backend.send === "failed") {
            switch (backend.sendError) {
            case "missingTool": return qsTr("Sending needs curl.")
            case "unreadable": return qsTr("Can't read %1.").arg(backend.sendDetail)
            case "uploadFailed": return qsTr("Couldn't copy the job to the printer: %1").arg(backend.sendDetail)
            case "refused": return qsTr("The printer refused the access code. Check it on the printer's screen; it changes when refreshed.")
            case "unreachable": return qsTr("Can't reach the printer at %1.").arg(backend.host)
            case "rejected": return qsTr("The printer turned the job down. %1").arg(backend.sendDetail)
            case "failed": return qsTr("The printer started the job, then stopped with error %1. Its screen says why.").arg(backend.sendDetail)
            case "notStarted": return qsTr("The printer took the job but didn't start it. It only starts prints from other apps in LAN Only mode with Developer Mode on (Settings > Network on the printer).")
            default: return qsTr("The printer has the file but didn't answer the print command. Printers on 2025 firmware or later only take print commands from other apps in LAN Only mode with Developer Mode on (Settings > Network on the printer).")
            }
        }
        if (backend.send === "sent")
            return qsTr("The printer has the job. Tab shows it printing.")
        if (!backend.engineReady)
            return qsTr("Oma3dprint slices with OrcaSlicer, and it isn't installed. Install it, or point OMA3DPRINT_ORCA_SLICER at its orca-slicer program.")
        switch (backend.model) {
        case "none": return qsTr("Export an STL or 3MF from Blender to %1 and it appears here. Press I to open the folder.").arg(backend.inbox)
        case "unreadable": return qsTr("Can't open %1.").arg(backend.modelPath)
        case "notAModel": return qsTr("%1 isn't an STL or 3MF model.").arg(backend.modelPath)
        case "empty": return qsTr("%1 has no triangles in it.").arg(backend.modelPath)
        case "missingTool": return qsTr("Reading 3MF files needs bsdtar, from libarchive.")
        }
        if (backend.model === "ready" && !backend.modelFits)
            return qsTr("The A1 prints up to %1 mm on each side. Scale the model down in Blender.").arg(number(backend.bedSize))
        if (backend.slice === "failed") {
            switch (backend.sliceError) {
            case "missingEngine": return qsTr("OrcaSlicer isn't installed.")
            case "cantWrite": return qsTr("Can't write to %1.").arg(backend.sliceDetail)
            case "wontStart": return qsTr("OrcaSlicer wouldn't start: %1").arg(backend.sliceDetail)
            case "engine": return qsTr("OrcaSlicer said: %1").arg(backend.sliceDetail)
            case "noGcode": return qsTr("The sliced file has no G-code in it.")
            case "tooBig": return qsTr("The model doesn't fit on the plate.")
            default: return qsTr("OrcaSlicer stopped with code %1.").arg(backend.sliceDetail)
            }
        }
        return ""
    }

    // In a narrow window the HUD's text stacks down the side, so the model
    // moves out from under it, beside the text or below it.
    readonly property real textWidth: Math.max(activityLabel.implicitWidth,
                                               modelNameLabel.visible ? modelNameLabel.implicitWidth : 0,
                                               modelSizeLabel.visible ? modelSizeLabel.implicitWidth : 0,
                                               summary.visible ? summary.implicitWidth : 0)
    readonly property real roomBeside: hud.width - textWidth - px(16)
    // Whichever space shows the model larger: the smaller side of each.
    readonly property bool modelBeside: narrow && Math.min(roomBeside, hud.y + bottomBand.y)
                                                  > Math.min(width, bottomBand.y - topBand.height - px(8))

    Q3D.View3D {
        id: view
        objectName: "view"
        x: win.modelBeside && !win.rightToLeft ? win.width - hud.x - win.roomBeside : 0
        y: win.narrow && !win.modelBeside ? hud.y + topBand.height + win.px(8) : 0
        width: win.modelBeside ? hud.x + win.roomBeside : win.width
        height: win.narrow ? hud.y + bottomBand.y - y : win.height

        environment: Q3D.SceneEnvironment {
            // The window shows through, and colors go out as the theme gives
            // them: tone mapping would shift the accent away from the HUD's.
            backgroundMode: Q3D.SceneEnvironment.Transparent
            tonemapMode: Q3D.SceneEnvironment.TonemapModeNone
            antialiasingMode: Q3D.SceneEnvironment.MSAA
            antialiasingQuality: Q3D.SceneEnvironment.VeryHigh
        }

        // The camera circles a point a little above the plate, framing the
        // whole plate, pulled a little lower so the HUD at the top is clear.
        Q3D.Node {
            y: Math.max(20, backend.modelSize.z / 2)
            eulerRotation.y: win.yaw

            Q3D.Node {
                eulerRotation.x: -win.tilt

                Q3D.PerspectiveCamera {
                    z: win.frameSize * 1.9 / win.zoom
                    y: -win.frameSize * 0.06 / win.zoom
                    fieldOfView: 36
                    fieldOfViewOrientation: view.width < view.height ? Q3D.PerspectiveCamera.Horizontal
                                                                     : Q3D.PerspectiveCamera.Vertical
                    clipNear: 1
                    clipFar: 10000
                }
            }
        }

        Q3D.DirectionalLight {
            eulerRotation.x: -50
            eulerRotation.y: win.yaw - 30
            brightness: 1.1
        }
        Q3D.DirectionalLight {
            eulerRotation.x: -20
            eulerRotation.y: win.yaw + 150
            brightness: 0.35
        }

        // The A1's plate, with a line every 16 mm.
        Q3D.Model {
            geometry: backend.bed
            materials: Q3D.CustomMaterial {
                shadingMode: Q3D.CustomMaterial.Unshaded
                vertexShader: "qrc:/shaders/flat.vert"
                fragmentShader: "qrc:/shaders/flat.frag"
                property color lineColor: Qt.tint(theme.background, Qt.alpha(theme.foreground, 0.2))
            }
        }

        // The model as it will sit on the plate, until there's a slice.
        Q3D.Model {
            objectName: "meshModel"
            geometry: backend.mesh
            visible: backend.model === "ready" && !win.sliced
            materials: Q3D.PrincipledMaterial {
                baseColor: backend.modelFits ? Qt.tint(theme.background, Qt.alpha(theme.accent, 0.85)) : win.warning
                roughness: 0.6
                metalness: 0
                opacity: backend.slice === "slicing" ? 0.5 : 1
            }
        }

        // The sliced toolpath, filled up to the layer being looked at; the
        // outer wall above it is drawn faintly.
        Q3D.Model {
            objectName: "toolpathModel"
            geometry: backend.toolpath
            visible: win.sliced
            materials: Q3D.CustomMaterial {
                shadingMode: Q3D.CustomMaterial.Unshaded
                vertexShader: "qrc:/shaders/toolpath.vert"
                fragmentShader: "qrc:/shaders/toolpath.frag"
                property real cutoff: backend.previewHeight
                property real band: backend.layerHeight * 1.01
                property real ghostStep: Math.max(backend.layerHeight,
                                                  Math.round(Math.max(1, backend.modelSize.z) / 40 / backend.layerHeight) * backend.layerHeight)
                property color fillColor: theme.accent
                property color ghostColor: Qt.tint(theme.background, Qt.alpha(theme.accent, 0.5))
                property color hotColor: theme.foreground
                property color backColor: theme.background
            }
        }

        FrameAnimation {
            running: win.visible && win.playing && win.sliced && backend.layers > 1
            onTriggered: {
                const rate = backend.layers / win.sweepSeconds
                win.playhead += frameTime * rate
                if (win.playhead > backend.layers + win.holdSeconds * rate)
                    win.playhead = 1
                backend.previewLayer = Math.min(backend.layers, Math.floor(win.playhead))
            }
        }

        FrameAnimation {
            running: win.visible && win.spinning && !turn.active && backend.model === "ready"
            onTriggered: win.yaw = (win.yaw + frameTime * 8) % 360
        }

        DragHandler {
            id: turn
            target: null
            property real startYaw
            property real startTilt
            onActiveChanged: if (active) { startYaw = win.yaw; startTilt = win.tilt; win.spinning = false }
            onTranslationChanged: if (active) {
                win.yaw = startYaw - translation.x * 0.4
                win.tilt = Math.max(-5, Math.min(88, startTilt + translation.y * 0.3))
            }
        }

        WheelHandler {
            onWheel: (wheel) => win.zoomBy(wheel.angleDelta.y > 0 ? 1.1 : 1 / 1.1)
        }

        // A touchpad pinch zooms too.
        PinchHandler {
            target: null
            property real startZoom: 1
            onActiveChanged: if (active) startZoom = win.zoom
            onActiveScaleChanged: if (active) win.zoom = Math.max(0.5, Math.min(8, startZoom * activeScale))
        }
    }

    // The HUD over the view. Right-to-left languages mirror it.
    Item {
        id: hud
        anchors.fill: parent
        anchors.margins: win.px(28)
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        // Corner marks, the same in either direction.
        component Bracket: Item {
            LayoutMirroring.enabled: false
            width: win.px(22)
            height: win.px(22)
            Rectangle { width: parent.width; height: Math.max(1, win.px(2)); color: theme.accent }
            Rectangle { width: Math.max(1, win.px(2)); height: parent.height; color: theme.accent }
        }
        Bracket { anchors.left: parent.left; anchors.top: parent.top; anchors.margins: -win.px(14) }
        Bracket { anchors.right: parent.right; anchors.top: parent.top; anchors.margins: -win.px(14); rotation: 90 }
        Bracket { anchors.right: parent.right; anchors.bottom: parent.bottom; anchors.margins: -win.px(14); rotation: 180 }
        Bracket { anchors.left: parent.left; anchors.bottom: parent.bottom; anchors.margins: -win.px(14); rotation: 270 }

        component Caption: Label {
            // Written left to right; mirroring flips it for Arabic and Hebrew.
            horizontalAlignment: Text.AlignLeft
            color: win.dim
            font.family: win.mono
            font.pixelSize: Math.max(10, win.px(12))
            font.letterSpacing: Math.max(1, win.px(2))
            font.capitalization: Font.AllUppercase
        }

        // A line of the settings summary: its value, which opens the
        // settings when clicked. Its name is a Caption in the column beside it.
        component SettingValue: Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignLeft
            color: theme.foreground
            font.pixelSize: Math.max(12, win.px(15))
            elide: Text.ElideRight
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: settingsDialog.open()
            }
        }

        GridLayout {
            id: topBand
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            columns: win.narrow ? 1 : 2
            columnSpacing: win.px(24)
            rowSpacing: win.px(14)

            ColumnLayout {
                Layout.fillWidth: true
                Layout.preferredWidth: 0
                Layout.alignment: Qt.AlignTop
                spacing: win.px(6)

                Label {
                    id: activityLabel
                    objectName: "activity"
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignLeft
                    text: win.activity
                    color: win.activityIsBad ? win.warning : theme.accent
                    font.family: win.mono
                    font.pixelSize: win.px(win.narrow ? 26 : 34)
                    font.bold: true
                    font.letterSpacing: Math.max(1, win.px(1))
                    font.capitalization: Font.AllUppercase
                    wrapMode: Text.Wrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                }
                Label {
                    id: modelNameLabel
                    objectName: "modelName"
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignLeft
                    text: backend.modelName
                    visible: text !== "" && backend.model !== "none"
                    color: theme.foreground
                    font.pixelSize: win.px(22)
                    elide: Text.ElideMiddle
                }
                Caption {
                    id: modelSizeLabel
                    objectName: "modelSize"
                    visible: backend.model === "ready"
                    text: qsTr("%1 × %2 × %3 mm").arg(win.number(backend.modelSize.x, 1))
                                                 .arg(win.number(backend.modelSize.y, 1))
                                                 .arg(win.number(backend.modelSize.z, 1))
                }
            }

            // How it will be sliced, as a short spec sheet: a name and its
            // value on each line, which reads the same in a tile as full
            // screen. A click on any of it, or E, changes it.
            GridLayout {
                id: summary
                objectName: "settingsSummary"
                Layout.alignment: Qt.AlignTop | (win.narrow ? Qt.AlignLeft : Qt.AlignRight)
                Layout.preferredWidth: win.narrow ? Math.min(topBand.width, win.px(420)) : win.px(320)
                Layout.maximumWidth: Layout.preferredWidth
                visible: backend.engineReady
                columns: 2
                columnSpacing: win.px(16)
                rowSpacing: win.px(7)

                Caption { text: qsTr("Quality") }
                SettingValue { text: backend.qualities[backend.quality] || "—" }
                Caption { text: qsTr("Filament") }
                SettingValue { text: backend.filaments[backend.filament] || "—" }
                Caption { text: qsTr("Infill") }
                SettingValue {
                    text: backend.supports ? qsTr("%1% · with supports").arg(win.number(backend.infill))
                                           : qsTr("%1% · no supports").arg(win.number(backend.infill))
                }
                Caption { text: qsTr("Plate") }
                SettingValue { text: win.plateName }
            }
        }

        // What's wrong, or what to do, in the middle when there's news.
        Label {
            objectName: "news"
            // Low on the plate, clear of the model standing in its middle.
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: bottomBand.top
            anchors.bottomMargin: win.px(24)
            width: Math.min(parent.width - win.px(28), win.px(560))
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            text: win.news
            visible: text !== ""
            color: win.activityIsBad ? win.warning : win.dim
            font.family: win.mono
            font.pixelSize: Math.max(11, win.px(15))
            // Legible over the plate's grid.
            style: Text.Outline
            styleColor: theme.background
        }

        ColumnLayout {
            id: bottomBand
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            spacing: win.px(10)

            // The slice's numbers, and the layer the preview is filled to.
            RowLayout {
                visible: win.sliced
                spacing: win.px(18)

                Label {
                    objectName: "printTime"
                    text: backend.printMinutes > 0 ? win.duration(backend.printMinutes) : "—"
                    color: theme.foreground
                    font.family: win.mono
                    font.pixelSize: win.px(36)
                    font.bold: true
                }
                Caption {
                    objectName: "grams"
                    Layout.alignment: Qt.AlignBaseline
                    visible: backend.filamentGrams > 0
                    text: qsTr("%1 g").arg(win.number(backend.filamentGrams, 1))
                }
                Item { Layout.fillWidth: true }
                Caption {
                    objectName: "layer"
                    Layout.alignment: Qt.AlignBaseline
                    text: qsTr("Layer %1 of %2").arg(win.number(backend.previewLayer)).arg(win.number(backend.layers))
                }
                Caption {
                    objectName: "playToggle"
                    Layout.alignment: Qt.AlignBaseline
                    visible: backend.layers > 1
                    text: win.playing ? qsTr("Pause") : qsTr("Play")
                    color: theme.accent
                    TapHandler { onTapped: win.togglePlay() }
                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                }
            }

            Slider {
                objectName: "layerSlider"
                Layout.fillWidth: true
                visible: win.sliced && backend.layers > 1
                from: 1
                to: Math.max(1, backend.layers)
                stepSize: 1
                value: backend.previewLayer
                onMoved: win.pickLayer(Math.round(value))
                focusPolicy: Qt.NoFocus
            }

            // The slicing bar while OrcaSlicer works; it can't say how far
            // along it is, so it sweeps.
            Item {
                Layout.fillWidth: true
                Layout.preferredHeight: win.px(6)
                visible: backend.slice === "slicing" || win.sending
                clip: true
                Rectangle { anchors.fill: parent; color: win.faint }
                Rectangle {
                    visible: backend.send === "uploading"
                    width: parent.width * backend.uploadPercent / 100
                    height: parent.height
                    color: theme.accent
                }
                Rectangle {
                    id: sweep
                    visible: backend.send !== "uploading"
                    width: parent.width / 4
                    height: parent.height
                    color: theme.accent
                    NumberAnimation on x {
                        running: win.visible && (backend.slice === "slicing" || backend.send === "starting")
                        loops: Animation.Infinite
                        from: -sweep.width
                        to: sweep.parent.width
                        duration: 1400
                    }
                }
            }

            RowLayout {
                spacing: win.px(10)

                Caption {
                    objectName: "hint"
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    text: backend.printerReady ? qsTr("%1 · %2").arg(backend.host).arg(win.spoolName)
                                               : qsTr("No printer set up · P")
                }
                Button {
                    objectName: "cancelButton"
                    Layout.preferredHeight: win.px(48)
                    leftPadding: win.px(20)
                    rightPadding: win.px(20)
                    visible: backend.slice === "slicing"
                    text: qsTr("Cancel")
                    flat: true
                    Material.roundedScale: theme.radius
                    onClicked: backend.cancelSlice()
                }
                Button {
                    id: mainButton
                    objectName: "mainButton"
                    Layout.preferredHeight: win.px(48)
                    leftPadding: win.px(20)
                    rightPadding: win.px(20)
                    text: win.sliced ? qsTr("Print") : qsTr("Slice")
                    highlighted: true
                    enabled: win.sliced ? !win.sending : win.canSlice
                    Material.roundedScale: theme.radius
                    onClicked: win.nextStep()
                    // A highlighted button colors its caption by Material's own
                    // rule, not Material.foreground, so it can't read on every accent.
                    contentItem: Label {
                        text: mainButton.text
                        font: mainButton.font
                        color: mainButton.enabled ? theme.accentForeground : win.dim
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }
    }

    component Sheet: Popup {
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: win.px(28)
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection || win.faint
            radius: theme.radius
        }
    }

    // How to slice: the A1's presets, and the few things worth changing per
    // model. Each change applies at once.
    Sheet {
        id: settingsDialog
        objectName: "settingsDialog"
        width: Math.min(win.width - win.px(40), win.px(480))
        onOpened: qualityBox.forceActiveFocus()

        GridLayout {
            anchors.left: parent.left
            anchors.right: parent.right
            columns: 2
            columnSpacing: win.px(18)
            rowSpacing: win.px(10)
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                Layout.columnSpan: 2
                Layout.bottomMargin: win.px(4)
                text: qsTr("Slicing")
                font.pixelSize: win.px(22)
                font.bold: true
            }

            Label { text: qsTr("Quality") }
            ComboBox {
                Layout.preferredHeight: win.px(52)
                id: qualityBox
                objectName: "qualityBox"
                Layout.fillWidth: true
                model: backend.qualities
                currentIndex: backend.quality
                onActivated: (index) => backend.quality = index
                Material.roundedScale: theme.radius
            }

            Label { text: qsTr("Filament") }
            ComboBox {
                Layout.preferredHeight: win.px(52)
                objectName: "filamentBox"
                Layout.fillWidth: true
                model: backend.filaments
                currentIndex: backend.filament
                onActivated: (index) => backend.filament = index
                Material.roundedScale: theme.radius
            }

            Label { text: qsTr("Infill") }
            RowLayout {
                Layout.fillWidth: true
                Slider {
                    id: infillSlider
                    objectName: "infillSlider"
                    Layout.fillWidth: true
                    from: 0
                    to: 100
                    stepSize: 5
                    snapMode: Slider.SnapAlways
                    value: backend.infill
                    onMoved: backend.infill = Math.round(value)
                }
                Label {
                    Layout.preferredWidth: win.px(48)
                    horizontalAlignment: Text.AlignRight
                    text: qsTr("%1%").arg(win.number(backend.infill))
                }
            }

            Label { text: qsTr("Supports") }
            Switch {
                objectName: "supportsSwitch"
                checked: backend.supports
                onToggled: backend.supports = checked
                text: checked ? qsTr("Tree, where needed") : qsTr("None")
            }

            Label { text: qsTr("Plate") }
            ComboBox {
                Layout.preferredHeight: win.px(52)
                objectName: "plateBox"
                Layout.fillWidth: true
                model: [qsTr("Textured PEI plate"), qsTr("Smooth PEI plate"), qsTr("Cool plate")]
                currentIndex: backend.plateType
                onActivated: (index) => backend.plateType = index
                Material.roundedScale: theme.radius
            }

            Label { text: qsTr("Spool") }
            ComboBox {
                Layout.preferredHeight: win.px(52)
                objectName: "spoolBox"
                Layout.fillWidth: true
                model: [qsTr("External spool"), qsTr("AMS lite slot %1").arg(win.number(1)),
                        qsTr("AMS lite slot %1").arg(win.number(2)), qsTr("AMS lite slot %1").arg(win.number(3)),
                        qsTr("AMS lite slot %1").arg(win.number(4))]
                currentIndex: backend.slot + 1
                onActivated: (index) => backend.slot = index - 1
                Material.roundedScale: theme.radius
            }

            Button {
                Layout.columnSpan: 2
                Layout.alignment: Qt.AlignRight
                Layout.topMargin: win.px(6)
                text: qsTr("Done")
                flat: true
                Material.roundedScale: theme.radius
                onClicked: settingsDialog.close()
            }
        }
    }

    // The printer, the same three things Print HUD asks for. Plate starts
    // with Print HUD's, so this is only needed to send somewhere else.
    Sheet {
        id: printerDialog
        objectName: "printerDialog"
        width: Math.min(win.width - win.px(40), win.px(460))
        onOpened: hostField.forceActiveFocus()

        ColumnLayout {
            anchors.left: parent.left
            anchors.right: parent.right
            spacing: win.px(14)
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                text: qsTr("Printer")
                font.pixelSize: win.px(22)
                font.bold: true
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: win.dim
                text: qsTr("On the printer's screen, the network settings show its IP address and access code, and the device page shows its serial number.")
            }
            TextField {
                Layout.preferredHeight: win.px(52)
                id: hostField
                objectName: "hostField"
                Layout.fillWidth: true
                placeholderText: qsTr("IP address")
                text: backend.host
                Material.roundedScale: theme.radius
                onAccepted: serialField.forceActiveFocus()
            }
            TextField {
                Layout.preferredHeight: win.px(52)
                id: serialField
                objectName: "serialField"
                Layout.fillWidth: true
                placeholderText: qsTr("Serial number")
                text: backend.serial
                Material.roundedScale: theme.radius
                onAccepted: codeField.forceActiveFocus()
            }
            TextField {
                Layout.preferredHeight: win.px(52)
                id: codeField
                objectName: "codeField"
                Layout.fillWidth: true
                placeholderText: qsTr("Access code")
                text: backend.accessCode
                echoMode: TextInput.Password
                Material.roundedScale: theme.radius
                onAccepted: if (saveButton.enabled) saveButton.clicked()
            }
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: win.px(6)
                Item { Layout.fillWidth: true }
                Button {
                    text: qsTr("Cancel")
                    flat: true
                    Material.roundedScale: theme.radius
                    onClicked: printerDialog.close()
                }
                Button {
                    id: saveButton
                    objectName: "saveButton"
                    text: qsTr("Save")
                    highlighted: true
                    enabled: hostField.text.trim() !== "" && serialField.text.trim() !== "" && codeField.text.trim() !== ""
                    Material.roundedScale: theme.radius
                    onClicked: {
                        backend.setPrinter(hostField.text, serialField.text, codeField.text)
                        printerDialog.close()
                    }
                    contentItem: Label {
                        text: saveButton.text
                        font: saveButton.font
                        color: saveButton.enabled ? theme.accentForeground : win.dim
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }
    }

    // A print starts a hot machine moving, so it's asked once.
    Sheet {
        id: confirm
        objectName: "confirm"
        width: Math.min(win.width - win.px(40), win.px(440))

        Shortcut { sequences: ["Return", "Enter", "Space"]; enabled: confirm.opened; onActivated: confirm.accept() }

        function accept() {
            confirm.close()
            backend.printSliced()
        }

        ColumnLayout {
            anchors.left: parent.left
            anchors.right: parent.right
            spacing: win.px(12)
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                Layout.fillWidth: true
                text: qsTr("Print %1?").arg(backend.modelName)
                font.pixelSize: win.px(22)
                font.bold: true
                wrapMode: Text.Wrap
            }
            GridLayout {
                columns: 2
                columnSpacing: win.px(18)
                rowSpacing: win.px(4)
                Label { text: qsTr("Printer"); color: win.dim }
                Label { text: backend.host }
                Label { text: qsTr("Spool"); color: win.dim }
                Label { text: win.spoolName }
                Label { text: qsTr("Plate"); color: win.dim }
                Label { text: win.plateName }
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: win.dim
                text: qsTr("Make sure the plate is clear and the right filament is loaded.")
            }
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: win.px(6)
                Item { Layout.fillWidth: true }
                Button {
                    text: qsTr("Cancel")
                    flat: true
                    Material.roundedScale: theme.radius
                    onClicked: confirm.close()
                }
                Button {
                    id: printButton
                    objectName: "printButton"
                    text: qsTr("Print")
                    highlighted: true
                    Material.roundedScale: theme.radius
                    onClicked: confirm.accept()
                    contentItem: Label {
                        text: printButton.text
                        font: printButton.font
                        color: theme.accentForeground
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }
    }

    Sheet {
        id: help
        objectName: "help"
        padding: win.px(24)

        ColumnLayout {
            spacing: win.px(8)
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Repeater {
                model: [
                    { keys: "Space", action: qsTr("Slice, then print") },
                    { keys: "E", action: qsTr("Slicing settings") },
                    { keys: "↑  ↓", action: qsTr("Step through the layers") },
                    { keys: "PgUp  PgDn", action: qsTr("Ten layers at a time") },
                    { keys: "Home  End", action: qsTr("First or last layer") },
                    { keys: "L", action: qsTr("Play or pause the layers") },
                    { keys: "Esc", action: qsTr("Stop slicing") },
                    { keys: "I", action: qsTr("Open the inbox folder") },
                    { keys: "P", action: qsTr("Printer settings") },
                    { keys: qsTr("Drag"), action: qsTr("Turn the plate") },
                    { keys: "R", action: qsTr("Start or stop the turning") },
                    { keys: "+  −  0", action: qsTr("Zoom in, out, or reset") },
                    { keys: qsTr("Scroll, pinch"), action: qsTr("Zoom") },
                    { keys: "Tab", action: qsTr("Watch the print") },
                    { keys: "?", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: win.px(24)

                    Label {
                        Layout.preferredWidth: win.px(110)
                        text: modelData.keys
                        color: theme.accent
                        font.bold: true
                    }
                    Label { text: modelData.action }
                }
            }
        }
    }
}
