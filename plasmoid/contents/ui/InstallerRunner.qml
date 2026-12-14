import QtQuick
import org.kde.plasma.plasma5support as Plasma5Support

// Loaded only on explicit user action. No commands run during widget startup.
Item {
    id: runner
    signal result(var data)
    property string scriptPath: ""
    property string currentCommand: ""
    function quote(value) { return "'" + value.replace(/'/g, "'\\''") + "'" }
    function execute(statusOnly, chooseFile) {
        const script = decodeURIComponent(String(scriptPath).replace(/^file:\/\//, ""))
        if (!script.startsWith("/")) {
            result({running: false, success: false, message: "Не найден установщик в пакете виджета."})
            return
        }
        currentCommand = "/usr/bin/python3 -I " + quote(script) + (statusOnly ? " --status" : chooseFile ? " --choose-file" : "")
        engine.connectSource(currentCommand)
    }
    Plasma5Support.DataSource {
        id: engine
        engine: "executable"
        connectedSources: []
        interval: 0
        onNewData: function(sourceName, data) {
            if (data["exit code"] === undefined) return
            disconnectSource(sourceName)
            try {
                runner.result(JSON.parse(data["stdout"]))
            } catch (ignored) {
                runner.result({running: false, success: false, message: "Установщик не запустился. Нужен Python 3; подробности — в инструкции."})
            }
        }
    }
}
