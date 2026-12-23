#include "Shortcuts.h"

namespace wp {
ShortcutMap& ShortcutMap::I() { static ShortcutMap m; return m; }

ShortcutMap::ShortcutMap() {
    auto add = [&](const char* id, const char* text, const char* cat, QStringList keys, bool hold = false) {
        m_defs.push_back({id, text, cat, keys, hold});
    };
    add("file.new", "New...", "File", {"Ctrl+N"});
    add("file.open", "Open...", "File", {"Ctrl+O"});
    add("file.save", "Save project", "File", {"Ctrl+S"});
    add("file.saveas", "Save project as...", "File", {"Ctrl+Shift+S"});
    add("file.export", "Export PNG / JPEG...", "File", {"Ctrl+Shift+E"});
    add("file.close", "Close document", "File", {"Ctrl+W"});
    add("edit.undo", "Undo", "Edit", {"Ctrl+Z"});
    add("edit.redo", "Redo", "Edit", {"Ctrl+Shift+Z", "Ctrl+Y"});
    add("edit.cut", "Cut", "Edit", {"Ctrl+X"});
    add("edit.copy", "Copy", "Edit", {"Ctrl+C"});
    add("edit.paste", "Paste as new layer", "Edit", {"Ctrl+V"});
    add("edit.clear", "Clear selection contents", "Edit", {"Delete"});
    add("edit.transform", "Transform (move, scale, rotate, flip)", "Edit", {"Ctrl+T"});
    add("select.all", "Select all", "Select", {"Ctrl+A"});
    add("select.none", "Deselect", "Select", {"Ctrl+D"});
    add("select.invert", "Invert selection", "Select", {"Ctrl+Shift+I"});
    add("tool.brush", "Return to the last paint brush", "Tools", {"B"});
    add("tool.eraser", "Toggle eraser (restores the previous brush)", "Tools", {"E"});
    add("tool.smudge", "Smudge / blender", "Tools", {"S"});
    add("tool.fill", "Fill using the chosen reference", "Tools", {"G"});
    add("tool.eyedrop", "Pick a colour once, then restore the tool", "Tools", {"I"});
    add("tool.lasso", "Freehand lasso selection", "Tools", {"L"});
    add("tool.lassofill", "Lasso fill", "Tools", {"Shift+L"});
    add("tool.selrect", "Rectangle selection", "Tools", {"U"});
    add("tool.selellipse", "Ellipse selection", "Tools", {"Shift+U"});
    add("tool.selcolour", "Colour-range selection", "Tools", {"W"});
    add("tool.text", "Text: click the picture to write on it", "Tools", {"T"});
    add("view.mirror", "Mirror the view horizontally", "View", {"M"});
    add("view.fit", "Fit artwork", "View", {"0"});
    add("view.actual", "Actual pixels (100%)", "View", {"1"});
    add("view.rotreset", "Reset rotation", "View", {"Shift+R"});
    add("view.zoomin", "Zoom in", "View", {"Ctrl+=", "Ctrl++"});
    add("view.zoomout", "Zoom out", "View", {"Ctrl+-"});
    add("view.canvasonly", "Canvas-only mode (Tab)", "View", {"Tab"});
    add("brush.bigger", "Larger brush", "Brush", {"]"});
    add("brush.smaller", "Smaller brush", "Brush", {"["});
    add("colour.swap", "Swap foreground / background colour", "Colour", {"X"});
    add("anim.play", "Play / pause the animation", "Animation", {"P"});
    add("anim.prev", "Previous frame", "Animation", {","});
    add("anim.next", "Next frame", "Animation", {"."});
    add("anim.new", "New blank frame", "Animation", {"N"});
    add("anim.dup", "Duplicate frame", "Animation", {"Shift+N"});
    add("file.savenew", "Save, then start a new project", "File", {"Ctrl+Alt+S"});
    add("layer.new", "Add paint layer above the active layer", "Layer", {"Ctrl+Shift+N"});
    add("layer.newclip", "Add layer clipped to the active layer", "Layer", {"Ctrl+Alt+N"});
    add("layer.duplicate", "Duplicate layer", "Layer", {"Ctrl+J"});
    add("layer.mergedown", "Merge down", "Layer", {"Ctrl+E"});
    add("layer.alphalock", "Toggle alpha lock", "Layer", {"/"});
    add("ui.escape", "Cancel / dismiss", "Hold modes", {"Esc"});
    add("hold.pan", "Hold and drag to pan", "Hold modes", {"Space"}, true);
    add("hold.rotate", "Hold and drag to rotate the view", "Hold modes", {"R"}, true);
    add("hold.eyedrop", "Hold to sample a colour", "Hold modes", {"Alt"}, true);
    add("hold.radial", "Radial palette (tap, or hold and release over a wedge)", "Hold modes", {"Q"}, true);
    for (auto& d : m_defs) {
        QList<QKeySequence> ks;
        for (auto& s : d.defaults) ks << QKeySequence::fromString(s, QKeySequence::PortableText);
        m_keys[d.id] = ks;
    }
}
const CommandDef* ShortcutMap::def(const QString& id) const {
    for (auto& d : m_defs) if (d.id == id) return &d;
    return nullptr;
}
QList<QKeySequence> ShortcutMap::keys(const QString& id) const { return m_keys.value(id); }
QString ShortcutMap::keyText(const QString& id) const {
    auto k = m_keys.value(id);
    return k.isEmpty() ? QString() : k.first().toString(QKeySequence::NativeText);
}
void ShortcutMap::setKeys(const QString& id, const QList<QKeySequence>& k) { m_keys[id] = k; }
void ShortcutMap::resetAll() {
    for (auto& d : m_defs) {
        QList<QKeySequence> ks;
        for (auto& s : d.defaults) ks << QKeySequence::fromString(s, QKeySequence::PortableText);
        m_keys[d.id] = ks;
    }
}
QString ShortcutMap::conflictFor(const QKeySequence& seq, const QString& exceptId) const {
    if (seq.isEmpty()) return {};
    for (auto it = m_keys.begin(); it != m_keys.end(); ++it) {
        if (it.key() == exceptId) continue;
        if (it.value().contains(seq)) {
            const CommandDef* d = def(it.key());
            return d ? d->text : it.key();
        }
    }
    return {};
}
QString ShortcutMap::idForKey(const QKeySequence& seq) const {
    for (auto& d : m_defs) if (m_keys.value(d.id).contains(seq)) return d.id;
    return {};
}
void ShortcutMap::load(QSettings& s) {
    s.beginGroup("shortcuts");
    for (auto& d : m_defs) {
        if (!s.contains(d.id)) continue;
        QList<QKeySequence> ks;
        for (auto& t : s.value(d.id).toStringList()) if (!t.isEmpty()) ks << QKeySequence::fromString(t, QKeySequence::PortableText);
        m_keys[d.id] = ks;
    }
    s.endGroup();
}
void ShortcutMap::save(QSettings& s) const {
    s.beginGroup("shortcuts");
    for (auto& d : m_defs) {
        QStringList t;
        for (auto& k : m_keys.value(d.id)) t << k.toString(QKeySequence::PortableText);
        s.setValue(d.id, t);
    }
    s.endGroup();
}

QVector<KeyGuideEntry> defaultKeyGuide() {
    return {
        {"Key 1", "Ctrl+Z", "edit.undo", "Undo one action"},
        {"Key 2", "Ctrl+Shift+Z", "edit.redo", "Redo one action"},
        {"Key 3", "B", "tool.brush", "Return to the last paint brush"},
        {"Key 4", "I", "tool.eyedrop", "Pick a colour once, then restore the tool"},
        {"Key 5", "Space", "hold.pan", "Hold and drag to pan"},
        {"Key 6", "M", "view.mirror", "Mirror the view horizontally"},
        {"Key 7", "G", "tool.fill", "Fill using the chosen reference"},
        {"Key 8", "L", "tool.lasso", "Freehand lasso selection"},
        {"Key 9", "Ctrl+Shift+N", "layer.new", "Add a paint layer above the active layer"},
        {"Key 10", "Ctrl+S", "file.save", "Save the layered project"},
        {"Upper AP31 button", "Right click or Q", "hold.radial", "Open the radial palette over the canvas"},
        {"Lower AP31 button", "E", "tool.eraser", "Toggle eraser and restore the previous brush"},
        {"Round function key", "Driver function switch", "", "Cycle available ring functions (stays in the driver)"},
    };
}
void saveKeyGuide(QSettings& s, const QVector<KeyGuideEntry>& g) {
    s.beginWriteArray("keyguide");
    for (int i = 0; i < g.size(); ++i) {
        s.setArrayIndex(i);
        s.setValue("control", g[i].control); s.setValue("sends", g[i].driverSends); s.setValue("action", g[i].actionId);
        s.setValue("desc", g[i].description); s.setValue("suggestion", g[i].suggestion);
    }
    s.endArray();
}
QVector<KeyGuideEntry> loadKeyGuide(QSettings& s) {
    QVector<KeyGuideEntry> out;
    const int n = s.beginReadArray("keyguide");
    for (int i = 0; i < n; ++i) {
        s.setArrayIndex(i);
        out.push_back({s.value("control").toString(), s.value("sends").toString(), s.value("action").toString(),
                       s.value("desc").toString(), s.value("suggestion", true).toBool()});
    }
    s.endArray();
    return out.isEmpty() ? defaultKeyGuide() : out;
}

QString RingEvent::text() const {
    switch (kind) {
    case Key: return key + (mods ? "" : "");
    case Wheel: return QString("Wheel %1%2").arg(wheelSign > 0 ? "up" : "down").arg(mods & Qt::ControlModifier ? " (Ctrl)" : "");
    default: return "not taught yet";
    }
}
QVector<RingMode> defaultRingModes() {
    return {{"Ring mode 1: brush size", {}, {}, "brush_size"}, {"Ring mode 2: zoom", {}, {}, "zoom"},
            {"Ring mode 3: rotate view", {}, {}, "rotate"}, {"Ring mode 4: opacity", {}, {}, "opacity"}};
}
void saveRingModes(QSettings& s, const QVector<RingMode>& m) {
    s.beginWriteArray("ring");
    for (int i = 0; i < m.size(); ++i) {
        s.setArrayIndex(i);
        s.setValue("name", m[i].name); s.setValue("action", m[i].action);
        auto w = [&](const char* p, const RingEvent& e) {
            s.setValue(QString(p) + "Kind", int(e.kind)); s.setValue(QString(p) + "Key", e.key);
            s.setValue(QString(p) + "Sign", e.wheelSign); s.setValue(QString(p) + "Mods", int(e.mods));
        };
        w("cw", m[i].cw); w("ccw", m[i].ccw);
    }
    s.endArray();
}
QVector<RingMode> loadRingModes(QSettings& s) {
    QVector<RingMode> out;
    const int n = s.beginReadArray("ring");
    for (int i = 0; i < n; ++i) {
        s.setArrayIndex(i);
        RingMode m;
        m.name = s.value("name").toString(); m.action = s.value("action").toString();
        auto r = [&](const char* p) {
            RingEvent e;
            e.kind = RingEvent::Kind(s.value(QString(p) + "Kind").toInt()); e.key = s.value(QString(p) + "Key").toString();
            e.wheelSign = s.value(QString(p) + "Sign").toInt(); e.mods = Qt::KeyboardModifiers(s.value(QString(p) + "Mods").toInt());
            return e;
        };
        m.cw = r("cw"); m.ccw = r("ccw");
        out.push_back(m);
    }
    s.endArray();
    return out.isEmpty() ? defaultRingModes() : out;
}
} // namespace wp
