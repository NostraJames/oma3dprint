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
    readonly property bool working: monitor.state === "PREPARE" || monitor.state === "RUNNING"
                                    || monitor.state === "PAUSE"
    readonly property bool stoppable: working && (monitor.connection === "online" || monitor.connection === "demo")
                                      && monitor.stopping !== "stopping"
    // Nothing left to stop: the question goes away by itself.
    onStoppableChanged: if (!stoppable) stopConfirm.close()

    // The view: the camera circles the model; it turns slowly by itself until
    // dragged.
    property real yaw: 35
    property real tilt: 24
    property real zoom: 1
    property bool spinning: true

    // The HUD scales with the window: 1 at its opening size, smaller as it
    // shrinks and larger, within reason, when it fills a big screen.
    readonly property real ui: Math.max(0.6, Math.min(1.8, Math.min(width / 1100, height / 760)))
    function px(size) {
        return Math.round(size * ui)
    }
    // A window too narrow for the readouts side by side, as a tiled one often
    // is, stacks them.
    readonly property bool narrow: width < 760

    // Bare keys stay out of the way while the settings' fields take typing.
    readonly property bool keysFree: win.visible && !settings.opened && !stopConfirm.opened
    // Escape is the window's, to go back to the plate, unless a popup is
    // open to take it.
    readonly property bool escapeFree: keysFree && !help.opened

    Shortcut { sequence: "?"; enabled: win.keysFree; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Q"; enabled: win.keysFree; onActivated: Qt.quit() }
    Shortcut { sequence: "Space"; enabled: win.keysFree; onActivated: win.spinning = !win.spinning }
    Shortcut { sequence: "K"; enabled: win.keysFree && win.stoppable && !help.opened; onActivated: stopConfirm.open() }
    Shortcut { sequence: "S"; enabled: win.keysFree; onActivated: settings.open() }
    Shortcut { sequences: ["+", "="]; enabled: win.keysFree; onActivated: win.zoomBy(1.15) }
    Shortcut { sequence: "-"; enabled: win.keysFree; onActivated: win.zoomBy(1 / 1.15) }
    Shortcut { sequence: "0"; enabled: win.keysFree; onActivated: { win.zoom = 1; win.tilt = 24 } }
    // Every watchdog key answers on screen with a short message, so you can tell it was pressed.
    property string toast: ""
    function say(text) { toast = text; toastTimer.restart() }
    Timer { id: toastTimer; interval: 2400; onTriggered: win.toast = "" }
    Shortcut {
        sequence: "P"; enabled: win.keysFree
        onActivated: {
            const resume = monitor.state === "PAUSE"
            const ok = resume ? monitor.resumePrint() : monitor.pausePrint()
            win.say(ok ? (resume ? qsTr("Resume sent") : qsTr("Pause sent")) : qsTr("Not possible right now"))
        }
    }
    Shortcut {
        sequence: "C"; enabled: win.keysFree
        onActivated: { monitor.cameraVisible = !monitor.cameraVisible; win.say(monitor.cameraVisible ? qsTr("Camera panel shown") : qsTr("Camera panel hidden")) }
    }
    Shortcut {
        sequence: "L"; enabled: win.keysFree
        onActivated: win.say(monitor.toggleChamberLight() ? qsTr("Chamber light toggled") : qsTr("Not possible right now"))
    }
    Shortcut {
        sequence: "W"; enabled: win.keysFree
        onActivated: { monitor.watching = !monitor.watching; win.say(monitor.watching ? qsTr("Watchdog on") : qsTr("Watchdog off")) }
    }
    Shortcut { sequence: "D"; enabled: win.keysFree; onActivated: { monitor.dismissAlert(); win.say(qsTr("Alert dismissed")) } }
    Shortcut { sequence: "T"; enabled: win.keysFree; onActivated: monitor.testAlert() }
    Shortcut {
        sequence: "U"; enabled: win.keysFree
        onActivated: win.say(monitor.copyRemoteLink() ? qsTr("Remote link copied") : qsTr("Remote view is off"))
    }


    readonly property bool alerting: monitor.watchLevel !== "ok"
    // Room kept at the top for a note the window shows there (a model waiting on the plate).
    property real topInset: 0


    // With no printer yet, it asks for one as soon as this view shows.
    Component.onCompleted: if (visible && monitor.connection === "setup") settings.open()
    onVisibleChanged: if (visible && monitor.connection === "setup") settings.open()

    function zoomBy(factor) {
        zoom = Math.max(0.5, Math.min(8, zoom * factor))
    }

    function number(value) {
        // Reading the language makes a binding that shows a number re-render
        // when the language changes.
        return Math.round(value).toLocaleString(Qt.locale(translator.language), 'f', 0)
    }

    // What stg_cur means, from Bambu Lab's firmware.
    function stageName(stage) {
        switch (stage) {
        case 0: return qsTr("Printing")
        case 1: return qsTr("Auto bed leveling")
        case 2: return qsTr("Heating the bed")
        case 3: return qsTr("Vibration compensation")
        case 4: return qsTr("Changing filament")
        case 5: return qsTr("Paused")
        case 6: return qsTr("Out of filament")
        case 7: return qsTr("Heating the nozzle")
        case 8: return qsTr("Calibrating extrusion")
        case 9: return qsTr("Scanning the bed")
        case 10: return qsTr("Inspecting the first layer")
        case 11: return qsTr("Identifying the build plate")
        case 12: case 18: return qsTr("Calibrating the lidar")
        case 13: return qsTr("Homing")
        case 14: return qsTr("Cleaning the nozzle")
        case 15: return qsTr("Checking the nozzle temperature")
        case 16: return qsTr("Paused by you")
        case 17: return qsTr("Front cover fell off")
        case 19: return qsTr("Calibrating the flow")
        case 20: return qsTr("Nozzle temperature fault")
        case 21: return qsTr("Bed temperature fault")
        case 22: return qsTr("Unloading filament")
        case 23: return qsTr("Skipped steps")
        case 24: return qsTr("Loading filament")
        case 25: case 31: return qsTr("Calibrating motor noise")
        case 26: return qsTr("AMS lost")
        case 27: return qsTr("Heatbreak fan too slow")
        case 28: return qsTr("Chamber temperature fault")
        case 29: return qsTr("Cooling the chamber")
        case 30: return qsTr("Paused by the G-code")
        case 32: return qsTr("Filament around the nozzle")
        case 33: return qsTr("Cutter error")
        case 34: return qsTr("First layer error")
        case 35: return qsTr("Nozzle clogged")
        default: return ""
        }
    }

    readonly property string activity: {
        const state = monitor.state
        if (monitor.connection === "setup")
            return qsTr("Not set up")
        if (monitor.connection === "connecting" && state === "")
            return qsTr("Connecting")
        if (monitor.connection === "offline")
            return qsTr("Offline")
        if (state === "")
            return qsTr("Waiting for the printer")
        if (state === "IDLE")
            return qsTr("Idle")
        if (state === "FINISH")
            return qsTr("Finished")
        if (state === "FAILED")
            return qsTr("Failed")
        if (state === "SLICING")
            return qsTr("Slicing")
        if (monitor.downloadPercent > 0)
            return qsTr("Downloading the job · %1%").arg(number(monitor.downloadPercent))
        if (monitor.downloadPercent === 0)
            return qsTr("Downloading the job")
        const named = stageName(monitor.stage)
        if (state === "PAUSE")
            return monitor.stage > 0 && named !== "" ? named : qsTr("Paused")
        if (named !== "")
            return named
        return state === "PREPARE" ? qsTr("Preparing") : qsTr("Printing")
    }

    readonly property string linkText: {
        switch (monitor.connection) {
        case "setup": return qsTr("No printer set up")
        case "demo": return qsTr("Demo")
        case "online": return qsTr("Online · %1").arg(monitor.host)
        case "connecting": return qsTr("Connecting to %1").arg(monitor.host)
        default:
            if (monitor.connectionError === "refused")
                return qsTr("The printer refused the access code. Check it on the printer's screen; it changes when refreshed.")
            if (monitor.connectionError === "lost")
                return qsTr("Lost the printer, reconnecting")
            return qsTr("Can't reach %1").arg(monitor.host)
        }
    }

    readonly property string modelText: {
        switch (monitor.model) {
        case "waiting": return qsTr("The model shows once the printer has the whole job")
        case "loading": return qsTr("Fetching the model")
        case "notOnPrinter": return qsTr("The file being printed isn't on the printer's card")
        case "downloadFailed": return qsTr("Couldn't fetch the model from the printer")
        case "missingTool": return qsTr("Fetching the model needs curl and bsdtar")
        case "noGcode": return qsTr("The printed file has no G-code to show")
        case "ready": return ""
        default:
            return monitor.connection === "online" || monitor.connection === "demo" ? qsTr("No print running") : ""
        }
    }

    // In a narrow window the readouts stack, so the model moves out from
    // under them, as on the plate: beside them in a wide tile, below them in a
    // tall one, whichever shows it larger.
    readonly property real textWidth: Math.min(hud.width * 0.5,
        Math.max(px(190), activityLabel.implicitWidth, jobLabel.visible ? jobLabel.implicitWidth : 0,
                 px(16) + linkCaption.implicitWidth))
    readonly property real roomBeside: hud.width - textWidth - px(16)
    // How tall the readouts stand when stacked above the model: the title,
    // the link and one row of gauges.
    readonly property real stackedHeight: px(26) * 1.4 + (jobLabel.visible ? px(22) * 1.4 + px(6) : 0)
                                          + px(20) + Math.max(px(8), px(12) * 1.4) + px(18) + nozzleGauge.implicitHeight
    readonly property bool modelBeside: narrow && Math.min(roomBeside, hud.y + progress.y - px(12))
                                                  > Math.min(width, progress.y - stackedHeight - px(24))

    Q3D.View3D {
        id: view
        objectName: "view"
        // As on the plate: in a big window the model sits dead centre, with
        // the readouts in the corners around it. In a narrow one it moves out
        // from under them, beside them in a wide tile, below them in a tall one.
        x: win.modelBeside && !win.rightToLeft ? win.width - hud.x - win.roomBeside : 0
        width: win.modelBeside ? hud.x + win.roomBeside : win.width
        y: win.narrow && !win.modelBeside ? hud.y + topBand.y + topBand.height + win.px(12) : 0
        height: win.narrow ? Math.max(win.px(120), hud.y + progress.y - win.px(12) - y) : win.height

        environment: Q3D.SceneEnvironment {
            // The window shows through, and colors go out as the theme gives
            // them: tone mapping would darken the background into a band and
            // shift the accent away from the HUD's.
            backgroundMode: Q3D.SceneEnvironment.Transparent
            tonemapMode: Q3D.SceneEnvironment.TonemapModeNone
            antialiasingMode: Q3D.SceneEnvironment.MSAA
            antialiasingQuality: Q3D.SceneEnvironment.VeryHigh
        }

        // The point the camera circles: halfway up the model.
        Q3D.Node {
            y: monitor.modelHeight / 2
            eulerRotation.y: win.yaw

            Q3D.Node {
                eulerRotation.x: -win.tilt

                Q3D.PerspectiveCamera {
                    z: Math.max(30, monitor.modelSpan) * 2.1 / win.zoom
                    fieldOfView: 36
                    // Frames the model by the window's narrower side.
                    fieldOfViewOrientation: view.width < view.height ? Q3D.PerspectiveCamera.Horizontal
                                                                     : Q3D.PerspectiveCamera.Vertical
                    clipNear: 1
                    clipFar: 10000
                }
            }
        }

        Q3D.Model {
            geometry: monitor.grid
            visible: monitor.model === "ready"
            materials: Q3D.PrincipledMaterial {
                lighting: Q3D.PrincipledMaterial.NoLighting
                baseColor: win.faint
            }
        }

        Q3D.Model {
            geometry: monitor.toolpath
            visible: monitor.model === "ready"
            materials: Q3D.CustomMaterial {
                shadingMode: Q3D.CustomMaterial.Unshaded
                vertexShader: "qrc:/shaders/toolpath.vert"
                fragmentShader: "qrc:/shaders/toolpath.frag"
                property real cutoff: monitor.fillHeight
                property real band: monitor.layerHeight * 1.01
                // The wireframe draws the outer wall every few millimetres,
                // forty rings up the model at most.
                property real ghostStep: Math.max(monitor.layerHeight,
                                                  Math.round(monitor.modelHeight / 40 / monitor.layerHeight) * monitor.layerHeight)
                property color fillColor: theme.accent
                property color ghostColor: Qt.tint(theme.background, Qt.alpha(theme.accent, 0.5))
                property color hotColor: theme.foreground
                property color backColor: theme.background
            }
        }

        FrameAnimation {
            running: win.visible && win.spinning && !turn.active && monitor.model === "ready"
            onTriggered: win.yaw = (win.yaw + frameTime * 14) % 360
        }

        DragHandler {
            id: turn
            target: null
            property real startYaw
            property real startTilt
            onActiveChanged: if (active) { startYaw = win.yaw; startTilt = win.tilt; win.spinning = false }
            onTranslationChanged: if (active) {
                win.yaw = startYaw - translation.x * 0.4
                win.tilt = Math.max(-90, Math.min(90, startTilt + translation.y * 0.4))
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

        // The model's own news, in the middle when there is nothing to turn.
        Label {
            objectName: "modelText"
            anchors.centerIn: parent
            width: Math.min(parent.width - win.px(56), win.px(520))
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            text: win.modelText
            visible: text !== ""
            color: win.dim
            font.family: win.mono
            font.pixelSize: win.px(15)
        }

    }

    // The HUD over the view. Right-to-left languages mirror it; the
    // Translator sets the application's layout direction.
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
            color: win.dim
            font.family: win.mono
            font.pixelSize: Math.max(10, win.px(12))
            font.letterSpacing: Math.max(1, win.px(2))
            font.capitalization: Font.AllUppercase
        }

        component Gauge: ColumnLayout {
            id: gauge
            property string caption
            property real value
            property real target
            property real ceiling
            property real barWidth: win.px(190)
            spacing: win.px(2)

            Caption { text: gauge.caption }
            RowLayout {
                spacing: win.px(6)
                Label {
                    // A dash until the printer has said anything.
                    text: monitor.state === "" ? "—" : qsTr("%1°").arg(win.number(gauge.value))
                    color: theme.foreground
                    font.family: win.mono
                    font.pixelSize: win.px(34)
                }
                Label {
                    Layout.alignment: Qt.AlignBaseline
                    visible: monitor.state !== ""
                    text: gauge.target > 0 ? qsTr("/ %1°").arg(win.number(gauge.target)) : qsTr("/ off")
                    color: win.dim
                    font.family: win.mono
                    font.pixelSize: win.px(16)
                }
            }
            Rectangle {
                Layout.preferredWidth: gauge.barWidth
                Layout.preferredHeight: Math.max(2, win.px(3))
                color: win.faint
                Rectangle {
                    // Full at the target while heating, or against the
                    // hottest it goes when the heater is off.
                    width: parent.width * Math.min(1, gauge.value / (gauge.target > 0 ? gauge.target : gauge.ceiling))
                    height: parent.height
                    color: gauge.target > 0 ? theme.accent : win.dim
                    Behavior on width { NumberAnimation { duration: 400 } }
                }
            }
        }

        // The top band: what the printer is doing, and on what, at the left;
        // the link and the temperatures at the right. It is one layout, so
        // nothing can land on anything else at any size, and a narrow window
        // stacks the two sides.
        GridLayout {
            id: topBand
            anchors.left: parent.left
            anchors.top: parent.top
            width: win.modelBeside ? win.textWidth : parent.width
            columns: win.narrow ? 1 : 2
            columnSpacing: win.px(24)
            rowSpacing: win.px(20)

            ColumnLayout {
                id: title
                Layout.fillWidth: true
                // Takes what the right side leaves, however long the job's name.
                Layout.preferredWidth: 0
                Layout.alignment: Qt.AlignTop
                spacing: win.px(6)

                Label {
                    id: activityLabel
                    objectName: "activity"
                    Layout.fillWidth: true
                    text: win.activity
                    color: monitor.state === "FAILED" || monitor.connection === "offline" ? win.warning : theme.accent
                    font.family: win.mono
                    font.pixelSize: win.px(win.narrow ? 26 : 34)
                    font.bold: true
                    font.letterSpacing: 1
                    font.capitalization: Font.AllUppercase
                    wrapMode: Text.Wrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                }
                Label {
                    id: jobLabel
                    objectName: "job"
                    Layout.fillWidth: true
                    text: monitor.jobName
                    visible: text !== ""
                    color: theme.foreground
                    font.pixelSize: win.px(22)
                    elide: Text.ElideRight
                }
            }

            ColumnLayout {
                id: side
                Layout.alignment: Qt.AlignTop | (win.narrow ? Qt.AlignLeft : Qt.AlignRight)
                spacing: win.px(18)

                RowLayout {
                    Layout.alignment: win.narrow ? Qt.AlignLeft : Qt.AlignRight
                    spacing: win.px(8)
                    Rectangle {
                        Layout.preferredWidth: win.px(8)
                        Layout.preferredHeight: win.px(8)
                        radius: width / 2
                        color: monitor.connection === "online" || monitor.connection === "demo" ? theme.accent
                             : monitor.connection === "offline" ? win.warning : win.dim
                    }
                    Caption {
                        id: linkCaption
                        objectName: "link"
                        // Long news, such as a refused access code, wraps
                        // rather than pushing the temperatures aside.
                        Layout.maximumWidth: win.narrow ? topBand.width - win.px(16) : win.px(300)
                        text: win.linkText
                        wrapMode: Text.Wrap
                    }
                }

                GridLayout {
                    id: gauges
                    // Side by side under the title when the model is below;
                    // one above the other in the column beside it.
                    readonly property bool paired: win.narrow && !win.modelBeside
                    readonly property real barWidth: paired ? Math.min(win.px(190), (hud.width - columnSpacing) / 2)
                                                            : Math.min(win.px(190), topBand.width)
                    columns: paired ? 2 : 1
                    columnSpacing: win.px(24)
                    rowSpacing: win.px(18)

                    Gauge {
                        id: nozzleGauge
                        objectName: "nozzle"
                        caption: qsTr("Nozzle")
                        value: monitor.nozzleTemp
                        target: monitor.nozzleTarget
                        ceiling: 300
                        barWidth: gauges.barWidth
                    }
                    Gauge {
                        objectName: "bed"
                        caption: qsTr("Bed")
                        value: monitor.bedTemp
                        target: monitor.bedTarget
                        ceiling: 110
                        barWidth: gauges.barWidth
                    }
                }
            }
        }

        // How far along.
        ColumnLayout {
            id: progress
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            spacing: win.px(10)

            RowLayout {
                spacing: win.px(18)
                Label {
                    objectName: "percent"
                    text: monitor.state === "" ? "—" : qsTr("%1%").arg(win.number(monitor.percent))
                    color: theme.foreground
                    font.family: win.mono
                    font.pixelSize: win.px(44)
                    font.bold: true
                }
                Item { Layout.fillWidth: true }
                GridLayout {
                    Layout.alignment: Qt.AlignBottom
                    Layout.bottomMargin: win.px(8)
                    columns: win.narrow ? 1 : 2
                    columnSpacing: win.px(18)
                    rowSpacing: win.px(4)

                Caption {
                    objectName: "layers"
                    Layout.alignment: Qt.AlignRight
                    visible: monitor.totalLayers > 0
                    text: qsTr("Layer %1 of %2").arg(win.number(monitor.layer)).arg(win.number(monitor.totalLayers))
                }
                Caption {
                    objectName: "remaining"
                    Layout.alignment: Qt.AlignRight
                    visible: win.working && monitor.remainingMinutes > 0
                    text: monitor.remainingMinutes >= 60
                          ? qsTr("%1 h %2 min left").arg(win.number(Math.floor(monitor.remainingMinutes / 60)))
                                                    .arg(win.number(monitor.remainingMinutes % 60))
                          : qsTr("%1 min left").arg(win.number(monitor.remainingMinutes))
                }
                }
            }

            Caption {
                objectName: "stopNews"
                Layout.fillWidth: true
                visible: win.working && monitor.stopping !== ""
                text: monitor.stopping === "failed" ? qsTr("The printer didn't stop. Stop it on the printer's screen.")
                                                    : qsTr("Stopping the print")
                color: win.warning
                wrapMode: Text.Wrap
            }

            // A bar cut into fifty cells, one per two percent.
            Item {
                Layout.fillWidth: true
                Layout.preferredHeight: win.px(10)

                Rectangle {
                    anchors.fill: parent
                    color: win.faint
                }
                Rectangle {
                    objectName: "progressFill"
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    width: parent.width * Math.max(0, Math.min(100, monitor.percent)) / 100
                    color: theme.accent
                    Behavior on width { NumberAnimation { duration: 500; easing.type: Easing.OutCubic } }
                }
                Repeater {
                    model: 49
                    delegate: Rectangle {
                        required property int index
                        x: (parent.width * (index + 1) / 50) - width / 2
                        width: Math.max(1, win.px(2))
                        height: parent.height
                        color: theme.background
                    }
                }
            }
        }
    }

    Popup {
        id: settings
        objectName: "settings"
        anchors.centerIn: Overlay.overlay
        width: Math.min(win.width - 80, 460)
        modal: true
        focus: true
        padding: 28
        onOpened: hostField.forceActiveFocus()
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection || win.faint
            radius: theme.radius
        }

        ColumnLayout {
            anchors.left: parent.left
            anchors.right: parent.right
            spacing: 14
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                text: qsTr("Printer")
                font.pixelSize: 22
                font.bold: true
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: win.dim
                text: qsTr("On the printer's screen, the network settings show its IP address and access code, and the device page shows its serial number.")
            }
            TextField {
                id: hostField
                objectName: "hostField"
                Layout.fillWidth: true
                placeholderText: qsTr("IP address")
                text: monitor.host
                Material.roundedScale: theme.radius
                onAccepted: serialField.forceActiveFocus()
            }
            TextField {
                id: serialField
                objectName: "serialField"
                Layout.fillWidth: true
                placeholderText: qsTr("Serial number")
                text: monitor.serial
                Material.roundedScale: theme.radius
                onAccepted: codeField.forceActiveFocus()
            }
            TextField {
                id: codeField
                objectName: "codeField"
                Layout.fillWidth: true
                placeholderText: qsTr("Access code")
                text: monitor.accessCode
                echoMode: TextInput.Password
                Material.roundedScale: theme.radius
                onAccepted: if (connectButton.enabled) connectButton.clicked()
            }
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 6
                spacing: 10

                Button {
                    objectName: "demoButton"
                    text: qsTr("Try the demo")
                    flat: true
                    Material.roundedScale: theme.radius
                    onClicked: {
                        monitor.startDemo()
                        settings.close()
                    }
                }
                Item { Layout.fillWidth: true }
                Button {
                    id: connectButton
                    objectName: "connectButton"
                    text: qsTr("Connect")
                    highlighted: true
                    enabled: hostField.text.trim() !== "" && serialField.text.trim() !== "" && codeField.text.trim() !== ""
                    Material.roundedScale: theme.radius
                    onClicked: {
                        monitor.connectPrinter(hostField.text, serialField.text, codeField.text)
                        settings.close()
                    }
                    // A highlighted button colors its caption by Material's own
                    // rule, not Material.foreground, so it can't read on every accent.
                    contentItem: Label {
                        text: connectButton.text
                        font: connectButton.font
                        color: connectButton.enabled ? theme.accentForeground : win.dim
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }
    }

    // The watchdog's word: amber for something that may pass, red for
    // something to act on, with what can be done about it.
    Rectangle {
        id: watchBanner
        objectName: "watchBanner"
        visible: win.alerting
        z: 20
        anchors.top: parent.top
        anchors.topMargin: win.px(10) + win.topInset
        anchors.horizontalCenter: parent.horizontalCenter
        width: Math.min(parent.width - win.px(24), win.px(820))
        height: bannerRow.implicitHeight + win.px(16)
        radius: theme.radius
        color: Qt.tint(theme.background, Qt.alpha(monitor.watchLevel === "alert" ? win.warning : (theme.colors.yellow || "#e5c07b"), 0.22))
        border.color: monitor.watchLevel === "alert" ? win.warning : (theme.colors.yellow || "#e5c07b")
        border.width: 1

        RowLayout {
            id: bannerRow
            anchors.fill: parent
            anchors.margins: win.px(8)
            spacing: win.px(10)
            Label {
                objectName: "watchText"
                Layout.fillWidth: true
                text: (monitor.watchLevel === "alert" ? "⚠  " : "")
                      + monitor.watchText(monitor.watchReason, monitor.watchDetail)
                wrapMode: Text.Wrap
                font.bold: true
                font.pixelSize: win.px(15)
            }
            Button {
                objectName: "pauseButton"
                visible: monitor.state === "RUNNING" || monitor.state === "PAUSE"
                enabled: monitor.connection === "online"
                text: monitor.state === "PAUSE" ? qsTr("Resume") : qsTr("Pause")
                Material.roundedScale: theme.radius
                onClicked: monitor.state === "PAUSE" ? monitor.resumePrint() : monitor.pausePrint()
            }
            Button {
                objectName: "abortButton"
                visible: win.stoppable
                text: qsTr("Stop print")
                Material.foreground: win.warning
                Material.roundedScale: theme.radius
                onClicked: stopConfirm.open()
            }
            Button {
                objectName: "dismissButton"
                visible: monitor.watchLevel === "alert"
                text: qsTr("Dismiss")
                flat: true
                Material.roundedScale: theme.radius
                onClicked: monitor.dismissAlert()
            }
        }
    }

    // Always on screen: is the watchdog watching, and is the chamber light on (the picture check needs it).
    Rectangle {
        id: watchChip
        objectName: "watchChip"
        z: 14
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.rightMargin: win.px(28)
        anchors.bottomMargin: win.px(120)
        width: chipRow.implicitWidth + win.px(20)
        height: chipRow.implicitHeight + win.px(12)
        radius: theme.radius
        color: Qt.tint(theme.background, Qt.alpha(theme.foreground, 0.06))
        border.color: monitor.watching ? (theme.colors.green || "#98c379") : win.warning
        border.width: 1
        Row {
            id: chipRow
            anchors.centerIn: parent
            spacing: win.px(16)
            // Watchdog: green while it watches, red when it is off.
            Row {
                spacing: win.px(7)
                Rectangle {
                    objectName: "watchDot"
                    width: win.px(9); height: width; radius: width / 2
                    anchors.verticalCenter: parent.verticalCenter
                    color: monitor.watching ? (theme.colors.green || "#98c379") : win.warning
                }
                Label {
                    objectName: "watchChipText"
                    font.pixelSize: win.px(12)
                    color: monitor.watching ? theme.foreground : win.dim
                    text: monitor.watching ? qsTr("Watchdog on") : qsTr("Watchdog off")
                }
            }
            // Chamber light: yellow when on, grey when off.
            Row {
                spacing: win.px(7)
                Rectangle {
                    objectName: "lightDot"
                    width: win.px(9); height: width; radius: width / 2
                    anchors.verticalCenter: parent.verticalCenter
                    color: monitor.chamberLight ? (theme.colors.yellow || "#e5c07b") : win.faint
                    border.width: monitor.chamberLight ? 0 : 1
                    border.color: win.dim
                }
                Label {
                    objectName: "lightChipText"
                    font.pixelSize: win.px(12)
                    color: monitor.chamberLight ? theme.foreground : win.dim
                    text: monitor.chamberLight ? qsTr("Light on") : qsTr("Light off")
                }
            }
        }
    }

    Rectangle {
        id: toastBox
        objectName: "toast"
        visible: win.toast !== ""
        z: 30
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: win.px(150)
        width: toastLabel.implicitWidth + win.px(32)
        height: toastLabel.implicitHeight + win.px(18)
        radius: theme.radius
        color: theme.background
        border.color: win.dim
        Label {
            id: toastLabel
            anchors.centerIn: parent
            font.bold: true
            font.pixelSize: win.px(15)
            text: win.toast
        }
    }

    // The A1's camera, on request, with what the watchdog makes of it.
    Rectangle {
        id: cameraPanel
        objectName: "cameraPanel"
        visible: monitor.cameraVisible
        z: 15
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        anchors.margins: win.px(28)
        anchors.bottomMargin: win.px(120)
        width: win.px(320)
        height: win.px(224)
        color: "black"
        border.color: win.faint
        Image {
            anchors.fill: parent
            anchors.bottomMargin: win.px(22)
            fillMode: Image.PreserveAspectFit
            cache: false
            source: monitor.cameraSerial > 0 ? "image://camera/f" + monitor.cameraSerial : ""
        }
        Label {
            anchors.centerIn: parent
            visible: !monitor.cameraLive || monitor.cameraDark
            width: parent.width - win.px(24)
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            color: win.dim
            text: !monitor.cameraLive ? qsTr("Waiting for the camera") : qsTr("Chamber light is off: press L")
        }
        Label {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: win.px(4)
            color: win.dim
            font.pixelSize: win.px(11)
            text: (monitor.watching ? qsTr("Watchdog on") : qsTr("Watchdog off"))
                  + "  ·  " + qsTr("Picture change %1%").arg(win.number(monitor.sceneChange * 100))
        }
    }

    // A stopped print can't be resumed, so it's asked once.
    Popup {
        id: stopConfirm
        objectName: "stopConfirm"
        anchors.centerIn: Overlay.overlay
        width: Math.min(win.width - 80, 420)
        modal: true
        focus: true
        padding: 24
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection || win.faint
            radius: theme.radius
        }

        function accept() {
            stopConfirm.close()
            monitor.stopPrint()
        }

        Shortcut { sequences: ["Return", "Enter"]; enabled: stopConfirm.opened; onActivated: stopConfirm.accept() }

        ColumnLayout {
            anchors.left: parent.left
            anchors.right: parent.right
            spacing: 12
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                Layout.fillWidth: true
                text: qsTr("Stop this print?")
                font.pixelSize: 22
                font.bold: true
                wrapMode: Text.Wrap
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("It can't be resumed. Press Enter to stop it, or Esc to keep printing.")
                color: win.dim
                wrapMode: Text.Wrap
            }
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 6
                Item { Layout.fillWidth: true }
                Button {
                    text: qsTr("Keep printing")
                    flat: true
                    Material.roundedScale: theme.radius
                    onClicked: stopConfirm.close()
                }
                Button {
                    objectName: "stopAccept"
                    text: qsTr("Stop print")
                    flat: true
                    Material.foreground: win.warning
                    Material.roundedScale: theme.radius
                    onClicked: stopConfirm.accept()
                }
            }
        }
    }

    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection || win.faint
            radius: theme.radius
        }

        ColumnLayout {
            spacing: 8
            // A popup is not an Item and doesn't inherit the window's
            // mirroring, so its content opts in.
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Repeater {
                model: [
                    { keys: "Space", action: qsTr("Pause or resume the turning") },
                    { keys: qsTr("Drag"), action: qsTr("Turn the model") },
                    { keys: "+  −", action: qsTr("Zoom in or out") },
                    { keys: "0", action: qsTr("Reset the view") },
                    { keys: "P", action: qsTr("Pause or resume the print") },
                    { keys: "K", action: qsTr("Stop the print") },
                    { keys: "C", action: qsTr("Show or hide the camera") },
                    { keys: "L", action: qsTr("Turn the chamber light on or off") },
                    { keys: "W", action: qsTr("Turn the watchdog on or off") },
                    { keys: "U", action: qsTr("Copy the link for looking at the camera from your phone") },
                    { keys: "D", action: qsTr("Dismiss an alert") },
                    { keys: "T", action: qsTr("Try an alert") },
                    { keys: "S", action: qsTr("Printer settings") },
                    { keys: "Tab", action: qsTr("Slice and send a model") },
                    { keys: "Esc", action: qsTr("Back to the plate") },
                    { keys: "?", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 24

                    Label {
                        Layout.preferredWidth: 72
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
