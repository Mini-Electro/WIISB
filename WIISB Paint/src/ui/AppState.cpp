#include "AppState.h"
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QStandardPaths>
#include <QUuid>

namespace wp {
QString uniqueId() { return QUuid::createUuid().toString(QUuid::WithoutBraces).left(8); }
QString toolName(Tool t) {
    switch (t) {
    case Tool::Paint: return "paint"; case Tool::Smudge: return "smudge"; case Tool::Erase: return "erase";
    case Tool::Fill: return "fill"; case Tool::Eyedrop: return "eyedrop"; case Tool::SelRect: return "selrect";
    case Tool::SelEllipse: return "selellipse"; case Tool::Lasso: return "lasso"; case Tool::ColourSelect: return "wand";
    case Tool::LassoFill: return "lassofill"; case Tool::Transform: return "transform"; case Tool::Hand: return "hand"; case Tool::Text: return "text";
    }
    return "paint";
}

// ---------------------------------------------------------------- BrushLibrary
QString BrushLibrary::userDir() {
    const QString d = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/brushes";
    QDir().mkpath(d);
    return d;
}
BrushLibrary::BrushLibrary() {
    m_factory = builtinBrushes();
    m_factory.push_back(defaultEraser());
    load();
}
void BrushLibrary::load() {
    m_all = m_factory;
    QDir d(userDir());
    for (const QFileInfo& fi : d.entryInfoList({"*.wbrush"}, QDir::Files)) {
        QFile f(fi.absoluteFilePath());
        if (!f.open(QIODevice::ReadOnly)) continue;
        QJsonParseError e;
        const auto doc = QJsonDocument::fromJson(f.readAll(), &e);
        if (e.error != QJsonParseError::NoError) continue;
        BrushPreset b = BrushPreset::fromJson(doc.object());
        if (b.id.isEmpty()) continue;
        bool replaced = false;
        for (auto& x : m_all) if (x.id == b.id) { const bool fav = b.favourite; x = b; x.builtin = true; x.favourite = fav; replaced = true; }
        if (!replaced) { b.builtin = false; m_all.push_back(b); }
    }
}
const BrushPreset* BrushLibrary::find(const QString& id) const {
    for (auto& b : m_all) if (b.id == id) return &b;
    return nullptr;
}
BrushPreset* BrushLibrary::findMutable(const QString& id) {
    for (auto& b : m_all) if (b.id == id) return &b;
    return nullptr;
}
void BrushLibrary::saveUser(const BrushPreset& b) const {
    QFile f(userDir() + "/" + b.id + ".wbrush");
    if (f.open(QIODevice::WriteOnly)) f.write(QJsonDocument(b.toJson()).toJson());
}
void BrushLibrary::update(const BrushPreset& b) {
    if (BrushPreset* p = findMutable(b.id)) *p = b; else m_all.push_back(b);
    saveUser(b);
}
QString BrushLibrary::duplicate(const QString& id) {
    const BrushPreset* s = find(id);
    if (!s) return {};
    BrushPreset b = *s;
    b.id = "user-" + uniqueId();
    b.name = s->name + " copy";
    b.builtin = false;
    b.favourite = false;
    m_all.push_back(b);
    saveUser(b);
    return b.id;
}
bool BrushLibrary::remove(const QString& id) {
    for (int i = 0; i < m_all.size(); ++i)
        if (m_all[i].id == id && !m_all[i].builtin) { QFile::remove(userDir() + "/" + id + ".wbrush"); m_all.removeAt(i); return true; }
    return false;
}
bool BrushLibrary::reset(const QString& id) {
    for (auto& f : m_factory)
        if (f.id == id) {
            QFile::remove(userDir() + "/" + id + ".wbrush");
            if (BrushPreset* p = findMutable(id)) { const bool fav = p->favourite; *p = f; p->favourite = fav; }
            return true;
        }
    return false;
}
bool BrushLibrary::exportTo(const QString& id, const QString& path) const {
    const BrushPreset* b = find(id);
    if (!b) return false;
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return false;
    f.write(QJsonDocument(b->toJson()).toJson());
    return true;
}
QString BrushLibrary::importFrom(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    QJsonParseError e;
    const auto doc = QJsonDocument::fromJson(f.readAll(), &e);
    if (e.error != QJsonParseError::NoError || !doc.isObject()) return {};
    BrushPreset b = BrushPreset::fromJson(doc.object());
    b.id = "user-" + uniqueId();
    b.builtin = false;
    if (b.name.isEmpty()) b.name = "Imported brush";
    m_all.push_back(b);
    saveUser(b);
    return b.id;
}
void BrushLibrary::setFavourite(const QString& id, bool fav) {
    if (BrushPreset* p = findMutable(id)) { p->favourite = fav; saveUser(*p); }
}
QStringList BrushLibrary::allTags() const {
    QStringList t;
    for (auto& b : m_all) for (auto& x : b.tags) if (!t.contains(x)) t << x;
    t.sort();
    return t;
}

// ---------------------------------------------------------------- AppState
AppState& AppState::I() { static AppState s; return s; }
AppState::AppState() {
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    m_settings = std::make_unique<QSettings>(dir + "/settings.ini", QSettings::IniFormat);
    fillOpts.tolerance = 32; fillOpts.gapClose = 6; fillOpts.expand = 2;
    radialSlots = {"brush:blue-draft", "brush:graphite-hb", "brush:ribbon-ink", "brush:fineliner",
                   "brush:flat-marker", "brush:soft-airbrush", "brush:blender", "tool:erase"};
    keyGuide = defaultKeyGuide();
    ringModes = defaultRingModes();
}
void AppState::load() {
    QSettings& s = *m_settings;
    m_dark = s.value("ui/dark", true).toBool();
    m_scale = s.value("ui/scale", 1.0).toDouble();
    m_fg = QColor(s.value("colour/fg", "#14141a").toString());
    m_bg = QColor(s.value("colour/bg", "#ffffff").toString());
    m_recent.clear();
    for (auto& c : s.value("colour/recent").toStringList()) m_recent << QColor(c);
    m_pinned.clear();
    for (auto& c : s.value("colour/pinned").toStringList()) m_pinned << QColor(c);
    for (int i = 0; i < 3; ++i) {
        m_brushId[i] = s.value(QString("brush/id%1").arg(i), m_brushId[i]).toString();
        m_size[i] = s.value(QString("brush/size%1").arg(i), m_size[i]).toDouble();
    }
    if (!m_lib.find(m_brushId[0])) m_brushId[0] = "ribbon-ink";
    m_opacity = s.value("brush/opacity", 1.0).toDouble();
    m_eraseWithBrush = s.value("brush/eraseWithCurrent", false).toBool();
    m_angleOffset = s.value("brush/angleOffset", 0.0).toDouble();
    shapeHold = s.value("canvas/shapeHold", true).toBool();
    shapeHoldMs = s.value("canvas/shapeHoldMs", 450).toInt();
    fillOpts.tolerance = s.value("fill/tolerance", 32).toInt();
    fillOpts.gapClose = s.value("fill/gap", 6).toInt();
    fillOpts.expand = s.value("fill/expand", 2).toInt();
    fillSource = FillSource(s.value("fill/source", 0).toInt());
    sampling = SamplingSource(s.value("colour/sampling", 1).toInt());
    tapToPan = s.value("keys/tapToPan", false).toBool();
    tapToRadial = s.value("keys/tapToRadial", true).toBool();
    // tablet
    tablet.profileId = s.value("tablet/profile", tablet.profileId).toString();
    tablet.preset = CurvePreset(s.value("tablet/preset", int(CurvePreset::Linear)).toInt());
    tablet.api = ApiPref(s.value("tablet/api", int(ApiPref::Auto)).toInt());
    tablet.mousePressure = float(s.value("tablet/mousePressure", 0.6).toDouble());
    tablet.noPressurePenValue = float(s.value("tablet/noPressurePen", 0.7).toDouble());
    tablet.cursor = CursorStyle(s.value("tablet/cursor", int(CursorStyle::OutlineDot)).toInt());
    tablet.showPressure = s.value("tablet/showPressure", false).toBool();
    tablet.leftHanded = s.value("tablet/leftHanded", false).toBool();
    tablet.firstRunDone = s.value("tablet/firstRunDone", false).toBool();
    tablet.penApi = ApiPref(s.value("tablet/penApi", int(ApiPref::Auto)).toInt());
    tablet.askedUse = s.value("tablet/askedUse", !tablet.usesTablet()).toBool();   // "mouse only" already answers it
    {
        const QByteArray cj = s.value("tablet/customCurve").toByteArray();
        if (!cj.isEmpty()) tablet.custom = Curve::fromJson(QJsonDocument::fromJson(cj).array());
    }
    const QStringList rs = s.value("radial/slots").toStringList();
    if (rs.size() == 8) radialSlots = rs;
    ShortcutMap::I().load(s);
    keyGuide = loadKeyGuide(s);
    ringModes = loadRingModes(s);
    activeRingMode = s.value("ring/active", 0).toInt();
    if (InputRouter::instance()) InputRouter::instance()->setApiPref(tablet.api);
}
void AppState::save() {
    QSettings& s = *m_settings;
    s.setValue("ui/dark", m_dark);
    s.setValue("ui/scale", m_scale);
    s.setValue("colour/fg", m_fg.name());
    s.setValue("colour/bg", m_bg.name());
    QStringList r, p;
    for (auto& c : m_recent) r << c.name();
    for (auto& c : m_pinned) p << c.name();
    s.setValue("colour/recent", r);
    s.setValue("colour/pinned", p);
    for (int i = 0; i < 3; ++i) {
        s.setValue(QString("brush/id%1").arg(i), m_brushId[i]);
        s.setValue(QString("brush/size%1").arg(i), m_size[i]);
    }
    s.setValue("brush/opacity", m_opacity);
    s.setValue("brush/eraseWithCurrent", m_eraseWithBrush);
    s.setValue("brush/angleOffset", m_angleOffset);
    s.setValue("canvas/shapeHold", shapeHold);
    s.setValue("canvas/shapeHoldMs", shapeHoldMs);
    s.setValue("fill/tolerance", fillOpts.tolerance);
    s.setValue("fill/gap", fillOpts.gapClose);
    s.setValue("fill/expand", fillOpts.expand);
    s.setValue("fill/source", int(fillSource));
    s.setValue("colour/sampling", int(sampling));
    s.setValue("keys/tapToPan", tapToPan);
    s.setValue("keys/tapToRadial", tapToRadial);
    s.setValue("tablet/profile", tablet.profileId);
    s.setValue("tablet/preset", int(tablet.preset));
    s.setValue("tablet/api", int(tablet.api));
    s.setValue("tablet/mousePressure", tablet.mousePressure);
    s.setValue("tablet/noPressurePen", tablet.noPressurePenValue);
    s.setValue("tablet/cursor", int(tablet.cursor));
    s.setValue("tablet/showPressure", tablet.showPressure);
    s.setValue("tablet/leftHanded", tablet.leftHanded);
    s.setValue("tablet/firstRunDone", tablet.firstRunDone);
    s.setValue("tablet/penApi", int(tablet.penApi));
    s.setValue("tablet/askedUse", tablet.askedUse);
    s.setValue("tablet/customCurve", QJsonDocument(tablet.custom.toJson()).toJson(QJsonDocument::Compact));
    s.setValue("radial/slots", radialSlots);
    ShortcutMap::I().save(s);
    saveKeyGuide(s, keyGuide);
    saveRingModes(s, ringModes);
    s.setValue("ring/active", activeRingMode);
    s.sync();
}

void AppState::setFg(const QColor& c, bool recent) {
    m_fg = c;
    if (recent) {
        m_recent.removeAll(c);
        m_recent.prepend(c);
        while (m_recent.size() > 24) m_recent.removeLast();
        emit recentChanged();
    }
    emit colourChanged();
}
void AppState::setBg(const QColor& c) { m_bg = c; emit colourChanged(); }
void AppState::swapColours() { std::swap(m_fg, m_bg); emit colourChanged(); }
void AppState::setTool(Tool t) {
    if (t == m_tool) return;
    if (t == Tool::Paint || t == Tool::Smudge) m_lastPaintTool = t;
    m_tool = t;
    emit toolChanged();
}
void AppState::selectBrush(const QString& id) {
    const BrushPreset* b = m_lib.find(id);
    if (!b) return;
    m_brushId[int(b->kind)] = id;
    if (b->kind == BrushKind::Eraser) { setTool(Tool::Erase); }
    else {
        m_size[int(b->kind)] = m_size[int(b->kind)] > 0 ? m_size[int(b->kind)] : b->size;
        setTool(b->kind == BrushKind::Smudge ? Tool::Smudge : Tool::Paint);
        if (b->applySuggestedColour && b->suggestColour.isValid()) setFg(b->suggestColour, false);
    }
    emit brushChanged();
    emit sizeChanged();
}
const BrushPreset& AppState::paintBrush() const {
    const BrushPreset* b = m_lib.find(m_brushId[0]);
    return b ? *b : m_lib.all().first();
}
const BrushPreset& AppState::currentBrush() const {
    switch (m_tool) {
    case Tool::Smudge: { const BrushPreset* b = m_lib.find(m_brushId[1]); if (b) return *b; break; }
    case Tool::Erase:
        if (m_eraseWithBrush) return paintBrush();
        { const BrushPreset* b = m_lib.find(m_brushId[2]); if (b) return *b; }
        break;
    default: break;
    }
    return paintBrush();
}
void AppState::setSize(BrushKind k, double s) { m_size[int(k)] = std::clamp(s, 1.0, 1000.0); emit sizeChanged(); }
double AppState::activeSize() const {
    switch (m_tool) {
    case Tool::Smudge: return m_size[1];
    case Tool::Erase: return m_eraseWithBrush ? m_size[2] : m_size[2];
    default: return m_size[0];
    }
}
void AppState::setActiveSize(double s) {
    s = std::clamp(s, 1.0, 1000.0);
    switch (m_tool) {
    case Tool::Smudge: m_size[1] = s; break;
    case Tool::Erase: m_size[2] = s; break;
    default: m_size[0] = s; break;
    }
    emit sizeChanged();
}
void AppState::setOpacity(double o) { m_opacity = std::clamp(o, 0.01, 1.0); emit opacityChanged(); }
void AppState::setEraseWithCurrentBrush(bool b) { m_eraseWithBrush = b; emit brushChanged(); }
void AppState::setTipAngleOffset(double a) { m_angleOffset = a; emit brushChanged(); }
void AppState::setStabilisation(double s) { m_stabOverride = s; emit brushChanged(); }
void AppState::setTablet(const TabletConfig& t) {
    tablet = t;
    if (InputRouter::instance()) InputRouter::instance()->setApiPref(t.api);
    emit tabletChanged();
}
void AppState::setDarkTheme(bool d) { m_dark = d; emit themeChanged(); }
void AppState::setUiScale(double s) { m_scale = std::clamp(s, 0.75, 2.0); emit themeChanged(); }
} // namespace wp
