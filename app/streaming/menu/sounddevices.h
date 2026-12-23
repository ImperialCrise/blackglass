#pragma once

#include <QString>
#include <QVector>

// A mic, a speaker or a camera of the Mac
struct SoundDevice {
    enum class Kind { BuiltIn, Headphones, Bluetooth, Screen, Phone, Other };

    QString id; // stays the same from one day to the next
    QString name;
    Kind kind = Kind::Other;
    bool present = true; // false: chosen earlier, unplugged since
    bool operator==(const SoundDevice& other) const
    {
        return id == other.id && name == other.name && kind == other.kind && present == other.present;
    }
};

struct SoundList {
    QVector<SoundDevice> devices;
    QString chosen; // empty: the one of macOS, whatever it is
    QString standard; // the name of the one macOS uses
};
