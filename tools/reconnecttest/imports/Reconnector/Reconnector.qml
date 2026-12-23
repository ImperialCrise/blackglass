import QtQml

QtObject {
    signal ready(var session)
    signal gaveUp()

    property int starts: 0
    property int cancels: 0

    property int missing: 0 // the real one would crash

    function start(lost) {
        starts++
        if (!lost) missing++
    }
    function cancel() { cancels++ }
}
