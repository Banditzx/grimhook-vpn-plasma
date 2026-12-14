import QtQuick
import org.kde.plasma.workspace.dbus 1.0 as DBus

// Pure QML frontend. Only Plasma's standard D-Bus module is imported.
// Network requests, parsing and Polkit stay in the per-user companion process.
QtObject {
    id: controller
    property bool initialized: false
    property bool bridgeMissing: false
    property bool available: false
    property bool running: false
    property bool verified: false
    property bool modelBusy: false
    readonly property bool busy: modelBusy || pendingId.length > 0
    property bool canCancel: false
    property bool transitioning: false
    property int latencyMs: -1
    property string lastChecked: ""
    property string state: "offline"
    property string activeId: ""
    property string error: ""
    property var profiles: []
    property var manualProfiles: []
    property var subscriptions: []
    property var protocols: []
    property string importSummary: ""
    property bool useTun: true
    property string routingMode: "all"
    property var routingRules: []
    property bool ipv4OnlyDns: true
    property string systemReachability: "unknown"
    property bool tunPresent: false
    property string engine: ""
    property string pendingId: ""
    property string actionError: ""
    property bool refreshing: false
    property var calls: []
    property double actionStarted: 0
    property int sequence: 0
    property int settling: 0
    readonly property string instanceId: "qml_" + Date.now().toString(36) + "_" + Math.random().toString(36).slice(2)
    readonly property string service: "org.grimhook.VpnClient1"
    signal changed()
    signal importSucceeded()
    signal subscriptionImported()
    signal routingPolicySaved()

    function call(method, args, success, failure) {
        // Explicit signatures avoid introspection and all IPC calls return promptly.
        const reply = DBus.SessionBus.asyncCall({
            service: service, path: "/org/grimhook/VpnClient1", iface: service,
            member: method, arguments: args, signature: args.length > 0 ? "(sss)" : ""
        })
        calls = calls.concat([reply]) // Keep the QML-owned reply alive until completion.
        let handled = false
        function finish() {
            if (handled) return
            handled = true
            reply.finished.disconnect(finish)
            calls = calls.filter(function(item) { return item !== reply })
            if (reply.isError) failure()
            else {
                try { success(JSON.parse(String(reply.value))) }
                catch (ignored) { failure() }
            }
        }
        reply.finished.connect(finish)
        if (reply.isFinished) Qt.callLater(finish)
    }
    function applySnapshot(data) {
        if (data.apiVersion !== 1) {
            initialized = true; available = false; bridgeMissing = true
            actionError = "Обнови системную часть Grimhook VPN."
            error = actionError; changed(); return
        }
        bridgeMissing = false
        const fields = ["initialized", "available", "running", "verified", "canCancel", "transitioning", "latencyMs",
            "lastChecked", "state", "activeId", "profiles", "manualProfiles", "subscriptions", "protocols", "importSummary",
            "useTun", "routingMode", "routingRules", "ipv4OnlyDns", "systemReachability", "tunPresent", "engine"]
        for (let i = 0; i < fields.length; i++) {
            const key = fields[i]
            if (data[key] !== undefined && JSON.stringify(controller[key]) !== JSON.stringify(data[key]))
                controller[key] = data[key]
        }
        modelBusy = data.busy || data.pendingRequest.length > 0
        const completed = data.completed || []
        for (let j = 0; pendingId.length > 0 && j < completed.length; j++) {
            const result = completed[j]
            if (result.id !== pendingId) continue
            pendingId = ""
            settling = 6
            actionError = result.success ? "" : result.error
            if (result.success) {
                if (result.command === "ImportUrl") importSucceeded()
                if (result.command === "ImportSubscription") subscriptionImported()
                if (result.command === "SetRoutingPolicy") routingPolicySaved()
            }
        }
        error = actionError || data.error || ""
        changed()
    }
    function unavailable() {
        initialized = true; bridgeMissing = true; available = false
        running = false; verified = false; canCancel = false; modelBusy = false
        transitioning = false; pendingId = ""; state = "offline"
        error = "Установи системную часть Grimhook VPN."
        changed()
    }
    function refresh() {
        if (refreshing) return
        refreshing = true
        call("SnapshotJson", [], function(data) {
            refreshing = false
            applySnapshot(data)
        }, function() { refreshing = false; unavailable() })
    }
    function dispatch(command, args) {
        if (!available || (busy && !(command === "Deactivate" && canCancel))) return
        const id = instanceId + "_" + (++sequence)
        pendingId = id; actionStarted = Date.now(); actionError = ""; error = ""
        changed()
        call("Dispatch", [id, command, JSON.stringify(args)], function(result) {
            if (!result.accepted && pendingId === id) {
                pendingId = ""
                actionError = result.error || "Действие отклонено."
                error = actionError; changed()
            }
            refresh()
        }, function() {
            if (pendingId === id) pendingId = ""
            actionError = "Связь с системной частью потеряна. Повтори проверку состояния."
            error = actionError; changed(); refresh()
        })
    }
    function activate(id) { if (!running && !transitioning) dispatch("Activate", [id]) }
    function deactivate() { dispatch("Deactivate", []) }
    function reconnect() { dispatch("Reconnect", []) }
    function importLink(link) { if (link.trim().length > 0) dispatch("ImportUrl", [link.trim()]) }
    function importSubscription(url) { dispatch("ImportSubscription", [url]) }
    function removeProfile(id) { dispatch("Remove", [id]) }
    function removeSubscription(id) { dispatch("RemoveSubscription", [id]) }
    function probeNow() { dispatch("ProbeNow", []) }
    function setTunMode(value) { dispatch("SetTunMode", [value]) }
    function setIpv4OnlyDns(value) { dispatch("SetIpv4OnlyDns", [value]) }
    function setRoutingPolicy(mode, rules) { dispatch("SetRoutingPolicy", [mode, rules]) }
    function testSystemNetwork() { dispatch("TestSystemNetwork", []) }
    function openProxySettings() { dispatch("OpenProxySettings", []) }
    function clearError() { actionError = ""; error = ""; changed() }

    property var serviceWatcher: DBus.DBusServiceWatcher {
        busType: DBus.BusType.Session
        watchedService: controller.service
        onRegisteredChanged: controller.refresh()
    }
    property Timer pollTimer: Timer {
        interval: controller.pendingId.length > 0 ? 120 : controller.settling > 0 ? 250 : controller.initialized ? 2500 : 250
        running: true
        repeat: true
        onTriggered: {
            if (controller.settling > 0) controller.settling--
            if (controller.pendingId.length > 0 && Date.now() - controller.actionStarted > 120000) {
                controller.pendingId = ""
                controller.actionError = "Операция не завершилась. Обнови состояние перед повторной попыткой."
            }
            controller.refresh()
        }
    }
    Component.onCompleted: refresh()
}
