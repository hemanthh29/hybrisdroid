import QtQuick 2.6
import Sailfish.Silica 1.0
import Nemo.DBus 2.0

Page {
    id: root

    property bool running: false
    property bool cameraAndroid: false
    property bool startOnBoot: false
    property string refreshMode: "dynamic"
    property string displayScale: "auto"
    property bool busy: false
    property string ramText: "—"
    property string ipText: "—"
    property string storageText: "—"
    property string deviceText: "Auto-configured"
    property int appCount: 0
    property string statusNote: ""

    DBusInterface {
        id: ctl
        bus: DBus.SystemBus
        service: "org.hybrisdroid.Control"
        path: "/org/hybrisdroid/Control"
        iface: "org.hybrisdroid.Control"
    }

    function applyRefreshMode(mode) {
        var label = (mode === "60") ? "60 Hz" : ((mode === "120") ? "120 Hz" : "Dynamic (60–120 Hz)")
        root.statusNote = "Switching to " + label + "..."
        ctl.call("SetRefreshMode", [mode], function(ok) {
            if (ok) {
                root.refreshMode = mode
                root.statusNote = "Refresh rate set to " + label
            } else {
                root.statusNote = "Failed to switch refresh rate"
            }
        }, function(err) {
            root.statusNote = "Error: " + err
        })
    }

    function applyDisplayScale(mode) {
        var label = (mode === "compact") ? "Compact" : ((mode === "larger") ? "Larger" : "Auto (device DPI)")
        root.statusNote = "Applying " + label + " scaling..."
        ctl.call("SetDisplayScale", [mode], function(ok) {
            if (ok) {
                root.displayScale = mode
                root.statusNote = "Display scaling set to " + label
            } else {
                root.statusNote = "Failed to change display scaling"
            }
        }, function(err) {
            root.statusNote = "Error: " + err
        })
    }

    function runDoctor() {
        if (busy) return
        busy = true
        statusNote = "Running health check..."
        ctl.call("RunDoctor", [], function(summary) {
            busy = false
            statusNote = summary || "Health check complete"
        }, function(err) {
            busy = false
            statusNote = "Error: " + err
        })
    }

    function refreshStatus() {
        ctl.call("GetStatus", [], function(isRunning, ram, ip, apps) {
            root.running = !!isRunning
            root.ramText = ram || "—"
            root.ipText = ip || "—"
            root.appCount = apps || 0
            ctl.call("GetStartOnBoot", [], function(enabled) {
                root.startOnBoot = !!enabled
            })
            ctl.call("GetStorageAndDevice", [], function(storage, device) {
                root.storageText = storage || "—"
                root.deviceText = device || "Auto-configured"
            })
            if (root.running) {
                ctl.call("GetCameraMode", [], function(enabled) {
                    root.cameraAndroid = !!enabled
                })
                ctl.call("GetRefreshMode", [], function(mode) {
                    var m = mode || "dynamic"
                    root.refreshMode = m
                    refreshCombo.currentIndex = (m === "60") ? 0 : ((m === "120") ? 2 : 1)
                })
                ctl.call("GetDisplayScale", [], function(mode) {
                    var s = mode || "auto"
                    root.displayScale = s
                    scaleCombo.currentIndex = (s === "compact") ? 1 : ((s === "larger") ? 2 : 0)
                })
            } else {
                root.cameraAndroid = false
            }
        }, function(err) {
            root.statusNote = "Control service unavailable"
        })
    }

    function runAction(method, note) {
        if (busy) return
        busy = true
        statusNote = note
        ctl.call(method, [], function(ok) {
            busy = false
            statusNote = ok ? "Done" : "Action failed"
            refreshTimer.restart()
        }, function(err) {
            busy = false
            statusNote = "Error: " + err
        })
    }

    Timer {
        id: refreshTimer
        interval: 800
        onTriggered: root.refreshStatus()
    }

    Timer {
        interval: 3000
        running: root.status === PageStatus.Active
        repeat: true
        onTriggered: root.refreshStatus()
    }

    Component.onCompleted: refreshStatus()

    SilicaFlickable {
        anchors.fill: parent
        contentHeight: column.height + Theme.paddingLarge

        Column {
            id: column
            width: parent.width

            PageHeader {
                title: "HybrisDroid"
            }

            TextSwitch {
                id: runtimeSwitch
                text: "Android runtime"
                description: root.running
                    ? ("Running • RAM: " + root.ramText + " • " + root.appCount + " apps")
                    : "Stopped (saves RAM & battery)"
                checked: root.running
                busy: root.busy
                onClicked: {
                    if (root.running) {
                        runAction("Stop", "Stopping HybrisDroid...")
                    } else {
                        runAction("Start", "Starting HybrisDroid...")
                    }
                }
            }

            TextSwitch {
                id: cameraSwitch
                text: "Allow Android camera access"
                description: root.cameraAndroid
                    ? "Shared via Camera2 proxy (Sailfish Camera stays ready)"
                    : "Blocked inside Android (Sailfish OS only)"
                checked: root.cameraAndroid
                enabled: root.running && !root.busy
                busy: root.busy
                onClicked: {
                    if (root.busy) return
                    var target = !root.cameraAndroid
                    root.busy = true
                    root.statusNote = target ? "Enabling Android camera access..." : "Disabling Android camera access..."
                    ctl.call("SetCameraMode", [target], function(ok) {
                        root.busy = false
                        root.statusNote = ok ? "Done" : "Camera toggle failed"
                        refreshTimer.restart()
                    }, function(err) {
                        root.busy = false
                        root.statusNote = "Error: " + err
                    })
                }
            }

            TextSwitch {
                id: bootSwitch
                text: "Start on boot"
                description: root.startOnBoot
                    ? "HybrisDroid starts automatically when the phone boots"
                    : "Manual start only (saves RAM at boot)"
                checked: root.startOnBoot
                enabled: !root.busy
                busy: root.busy
                onClicked: {
                    if (root.busy) return
                    var target = !root.startOnBoot
                    root.busy = true
                    ctl.call("SetStartOnBoot", [target], function(ok) {
                        root.busy = false
                        if (ok) {
                            root.startOnBoot = target
                            root.statusNote = target ? "Start on boot enabled" : "Start on boot disabled"
                        } else {
                            root.statusNote = "Failed to update boot setting"
                        }
                    }, function(err) {
                        root.busy = false
                        root.statusNote = "Error: " + err
                    })
                }
            }

            SectionHeader {
                text: "Status"
            }

            DetailItem {
                label: "State"
                value: root.running ? "Running" : "Stopped"
            }

            DetailItem {
                label: "Device"
                value: root.deviceText
            }

            DetailItem {
                label: "Memory use"
                value: root.running ? root.ramText : "0 MiB"
            }

            DetailItem {
                label: "Android storage"
                value: root.storageText
            }

            DetailItem {
                label: "Container IP"
                value: root.running ? root.ipText : "—"
            }

            DetailItem {
                label: "Synced apps"
                value: root.appCount > 0 ? String(root.appCount) : "—"
            }

            SectionHeader {
                text: "Android"
            }

            ComboBox {
                id: refreshCombo
                label: "Refresh rate"
                enabled: root.running && !root.busy
                currentIndex: (root.refreshMode === "60") ? 0 : ((root.refreshMode === "120") ? 2 : 1)
                description: root.refreshMode === "60"
                    ? "Locked 60 Hz • saves battery"
                    : (root.refreshMode === "120"
                        ? "Locked 120 Hz • maximum smoothness"
                        : "Dynamic 60–120 Hz • balanced (recommended)")
                menu: ContextMenu {
                    MenuItem {
                        text: "60 Hz (Battery)"
                        onClicked: root.applyRefreshMode("60")
                    }
                    MenuItem {
                        text: "Dynamic (60–120 Hz)"
                        onClicked: root.applyRefreshMode("dynamic")
                    }
                    MenuItem {
                        text: "120 Hz (Always smooth)"
                        onClicked: root.applyRefreshMode("120")
                    }
                }
            }

            ComboBox {
                id: scaleCombo
                label: "Display scaling"
                enabled: root.running && !root.busy
                currentIndex: (root.displayScale === "compact") ? 1 : ((root.displayScale === "larger") ? 2 : 0)
                description: "Adjusts Android app density (auto-detected from Sailfish OS)"
                menu: ContextMenu {
                    MenuItem {
                        text: "Auto (device DPI)"
                        onClicked: root.applyDisplayScale("auto")
                    }
                    MenuItem {
                        text: "Compact"
                        onClicked: root.applyDisplayScale("compact")
                    }
                    MenuItem {
                        text: "Larger"
                        onClicked: root.applyDisplayScale("larger")
                    }
                }
            }

            ButtonLayout {
                rowSpacing: Theme.paddingSmall
                Button {
                    text: "Android Settings"
                    enabled: root.running && !root.busy
                    onClicked: {
                        ctl.call("OpenSettings", [])
                    }
                }

                Button {
                    text: "Restart runtime"
                    enabled: root.running && !root.busy
                    onClicked: runAction("Restart", "Restarting HybrisDroid...")
                }
            }

            SectionHeader {
                text: "Sailfish integration"
            }

            ButtonLayout {
                rowSpacing: Theme.paddingSmall
                Button {
                    text: "Sync tones"
                    enabled: root.running && !root.busy
                    onClicked: runAction("SyncTones", "Syncing Sailfish tones...")
                }

                Button {
                    text: "Sync apps"
                    enabled: root.running && !root.busy
                    onClicked: runAction("SyncApps", "Syncing app icons & entries...")
                }
            }

            Item {
                width: parent.width
                height: Theme.paddingSmall
            }

            ButtonLayout {
                preferredWidth: Theme.buttonWidthLarge
                Button {
                    text: "Run health check"
                    enabled: !root.busy
                    onClicked: root.runDoctor()
                }
            }

            Label {
                visible: root.statusNote.length > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                topPadding: Theme.paddingMedium
                bottomPadding: Theme.paddingLarge
                color: Theme.highlightColor
                font.pixelSize: Theme.fontSizeSmall
                text: root.statusNote
                wrapMode: Text.WordWrap
            }
        }
    }
}
