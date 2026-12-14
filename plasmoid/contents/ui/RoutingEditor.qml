import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

ColumnLayout {
    id: editor
    required property var controller
    property string draftMode: "all"
    property var draftRules: []
    property bool dirty: false
    property bool saved: false
    property bool saving: false
    readonly property bool locked: !controller.available || controller.busy || controller.running || controller.transitioning
    spacing: Kirigami.Units.smallSpacing * 2

    function reload() {
        draftMode = controller.routingMode
        if (JSON.stringify(draftRules) !== JSON.stringify(controller.routingRules))
            draftRules = JSON.parse(JSON.stringify(controller.routingRules))
    }
    function edited() { dirty = true; saved = false }
    function updateRow(index, key, value) {
        if (draftRules[index][key] === value) return
        const copy = JSON.parse(JSON.stringify(draftRules))
        copy[index][key] = value
        draftRules = copy
        edited()
    }
    Component.onCompleted: reload()
    Connections {
        target: editor.controller
        function onChanged() {
            if (!editor.dirty) editor.reload()
            if (!editor.controller.busy) editor.saving = false
        }
        function onRoutingPolicySaved() {
            editor.dirty = false
            editor.saved = true
            editor.saving = false
            editor.reload()
        }
    }
    QQC2.Label { text: "Какие ресурсы направлять через VPN"; font.bold: true }
    QQC2.ComboBox {
        objectName: "routingMode"
        Layout.fillWidth: true
        model: ["Весь трафик через VPN", "Только ресурсы из списка"]
        currentIndex: editor.draftMode === "selected" ? 1 : 0
        enabled: !editor.locked
        onActivated: { editor.draftMode = currentIndex === 1 ? "selected" : "all"; editor.edited() }
    }
    QQC2.Label {
        Layout.fillWidth: true
        text: editor.draftMode === "selected" ? "Только включённые ресурсы ниже будут идти через VPN. Всё остальное — напрямую." :
              "Через VPN будет идти весь перехваченный трафик. Сохранённый список ресурсов при этом не удаляется."
        wrapMode: Text.Wrap
        opacity: 0.75
    }
    QQC2.Label {
        Layout.fillWidth: true
        visible: !editor.controller.useTun
        text: "Сейчас включён ручной прокси. Сохранение режима включит системное подключение."
        wrapMode: Text.Wrap
        opacity: 0.75
    }
    ColumnLayout {
        Layout.fillWidth: true
        visible: editor.draftMode === "selected"
        spacing: Kirigami.Units.smallSpacing * 2
        RowLayout {
            Layout.fillWidth: true
            QQC2.Label { text: "Вкл."; Layout.preferredWidth: 32 }
            QQC2.Label { text: "Ресурс"; Layout.fillWidth: true; Layout.preferredWidth: 180 }
            QQC2.Label { text: "Комментарий"; Layout.fillWidth: true; Layout.preferredWidth: 120 }
            Item { Layout.preferredWidth: 32 }
        }
        Repeater {
            model: editor.draftRules
            delegate: RowLayout {
                id: row
                required property int index
                required property var modelData
                Layout.fillWidth: true
                enabled: !editor.locked
                QQC2.CheckBox {
                    checked: row.modelData.enabled
                    Layout.preferredWidth: 32
                    onToggled: editor.updateRow(row.index, "enabled", checked)
                    Accessible.name: "Использовать правило " + row.modelData.address
                }
                QQC2.TextField {
                    text: row.modelData.address
                    Layout.fillWidth: true
                    Layout.minimumWidth: 70
                    Layout.preferredWidth: 180
                    maximumLength: 253
                    onTextEdited: editor.edited()
                    onEditingFinished: editor.updateRow(row.index, "address", text)
                    Accessible.name: "Адрес ресурса"
                }
                QQC2.TextField {
                    text: row.modelData.comment
                    Layout.fillWidth: true
                    Layout.minimumWidth: 60
                    Layout.preferredWidth: 120
                    maximumLength: 120
                    onTextEdited: editor.edited()
                    onEditingFinished: editor.updateRow(row.index, "comment", text)
                    Accessible.name: "Комментарий к ресурсу"
                }
                QQC2.ToolButton {
                    icon.name: "edit-delete"
                    Layout.preferredWidth: 32
                    onClicked: {
                        const copy = editor.draftRules.slice()
                        copy.splice(row.index, 1)
                        editor.draftRules = copy
                        editor.edited()
                    }
                    QQC2.ToolTip.visible: hovered
                    QQC2.ToolTip.text: "Удалить ресурс"
                    Accessible.name: "Удалить ресурс " + row.modelData.address
                }
            }
        }
        QQC2.Label {
            Layout.fillWidth: true
            visible: editor.draftRules.length === 0
            text: "Список пуст. Пока он пуст, все ресурсы будут открываться напрямую."
            wrapMode: Text.Wrap
            opacity: 0.7
        }
        QQC2.TextField {
            id: addressInput
            Layout.fillWidth: true
            placeholderText: "example.com, 203.0.113.7 или 203.0.113.0/24"
            maximumLength: 253
            enabled: !editor.locked && editor.draftRules.length < 256
        }
        RowLayout {
            Layout.fillWidth: true
            QQC2.TextField {
                id: commentInput
                Layout.fillWidth: true
                placeholderText: "Комментарий (необязательно)"
                maximumLength: 120
                enabled: addressInput.enabled
            }
            QQC2.Button {
                text: "Добавить"
                icon.name: "list-add"
                enabled: addressInput.enabled && addressInput.text.trim().length > 0
                onClicked: {
                    editor.draftRules = editor.draftRules.concat([{
                        address: addressInput.text.trim(), comment: commentInput.text.trim(), enabled: true
                    }])
                    addressInput.clear()
                    commentInput.clear()
                    editor.edited()
                }
            }
        }
        QQC2.Label {
            Layout.fillWidth: true
            text: "Домен включает его поддомены. Указывай адрес без https://, порта и пути. Поддерживаются IPv4, IPv6 и подсети CIDR."
            wrapMode: Text.Wrap
            font.pointSize: Kirigami.Theme.smallFont.pointSize
            opacity: 0.7
        }
        QQC2.Label {
            Layout.fillWidth: true
            text: "Для доменных правил используй системный DNS. Собственный защищённый DNS браузера может обходить эти правила. После смены режима перезапусти браузер, если он сохранил старые DNS-ответы."
            wrapMode: Text.Wrap
            font.pointSize: Kirigami.Theme.smallFont.pointSize
            opacity: 0.7
        }
    }
    RowLayout {
        Layout.fillWidth: true
        QQC2.Button {
            objectName: "routingSaveButton"
            text: editor.saving ? "Сохраняем…" : "Сохранить правила"
            enabled: (editor.dirty || !editor.controller.useTun) && !editor.locked
            onClicked: {
                forceActiveFocus()
                editor.saving = true
                editor.controller.setRoutingPolicy(editor.draftMode, editor.draftRules)
            }
        }
        QQC2.Button {
            text: "Отменить изменения"
            enabled: editor.dirty && !editor.saving
            onClicked: { editor.dirty = false; editor.saved = false; editor.reload() }
        }
        QQC2.BusyIndicator {
            running: editor.saving
            visible: running
            Layout.preferredWidth: 24
            Layout.preferredHeight: 24
        }
    }
    QQC2.Label {
        Layout.fillWidth: true
        visible: editor.dirty || editor.saved
        text: editor.dirty ? "Есть несохранённые изменения." : "Правила сохранены."
        color: editor.dirty ? Kirigami.Theme.neutralTextColor : Kirigami.Theme.positiveTextColor
        wrapMode: Text.Wrap
    }
}
