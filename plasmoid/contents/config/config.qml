import QtQuick
import org.kde.plasma.configuration

ConfigModel {
    ConfigCategory {
        name: "Подписки"
        icon: "folder-download"
        source: "configSubscriptions.qml"
    }
    ConfigCategory {
        name: "Серверы"
        icon: "network-server"
        source: "configServers.qml"
    }
    ConfigCategory {
        name: "Внешний вид"
        icon: "preferences-desktop-theme"
        source: "configAppearance.qml"
    }
    ConfigCategory {
        name: "Сеть"
        icon: "network-connect"
        source: "configNetwork.qml"
    }

}
