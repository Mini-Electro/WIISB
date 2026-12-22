// One shortcut system for every workspace: command registry, user rebinding, conflict detection,
// the M10K 2018 suggested key guide and the ring (wheel/key) teaching data.
#pragma once
#include <QKeySequence>
#include <QMap>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QVector>

namespace wp {
struct CommandDef {
    QString id, text, category;
    QStringList defaults;   // portable key strings
    bool hold = false;      // temporary mode that needs key-down/key-up (handled by the key router)
};

class ShortcutMap {
public:
    static ShortcutMap& I();
    const QVector<CommandDef>& defs() const { return m_defs; }
    const CommandDef* def(const QString& id) const;
    QList<QKeySequence> keys(const QString& id) const;
    QString keyText(const QString& id) const; // first binding, native text
    void setKeys(const QString& id, const QList<QKeySequence>& k);
    void resetAll();
    QString conflictFor(const QKeySequence& seq, const QString& exceptId) const;
    QString idForKey(const QKeySequence& seq) const; // first command bound to this sequence
    void load(QSettings& s);
    void save(QSettings& s) const;

private:
    ShortcutMap();
    QVector<CommandDef> m_defs;
    QMap<QString, QList<QKeySequence>> m_keys;
};

// The M10K 2018 suggested layout: what to set in the GAOMON driver and what the app does with it.
struct KeyGuideEntry {
    QString control;      // "Key 1" ...
    QString driverSends;  // what the user configured in the GAOMON driver (editable)
    QString actionId;     // app command it should trigger
    QString description;
    bool suggestion = true;   // true until the user edits it
};
QVector<KeyGuideEntry> defaultKeyGuide();
void saveKeyGuide(QSettings& s, const QVector<KeyGuideEntry>& g);
QVector<KeyGuideEntry> loadKeyGuide(QSettings& s);

// A ring direction taught by capture: either a key sequence or a wheel event.
struct RingEvent {
    enum Kind { None, Key, Wheel } kind = None;
    QString key;         // portable key text when Kind==Key
    int wheelSign = 0;   // +1 / -1 when Kind==Wheel
    Qt::KeyboardModifiers mods;
    bool operator==(const RingEvent& o) const { return kind == o.kind && key == o.key && wheelSign == o.wheelSign && mods == o.mods; }
    QString text() const;
};
struct RingMode {
    QString name;         // "Mode 1: Brush size"
    RingEvent cw, ccw;
    QString action;       // "brush_size", "zoom", "rotate", "opacity", "layer", "undo"
};
QVector<RingMode> defaultRingModes();
void saveRingModes(QSettings& s, const QVector<RingMode>& m);
QVector<RingMode> loadRingModes(QSettings& s);

// Converts wheel angle deltas into whole steps without losing partial notches.
class WheelAccumulator {
public:
    int feed(int angleDeltaY, int stepUnits = 120) {
        m_acc += angleDeltaY;
        int steps = m_acc / stepUnits;
        m_acc -= steps * stepUnits;
        return steps;
    }
    void reset() { m_acc = 0; }
private:
    int m_acc = 0;
};
} // namespace wp
