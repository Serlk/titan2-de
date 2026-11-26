#pragma once

// Qt (seen with 6.11/6.12 on niri) enables zwp_text_input_v3 for a window as soon as it has the
// keyboard and disables it only when the focus moves to another window — never when it moves
// from a text field to an item that takes no input in the same window. The keyboard engine
// (titan-keyboard, input-method-v2) then believes a field is open: it keeps its bar, composes
// the letters and commits them to an item that drops them (the home search seemed dead).
// This switches text input with the focus object: on only while it accepts an input method.
// Wayland platform only; a no-op elsewhere.
void installInputGuard();
