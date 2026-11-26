import QtQuick
import QtQuick.Controls

// The PIN as the lock screen takes it: digits only, the Titan letters type them
// (W E R / S D F / X C V = 1–9, Q = 0); hidden. digits: false — a password field (letters).
SettingInput {
    id: field
    property bool digits: true
    echoMode: TextInput.Password
    passwordCharacter: "●"
    inputMethodHints: (digits ? Qt.ImhDigitsOnly : 0) | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
    maximumLength: digits ? 12 : 128
    Accessible.name: placeholderText
    onTextEdited: {
        if (!digits) return;
        const map = {q: "0", w: "1", e: "2", r: "3", s: "4", d: "5", f: "6", x: "7", c: "8", v: "9"};
        let out = "";
        for (const ch of text) {
            const c = ch.toLowerCase();
            if (c >= "0" && c <= "9") out += c;
            else if (map[c] !== undefined) out += map[c];
        }
        if (out !== text) { const at = cursorPosition; text = out; cursorPosition = Math.min(at, out.length); }
    }
}
