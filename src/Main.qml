import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// One window, two views: the plate, where a model is sliced and sent, and the
// printer, where the print is watched. Tab flips between them, and the window
// flips by itself once a print it sent has started.
ApplicationWindow {
    id: app
    objectName: "app"
    width: 1100
    height: 760
    minimumWidth: 560
    minimumHeight: 440
    visible: true
    title: view === "plate" && backend.modelName !== "" ? qsTr("%1 — Oma3dprint").arg(backend.modelName) : "Oma3dprint"
    color: theme.background

    // Every control and dialog takes its text size from here, so it all grows
    // and shrinks with the window, like each view's HUD.
    readonly property real ui: Math.max(0.6, Math.min(1.8, Math.min(width / 1100, height / 760)))
    font.pixelSize: Math.max(11, Math.round(15 * ui))

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    // "plate" or "printer".
    property string view: startOnPrinter ? "printer" : "plate"
    readonly property bool printing: monitor.state === "PREPARE" || monitor.state === "RUNNING" || monitor.state === "PAUSE"
    // A model that came into the inbox while the printer view was showing.
    property bool modelWaiting: false

    function show(which) {
        view = which
        if (which === "plate")
            modelWaiting = false
    }

    PlateView {
        id: plateView
        objectName: "plateView"
        anchors.fill: parent
        visible: app.view === "plate"
    }

    PrinterView {
        id: printerView
        objectName: "printerView"
        anchors.fill: parent
        visible: app.view === "printer"
        topInset: app.modelWaiting ? Math.round(50 * app.ui) : 0
    }

    Shortcut {
        sequence: "Tab"
        enabled: app.view === "plate" ? plateView.keysFree : printerView.keysFree
        onActivated: {
            // Picked by hand: the window no longer chooses for itself.
            app.openingDecided = true
            app.show(app.view === "plate" ? "printer" : "plate")
        }
    }

    // Watching the print is the step after sending, so Escape goes back to
    // the plate. It never stops a print.
    Shortcut {
        sequence: "Escape"
        enabled: app.view === "printer" && printerView.escapeFree
        onActivated: {
            app.openingDecided = true
            app.show("plate")
        }
    }

    Connections {
        target: backend
        // Sent means the printer has started it: watch it.
        function onSendChanged() {
            if (backend.send === "sent")
                app.show("printer")
        }
        function onModelChanged() {
            if (app.view === "printer" && backend.model === "ready")
                app.modelWaiting = true
        }
    }

    // On opening, a print already under way and nothing new to slice means
    // the printer is what's worth seeing.
    property bool openingDecided: startOnPrinter
    Connections {
        target: monitor
        enabled: !app.openingDecided
        function onStatusChanged() {
            if (monitor.state === "")
                return
            app.openingDecided = true
            if (app.printing && backend.model === "none")
                app.show("printer")
        }
    }

    // A new model, waiting on the plate while the print is watched.
    Rectangle {
        objectName: "modelWaiting"
        visible: app.view === "printer" && app.modelWaiting
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.topMargin: Math.round(14 * app.ui)
        width: waitingLabel.implicitWidth + Math.round(28 * app.ui)
        height: waitingLabel.implicitHeight + Math.round(14 * app.ui)
        radius: theme.radius
        color: theme.accent

        Label {
            id: waitingLabel
            anchors.centerIn: parent
            text: qsTr("%1 is on the plate · Tab to slice").arg(backend.modelName)
            color: theme.accentForeground
            font.pixelSize: Math.max(11, Math.round(14 * app.ui))
        }
        TapHandler { onTapped: app.show("plate") }
        HoverHandler { cursorShape: Qt.PointingHandCursor }
    }
}
