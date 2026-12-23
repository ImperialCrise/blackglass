import QtQuick
ListModel {
    signal computerLost()
    function initialize(manager, uuid, hidden) {
        var art = Qt.resolvedUrl("../../../../app/res/no_app_image.png")
        append({ "name": "Desktop", "appid": 1, "boxart": art, "running": false })
        append({ "name": "Steam Big Picture", "appid": 2, "boxart": art, "running": false })
    }
    function getRunningAppId() { return 0 }
    function getRunningAppName() { return "" }
    function createSessionForApp(id) { return null }
}
