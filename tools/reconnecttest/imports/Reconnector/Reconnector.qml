import QtQml

QtObject {
    signal ready(var session)
    signal gaveUp()

    property int starts: 0
    property int cancels: 0

    function start(lost) { starts++ }
    function cancel() { cancels++ }
}
