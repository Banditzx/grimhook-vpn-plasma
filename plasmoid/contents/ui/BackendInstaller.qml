import QtQuick

Item {
    id: installer
    width: 0
    height: 0
    property bool busy: false
    property bool success: false
    property string message: ""
    property bool chooseFile: false
    signal installed()
    function start(localFile) {
        if (busy) return
        chooseFile = localFile
        busy = true
        success = false
        message = "Запускаем установку…"
        if (runner.status === Loader.Ready) runner.item.execute(false, chooseFile)
        else runner.active = true
    }
    Loader {
        id: runner
        active: false
        source: "InstallerRunner.qml"
        onLoaded: {
            item.scriptPath = Qt.resolvedUrl("../installer/install-backend.py")
            item.execute(false, installer.chooseFile)
        }
        onStatusChanged: {
            if (status === Loader.Error) {
                installer.busy = false
                installer.message = "Не найден компонент Plasma5Support. Установи plasma5support или используй инструкцию."
            }
        }
    }
    Connections {
        target: runner.item
        function onResult(data) {
            installer.busy = data.running === true
            installer.success = data.success === true
            installer.message = data.message || ""
            if (installer.success) installer.installed()
        }
    }
    Timer {
        interval: 1500
        repeat: true
        running: installer.busy && runner.status === Loader.Ready
        onTriggered: runner.item.execute(true, false)
    }
}
