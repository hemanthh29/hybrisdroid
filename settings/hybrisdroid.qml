import QtQuick 2.6
import Sailfish.Silica 1.0
import Nemo.DBus 2.0

Page {
    id: root

    property bool running: false
    property bool cameraAndroid: false
    property bool highRefresh: true
    property bool busy: false
    property string ramText: "—"
    property string ipText: "—"
    property int appCount: 0
    property string statusNote: ""

    DBusInterface {
        id: ctl
        bus: DBus.SystemBus
        service: "org.hybrisdroid.Control"
        path: "/org/hybrisdroid/Control"
        iface: "org.hybrisdroid.Control"
    }

    function refreshStatus() {
        ctl.call("GetStatus", [], function(isRunning, ram, ip, apps) {
            root.running = !!isRunning
            root.ramText = ram || "—"
            root.ipText = ip || "—"
            root.appCount = apps || 0
            if (root.running) {
                ctl.call("GetCameraMode", [], function(enabled) {
                    root.cameraAndroid = !!enabled
                })
                ctl.call("GetRefreshRate", [], function(hz) {
                    root.highRefresh = (hz >= 90)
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
                text: "Android camera access"
                description: root.cameraAndroid
                    ? "Assigned to Android (Sailfish Camera paused)"
                    : "Assigned to Sailfish OS (auto-handoff on Camera launch)"
                checked: root.cameraAndroid
                enabled: root.running && !root.busy
                busy: root.busy
                onClicked: {
                    if (root.busy) return
                    var target = !root.cameraAndroid
                    root.busy = true
                    root.statusNote = target ? "Switching camera to Android..." : "Returning camera to Sailfish..."
                    ctl.call("SetCameraMode", [target], function(ok) {
                        root.busy = false
                        root.statusNote = ok ? "Done" : "Camera handoff failed"
                        refreshTimer.restart()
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
                label: "Memory use"
                value: root.running ? root.ramText : "0 MiB"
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

            TextSwitch {
                text: "120 Hz display"
                description: root.highRefresh
                    ? "120 Hz • smoother scrolling and animations"
                    : "60 Hz • saves battery"
                checked: root.highRefresh
                enabled: root.running && !root.busy
                onClicked: {
                    var target = root.highRefresh ? 60 : 120
                    root.statusNote = "Switching to " + target + " Hz..."
                    ctl.call("SetRefreshRate", [target], function(ok) {
                        if (ok) {
                            root.highRefresh = (target === 120)
                            root.statusNote = "Display set to " + target + " Hz"
                        } else {
                            root.statusNote = "Failed to switch refresh rate"
                        }
                    }, function(err) {
                        root.statusNote = "Error: " + err
                    })
                }
            }

            ButtonLayout {
                Button {
                    text: "Open Android Settings"
                    enabled: root.running && !root.busy
                    onClicked: {
                        ctl.call("OpenSettings", [])
                    }
                }
            }

            SectionHeader {
                text: "Sailfish integration"
            }

            ButtonLayout {
                Button {
                    text: "Sync Sailfish tones"
                    enabled: root.running && !root.busy
                    onClicked: runAction("SyncTones", "Syncing Sailfish tones...")
                }

                Button {
                    text: "Sync Android apps"
                    enabled: root.running && !root.busy
                    onClicked: runAction("SyncApps", "Syncing app icons & entries...")
                }
            }

            Label {
                visible: root.statusNote.length > 0
                x: Theme.horizontalPageMargin
                width: parent.width - 2 * Theme.horizontalPageMargin
                topPadding: Theme.paddingMedium
                color: Theme.highlightColor
                font.pixelSize: Theme.fontSizeSmall
                text: root.statusNote
                wrapMode: Text.WordWrap
            }
        }
    }
}
