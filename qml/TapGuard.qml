import QtQml

// A list's rows changed under the finger (a device found above, a network gone): a tap that
// lands on a row in the moment it became another one is not taken. note() is given the list
// each time it changes; settled(i) says whether row i has been the same row for a while.
QtObject {
    property int quiet: 700                 // ms a row must stay itself before it takes a tap
    property var keys: []
    property var changedAt: []
    function note(rows, key) {
        const now = Date.now(), next = (rows || []).map(key), at = [];
        for (let i = 0; i < next.length; ++i)
            at.push(next[i] === keys[i] || !keys.length ? (changedAt[i] || 0) : now);   // the first list: as it is
        keys = next;
        changedAt = at;
    }
    function settled(i) { return Date.now() - (changedAt[i] || 0) >= quiet; }
}
