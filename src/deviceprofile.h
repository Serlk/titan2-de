#pragma once
#include <QString>
#include <QVariantMap>

// What the shell knows about the hardware it runs on, so that nothing Titan-specific is assumed
// elsewhere: the keys it has (◁ □, a deck button), whether a physical keyboard is there (else an
// on-screen one is needed), the PIN letters of the Titan keyboard, the square display.
//
// Profiles are JSON (data only): built-ins in :/devices, overrides and new devices in
// $XDG_DATA_DIRS/field-signal/devices/*.json. The device is matched by its model name
// (/proc/device-tree/model, else DMI's product name); FIELD_SIGNAL_DEVICE names a profile
// directly. Without a match: the generic profile, with the keyboard detected from the input
// devices (/proc/bus/input/devices).
namespace deviceprofile {
QVariantMap detect();
QVariantMap byId(const QString &id);
QString modelName();
// a keyboard with letters among the input devices (EV_KEY with KEY_Q…KEY_P, and EV_REP)
bool physicalKeyboard(const QString &inputDevices = "/proc/bus/input/devices");
// the profile whose "match" words occur in the model name, else {}
QVariantMap match(const QString &model, const QList<QVariantMap> &profiles);
QList<QVariantMap> all();
}
