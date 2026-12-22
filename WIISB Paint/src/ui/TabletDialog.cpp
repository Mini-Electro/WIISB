#include "TabletDialog.h"
#include "core/StrokeEngine.h"
#include "ui/Icons.h"
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QTabletEvent>
#include <QTextBrowser>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <cmath>

namespace wp {
// =================================================================== ScratchPad
ScratchPad::ScratchPad(QWidget* parent) : QWidget(parent) {
    setMinimumSize(320, 220);
    setMouseTracking(true);
    setAttribute(Qt::WA_AcceptTouchEvents, false);
    if (InputRouter::instance()) InputRouter::instance()->registerTarget(this, [this](const PointerEvent& e) { onPointer(e); });
}
ScratchPad::~ScratchPad() {
    if (InputRouter::instance()) InputRouter::instance()->unregisterTarget(this);
}
void ScratchPad::resizeEvent(QResizeEvent*) { clearPad(); }
void ScratchPad::clearPad() {
    const double dpr = devicePixelRatioF();
    const QSize px(std::max(1, int(width() * dpr)), std::max(1, int(height() * dpr)));
    m_base = QImage(px, QImage::Format_ARGB32_Premultiplied);
    m_base.setDevicePixelRatio(dpr);
    m_base.fill(AppState::I().theme().dark ? QColor(0xf4f1ea) : QColor(0xffffff));
    m_view = m_base;
    m_cur.clear();
    m_eng.reset();
    m_cov.reset();
    m_cornerHits.clear();
    m_result.clear();
    emit testResultChanged();
    update();
}
void ScratchPad::rebuild() {
    // composite the current stroke's coverage over the base
    if (!m_cov) { m_view = m_base; return; }
    m_view = m_base;
    const BrushPreset& b = AppState::I().paintBrush();
    const QColor ink(20, 22, 26);
    const int op = int(std::clamp(b.opacity, 0.0, 1.0) * 255 + 0.5);
    const int w = m_view.width(), h = m_view.height();
    QRect r = m_eng ? m_eng->strokeBounds() : QRect();
    r = r.adjusted(-2, -2, 2, 2).intersected(QRect(0, 0, w, h));
    for (int y = r.top(); y <= r.bottom(); ++y) {
        u32* row = reinterpret_cast<u32*>(m_view.scanLine(y));
        for (int x = r.left(); x <= r.right(); ++x) {
            const int c = pA(m_cov->pixel(x, y));
            if (!c) continue;
            const int a = mul255(c, op);
            row[x] = over(row[x], pack(a, mul255(ink.red(), a), mul255(ink.green(), a), mul255(ink.blue(), a)));
        }
    }
}
void ScratchPad::tabletEvent(QTabletEvent* e) {
    if (InputRouter::instance() && InputRouter::instance()->handleTablet(this, e)) return;
    e->ignore();
}
void ScratchPad::mousePressEvent(QMouseEvent* e) { if (!(InputRouter::instance() && InputRouter::instance()->handleMouse(this, e))) e->ignore(); }
void ScratchPad::mouseMoveEvent(QMouseEvent* e) { if (!(InputRouter::instance() && InputRouter::instance()->handleMouse(this, e))) e->ignore(); }
void ScratchPad::mouseReleaseEvent(QMouseEvent* e) { if (!(InputRouter::instance() && InputRouter::instance()->handleMouse(this, e))) e->ignore(); }
void ScratchPad::leaveEvent(QEvent*) { if (InputRouter::instance()) InputRouter::instance()->handleLeave(this); m_hoverValid = false; update(); }

void ScratchPad::onPointer(const PointerEvent& e) {
    AppState& st = AppState::I();
    if (e.phase == PointerEvent::Leave) { m_hoverValid = false; update(); return; }
    if (e.phase == PointerEvent::Cancel) { if (m_eng) finish(); m_contact = false; emit pressure(0, 0, false); return; }
    m_hover = e.pos;
    m_hoverValid = true;
    const float raw = e.hasPressure ? e.pressure : (e.pen ? st.tablet.noPressurePenValue : st.tablet.mousePressure);
    const float adj = e.hasPressure ? st.tablet.effectiveCurve().eval(raw) : raw;
    const bool contact = e.phase == PointerEvent::Down || e.phase == PointerEvent::Move;
    emit pressure(raw, adj, contact);
    if (e.phase == PointerEvent::Down) {
        m_contact = true;
        begin(e);
    } else if (e.phase == PointerEvent::Move && m_eng) {
        const double dpr = devicePixelRatioF();
        InputSample s{e.pos.x() * dpr, e.pos.y() * dpr, e.hasPressure ? e.pressure : 1.f, e.tMs};
        m_eng->add(s);
        m_cur.push_back({e.pos.x(), e.pos.y(), e.tMs, raw});
        rebuild();
    } else if (e.phase == PointerEvent::Up) {
        if (m_eng) {
            const double dpr = devicePixelRatioF();
            InputSample s{e.pos.x() * dpr, e.pos.y() * dpr, e.hasPressure ? e.pressure : 1.f, e.tMs};
            m_eng->add(s);
            m_cur.push_back({e.pos.x(), e.pos.y(), e.tMs, raw});
            finish();
        }
        m_contact = false;
    }
    update();
}
void ScratchPad::begin(const PointerEvent& e) {
    if (m_base.isNull()) clearPad();
    AppState& st = AppState::I();
    const double dpr = devicePixelRatioF();
    m_cov = std::make_unique<Surface>(m_base.width(), m_base.height(), 0);
    StrokeParams sp;
    sp.brush = st.paintBrush();
    sp.size = std::min(st.size(BrushKind::Paint), 40.0) * dpr;
    sp.stabilisation = 0;
    sp.viewScale = 1.0;
    sp.tabletCurve = st.tablet.effectiveCurve();
    sp.constantPressure = !e.hasPressure;
    sp.fixedPressure = e.pen ? st.tablet.noPressurePenValue : st.tablet.mousePressure;
    m_eng = std::make_unique<StrokeEngine>(sp, m_cov.get(), nullptr, nullptr, QRect(0, 0, m_base.width(), m_base.height()));
    m_cur.clear();
    InputSample s{e.pos.x() * dpr, e.pos.y() * dpr, e.hasPressure ? e.pressure : 1.f, e.tMs};
    m_eng->begin(s);
    m_cur.push_back({e.pos.x(), e.pos.y(), e.tMs, e.hasPressure ? e.pressure : sp.fixedPressure});
    rebuild();
}
void ScratchPad::finish() {
    if (!m_eng) return;
    m_eng->end();
    rebuild();
    m_base = m_view;
    m_last = m_cur;
    if (m_test == 1) evaluateCircle();
    else if (m_test == 2 && !m_cur.empty()) evaluateCorner(QPointF(m_cur.front().x, m_cur.front().y));
    m_eng.reset();
    m_cov.reset();
    m_cur.clear();
    emit strokeDone();
}
void ScratchPad::evaluateCircle() {
    if (m_cur.size() < 12) { m_result = "Draw one full circle around the target."; emit testResultChanged(); return; }
    double x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9;
    for (auto& s : m_cur) { x0 = std::min(x0, s.x); x1 = std::max(x1, s.x); y0 = std::min(y0, s.y); y1 = std::max(y1, s.y); }
    const double w = x1 - x0, h = y1 - y0;
    if (w < 40 || h < 40) { m_result = "Too small: draw a bigger circle."; emit testResultChanged(); return; }
    const double ratio = w / h;
    QString verdict;
    if (std::fabs(ratio - 1.0) < 0.06) verdict = "Round enough. The tablet area and screen look correctly matched.";
    else if (ratio > 1.0) verdict = "Wider than tall: the tablet area is stretched horizontally. In the driver, set the tablet area to keep the screen's aspect ratio (Screen Ratio / Force Proportions).";
    else verdict = "Taller than wide: the tablet area is stretched vertically. In the driver, set the tablet area to keep the screen's aspect ratio (Screen Ratio / Force Proportions).";
    m_result = QString("Your circle measured %1 x %2 px (width / height = %3). %4").arg(int(w)).arg(int(h)).arg(ratio, 0, 'f', 2).arg(verdict);
    emit testResultChanged();
}
void ScratchPad::evaluateCorner(const QPointF& p) {
    const QPointF c[4] = {{24, 24}, {width() - 24.0, 24}, {24, height() - 24.0}, {width() - 24.0, height() - 24.0}};
    int best = 0;
    for (int i = 1; i < 4; ++i) if (QLineF(c[i], p).length() < QLineF(c[best], p).length()) best = i;
    const double d = QLineF(c[best], p).length();
    m_cornerHits << p;
    static const char* names[] = {"top-left", "top-right", "bottom-left", "bottom-right"};
    m_result = QString("Last tap: %1 corner, %2 px from the mark. %3").arg(names[best]).arg(d, 0, 'f', 0)
                   .arg(d < 10 ? "Good." : "More than 10 px off: re-check the tablet area in the driver (it should map to the whole screen or the area you chose).");
    emit testResultChanged();
}
void ScratchPad::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.drawImage(0, 0, m_view);
    const Theme th = AppState::I().theme();
    p.setRenderHint(QPainter::Antialiasing, true);
    if (m_test == 1) {
        const QPointF c(width() / 2.0, height() / 2.0);
        const double r = std::min(width(), height()) * 0.33;
        p.setPen(QPen(QColor(0, 150, 120, 160), 2, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(c, r, r);
        p.drawLine(c - QPointF(8, 0), c + QPointF(8, 0));
        p.drawLine(c - QPointF(0, 8), c + QPointF(0, 8));
    } else if (m_test == 2) {
        const QPointF c[4] = {{24, 24}, {width() - 24.0, 24}, {24, height() - 24.0}, {width() - 24.0, height() - 24.0}};
        p.setPen(QPen(QColor(0, 150, 120, 200), 2));
        for (auto& q : c) { p.drawEllipse(q, 10, 10); p.drawLine(q - QPointF(14, 0), q + QPointF(14, 0)); p.drawLine(q - QPointF(0, 14), q + QPointF(0, 14)); }
    } else if (m_view == m_base && !m_contact) {
        p.setPen(QColor(120, 120, 120));
        p.drawText(rect(), Qt::AlignCenter, "Draw here with the pen.\nPressure is shown live below.");
    }
    p.setPen(QPen(th.border, 1));
    p.setBrush(Qt::NoBrush);
    p.drawRect(rect().adjusted(0, 0, -1, -1));
    // high-contrast brush outline (double edge) - drawn on the pad only, never in exports
    if (m_hoverValid) {
        const double d = std::min(AppState::I().size(BrushKind::Paint), 40.0);
        p.setPen(QPen(Qt::black, 3));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(m_hover, d / 2, d / 2);
        p.setPen(QPen(Qt::white, 1.2));
        p.drawEllipse(m_hover, d / 2, d / 2);
        p.setPen(QPen(Qt::black, 3)); p.drawPoint(m_hover);
        p.setPen(QPen(Qt::white, 1)); p.drawPoint(m_hover);
    }
}

// =================================================================== CaptureBox
CaptureBox::CaptureBox(QWidget* parent) : QFrame(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setMinimumHeight(54);
    setFrameShape(QFrame::StyledPanel);
    m_text = "Not capturing";
}
void CaptureBox::paintEvent(QPaintEvent*) {
    QPainter p(this);
    const Theme th = AppState::I().theme();
    p.fillRect(rect(), m_armed ? th.panelAlt : th.workspace);
    p.setPen(QPen(m_armed ? th.accent : th.border, m_armed ? 2 : 1));
    p.drawRect(rect().adjusted(1, 1, -1, -1));
    p.setPen(th.text);
    p.drawText(rect().adjusted(8, 0, -8, 0), Qt::AlignCenter | Qt::TextWordWrap, m_text);
}
void CaptureBox::keyPressEvent(QKeyEvent* e) {
    if (!m_armed) { QFrame::keyPressEvent(e); return; }
    const int k = e->key();
    if (k == Qt::Key_Control || k == Qt::Key_Shift || k == Qt::Key_Alt || k == Qt::Key_Meta) return;   // wait for the real key
    if (k == Qt::Key_Escape && !e->modifiers()) { m_armed = false; m_text = "Cancelled"; update(); emit cancelled(); return; }
    RingEvent ev;
    ev.kind = RingEvent::Key;
    ev.mods = e->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier);
    ev.key = QKeySequence(int(ev.mods) | k).toString(QKeySequence::PortableText);
    m_armed = false;
    m_text = "Captured: " + ev.key;
    update();
    emit captured(ev);
}
void CaptureBox::wheelEvent(QWheelEvent* e) {
    if (!m_armed) { e->ignore(); return; }
    if (e->angleDelta().y() == 0) return;
    RingEvent ev;
    ev.kind = RingEvent::Wheel;
    ev.wheelSign = e->angleDelta().y() > 0 ? 1 : -1;
    ev.mods = e->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier);
    m_armed = false;
    m_text = "Captured: " + ev.text();
    update();
    emit captured(ev);
    e->accept();
}
void CaptureBox::focusOutEvent(QFocusEvent*) {
    if (m_armed) { m_armed = false; m_text = "Stopped waiting (the box lost focus)"; update(); emit cancelled(); }
}

// =================================================================== TabletDialog
static QString presetName(CurvePreset p) {
    switch (p) { case CurvePreset::Soft: return "Soft"; case CurvePreset::Firm: return "Firm"; case CurvePreset::Custom: return "Custom"; default: return "Linear"; }
}

TabletDialog::TabletDialog(QWidget* parent, int startPage) : QDialog(parent), m_cfg(AppState::I().tablet) {
    setWindowTitle("Settings - Tablet");
    resize(920, 700);
    auto* lay = new QVBoxLayout(this);
    m_use = new QCheckBox("I use a pen tablet");
    m_use->setToolTip("Turn this off to draw with a mouse or touchpad only");
    lay->addWidget(m_use);
    auto* tabs = new QTabWidget;
    lay->addWidget(tabs, 1);
    tabs->addTab(buildDevicePage(), "Device");
    tabs->addTab(buildPadPage(), "Scratch pad && curve");
    tabs->addTab(buildTryPage(), "Try My Stroke");
    tabs->addTab(buildChecklistPage(), "No pressure?");
    tabs->addTab(buildRatioPage(), "Screen ratio");
    tabs->addTab(buildKeysPage(), "Express keys");
    tabs->addTab(buildRingPage(), "Touch ring");
    tabs->setCurrentIndex(std::clamp(startPage, 0, tabs->count() - 1));
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    lay->addWidget(bb);
    auto syncUse = [this, tabs] {
        const bool on = m_cfg.usesTablet();
        m_use->setChecked(on);
        m_api->setCurrentIndex(std::max(0, m_api->findData(int(m_cfg.api))));
        for (int i = 1; i < tabs->count(); ++i) tabs->setTabEnabled(i, on);    // Device also holds the mouse options
        if (InputRouter::instance()) InputRouter::instance()->setApiPref(m_cfg.api);
    };
    connect(m_use, &QCheckBox::clicked, this, [this, syncUse](bool on) { m_cfg.setUsesTablet(on); syncUse(); });
    connect(m_api, QOverload<int>::of(&QComboBox::activated), this, [this, syncUse](int) {
        const ApiPref picked = ApiPref(m_api->currentData().toInt());
        if (picked == ApiPref::MouseOnly) m_cfg.setUsesTablet(false); else m_cfg.api = picked;
        syncUse();
    });
    syncUse();
    connect(bb, &QDialogButtonBox::accepted, this, [this] {
        m_cfg.firstRunDone = m_cfg.askedUse = true;
        AppState::I().setTablet(m_cfg);
        AppState::I().save();
        accept();
    });
    connect(bb, &QDialogButtonBox::rejected, this, [this] {
        // Cancel keeps nothing, but still remembers that the first-run test was seen so it does not nag again.
        TabletConfig c = AppState::I().tablet;
        if (!c.firstRunDone) { c.firstRunDone = true; AppState::I().setTablet(c); AppState::I().save(); }
        if (InputRouter::instance()) InputRouter::instance()->setApiPref(c.api);    // undo what was being tried out
        reject();
    });
    connect(&m_timer, &QTimer::timeout, this, [this] { refreshStatus(); });
    m_timer.start(250);
    refreshStatus();
}

QWidget* TabletDialog::buildDevicePage() {
    auto* w = new QWidget;
    auto* l = new QVBoxLayout(w);
    auto* form = new QFormLayout;
    m_profile = new QComboBox;
    for (const TabletProfile& p : tabletProfiles()) m_profile->addItem(p.name, p.id);
    m_profile->setCurrentIndex(std::max(0, m_profile->findData(m_cfg.profileId)));
    form->addRow("Profile (what you told the app you own)", m_profile);
    m_profileInfo = new QLabel;
    m_profileInfo->setWordWrap(true);
    m_profileInfo->setObjectName("dim");
    form->addRow(m_profileInfo);
    m_api = new QComboBox;
    m_api->addItem("Automatic (Windows Ink first, then Qt tablet events)", int(ApiPref::Auto));
    m_api->addItem("Windows Ink only (WM_POINTER)", int(ApiPref::WindowsInk));
    m_api->addItem("Qt tablet events only", int(ApiPref::QtTablet));
    m_api->addItem("Mouse only (ignore the pen API)", int(ApiPref::MouseOnly));
    m_api->setCurrentIndex(std::max(0, m_api->findData(int(m_cfg.api))));
    form->addRow("Input API preference", m_api);
    l->addLayout(form);
    auto* ob = new QLabel("<b>Observed by this app</b> (this is what the machine actually reported - it can differ from the profile above)");
    ob->setWordWrap(true);
    l->addWidget(ob);
    m_observed = new QLabel;
    m_observed->setWordWrap(true);
    m_observed->setTextInteractionFlags(Qt::TextSelectableByMouse);
    l->addWidget(m_observed);
    m_apiNote = new QLabel;
    m_apiNote->setWordWrap(true);
    m_apiNote->setObjectName("dim");
    l->addWidget(m_apiNote);
    // cursor + handedness
    auto* f2 = new QFormLayout;
    auto* cur = new QComboBox;
    cur->addItems({"High-contrast outline", "Dot", "Crosshair", "Outline with centre dot"});
    cur->setCurrentIndex(int(m_cfg.cursor));
    f2->addRow("Brush cursor", cur);
    m_left = new QCheckBox("Left-handed workspace (panels mirrored, key guide reversed)");
    m_left->setChecked(m_cfg.leftHanded);
    f2->addRow(m_left);
    auto* mp = new QDoubleSpinBox;
    mp->setRange(0.05, 1.0); mp->setSingleStep(0.05); mp->setValue(m_cfg.mousePressure);
    f2->addRow("Pressure used for a mouse", mp);
    auto* np = new QDoubleSpinBox;
    np->setRange(0.05, 1.0); np->setSingleStep(0.05); np->setValue(m_cfg.noPressurePenValue);
    f2->addRow("Pressure used when a pen reports none", np);
    l->addLayout(f2);
    // executable path
    auto* pr = new QHBoxLayout;
    m_exePath = new QLabel(QCoreApplication::applicationFilePath());
    m_exePath->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_exePath->setWordWrap(true);
    auto* copy = new QPushButton("Copy path");
    pr->addWidget(new QLabel("Program file:"));
    pr->addWidget(m_exePath, 1);
    pr->addWidget(copy);
    l->addLayout(pr);
    auto* hint = new QLabel("If your driver supports per-application settings, add <b>WIISBPaint.exe</b> using the path above, and keep Windows Ink enabled in the driver for pressure.");
    hint->setWordWrap(true);
    hint->setObjectName("dim");
    l->addWidget(hint);
    l->addStretch(1);
    connect(copy, &QPushButton::clicked, this, [this] { QApplication::clipboard()->setText(QDir::toNativeSeparators(QCoreApplication::applicationFilePath())); });
    connect(m_profile, QOverload<int>::of(&QComboBox::activated), this, [this](int) { m_cfg.profileId = m_profile->currentData().toString(); refreshStatus(); });
    connect(cur, QOverload<int>::of(&QComboBox::activated), this, [this](int i) { m_cfg.cursor = CursorStyle(i); });
    connect(m_left, &QCheckBox::toggled, this, [this](bool b) { m_cfg.leftHanded = b; rebuildKeyTable(); });
    connect(mp, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double v) { m_cfg.mousePressure = float(v); });
    connect(np, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double v) { m_cfg.noPressurePenValue = float(v); });
    return w;
}

void TabletDialog::refreshStatus() {
    const TabletProfile& pr = profileById(m_cfg.profileId);
    QStringList lines;
    lines << pr.summary;
    if (pr.activeWidthIn > 0) lines << QString("Active area %1 x %2 in. Advertised pressure levels: %3. Tilt: %4. Express keys: %5. Pen buttons: %6. Touch ring: %7. Round function key: %8.")
        .arg(pr.activeWidthIn).arg(pr.activeHeightIn).arg(pr.advertisedLevels).arg(pr.tilt ? "yes" : "no (this model does not report tilt)")
        .arg(pr.expressKeys).arg(pr.penButtons).arg(pr.ring ? "yes" : "no").arg(pr.roundKey ? "yes" : "no");
    m_profileInfo->setText(lines.join("\n"));
    const InputStatus* s = InputRouter::instance() ? &InputRouter::instance()->status() : nullptr;
    QString obs;
    if (!m_cfg.usesTablet()) {
        obs = "Pen input is switched off. Tick \"I use a pen tablet\" above to switch it on.";
    } else if (!s || !s->sawPen) {
        obs = s && s->sawMouseOnly ? "Waiting for pen input. Only mouse input has been seen so far - touch the pen to the tablet." : "Waiting for pen input. Move the pen over this window or draw on the scratch pad.";
    } else {
        obs = QString("API in use: %1\nDevice: %2\nPressure data: %3\nRaw pressure seen: last %4 of max %5 (%6)\nPen buttons now: barrel %7, eraser end %8\nEvents received: %9")
                  .arg(apiName(s->lastApi)).arg(s->device.isEmpty() ? "(driver did not name it)" : s->device)
                  .arg(s->sawPressureData ? (s->sawPressureVary ? "yes, and it varies with pressure" : "reported, but has not varied yet - press harder / lighter") : "NOT reported by this API")
                  .arg(s->lastRaw).arg(s->rawMax).arg(s->rawMax ? "this is the API's range, not the tablet's advertised level count" : "normalised")
                  .arg(s->barrel ? "down" : "up").arg(s->eraserEnd ? "yes" : "no").arg(s->events);
    }
    m_observed->setText(obs);
    m_apiNote->setText("The profile above only controls the key guide and wording. Pressure behaviour always comes from the observed API. This build reads pen data through Windows Ink (WM_POINTER) and, as a fallback, Qt tablet events. WinTab is not implemented.");
    if (m_pressureText && s) {
        // pressure readout is updated from the pad signal; here we only reset it when idle
        if (!s->inContact && QDateTime::currentMSecsSinceEpoch() - s->lastEventMs > 400) { if (m_pressureBar) m_pressureBar->setValue(0); }
    }
}

QWidget* TabletDialog::buildPadPage() {
    auto* w = new QWidget;
    auto* l = new QHBoxLayout(w);
    auto* left = new QVBoxLayout;
    m_pad = new ScratchPad;
    left->addWidget(m_pad, 1);
    m_pressureBar = new QProgressBar;
    m_pressureBar->setRange(0, 1000);
    m_pressureBar->setTextVisible(false);
    m_pressureText = new QLabel("Pressure: -");
    auto* row = new QHBoxLayout;
    row->addWidget(m_pressureText, 1);
    auto* clr = new QPushButton("Clear pad");
    row->addWidget(clr);
    left->addWidget(m_pressureBar);
    left->addLayout(row);
    l->addLayout(left, 3);
    auto* right = new QVBoxLayout;
    right->addWidget(new QLabel("<b>Pressure response</b>"));
    m_preset = new QComboBox;
    for (CurvePreset p : {CurvePreset::Soft, CurvePreset::Linear, CurvePreset::Firm, CurvePreset::Custom}) m_preset->addItem(presetName(p), int(p));
    m_preset->setCurrentIndex(int(m_cfg.preset));
    right->addWidget(m_preset);
    m_curve = new CurveEditor;
    m_curve->setCurve(m_cfg.preset == CurvePreset::Custom ? m_cfg.custom : m_cfg.effectiveCurve());
    right->addWidget(m_curve, 1);
    auto* reset = new QPushButton("Reset to Linear");
    right->addWidget(reset);
    auto* note = new QLabel("Soft: light pressure gives more. Firm: needs more pressure. Dragging a point switches to Custom.");
    note->setWordWrap(true);
    note->setObjectName("dim");
    right->addWidget(note);
    l->addLayout(right, 2);
    connect(clr, &QPushButton::clicked, this, [this] { m_pad->clearPad(); });
    connect(m_pad, &ScratchPad::pressure, this, [this](float raw, float adj, bool contact) {
        m_pressureBar->setValue(contact ? int(adj * 1000) : 0);
        m_pressureText->setText(contact ? QString("Pressure: raw %1%  ->  after curve %2%").arg(int(raw * 100 + 0.5f)).arg(int(adj * 100 + 0.5f)) : "Pressure: pen not touching");
        m_curve->setMarker(raw, contact);
    });
    connect(m_preset, QOverload<int>::of(&QComboBox::activated), this, [this](int i) {
        m_cfg.preset = CurvePreset(i);
        if (m_cfg.preset != CurvePreset::Custom) m_curve->setCurve(m_cfg.effectiveCurve());
        else m_curve->setCurve(m_cfg.custom);
    });
    connect(m_curve, &CurveEditor::curveEdited, this, [this](const Curve& c) {
        m_cfg.custom = c;
        m_cfg.preset = CurvePreset::Custom;
        m_preset->setCurrentIndex(int(CurvePreset::Custom));
    });
    connect(reset, &QPushButton::clicked, this, [this] {
        m_cfg.preset = CurvePreset::Linear;
        m_cfg.custom = Curve::linear();
        m_preset->setCurrentIndex(int(CurvePreset::Linear));
        m_curve->setCurve(Curve::linear());
    });
    return w;
}

QWidget* TabletDialog::buildTryPage() {
    auto* w = new QWidget;
    auto* l = new QVBoxLayout(w);
    auto* intro = new QLabel("Draw one stroke on the Scratch pad page, then come back here. The same recorded stroke is replayed with two different settings so you can see the difference without drawing again.");
    intro->setWordWrap(true);
    l->addWidget(intro);
    auto* row = new QHBoxLayout;
    auto mk = [&](QComboBox*& sel, QLabel*& img, const char* title, int def) {
        auto* v = new QVBoxLayout;
        v->addWidget(new QLabel(title));
        sel = new QComboBox;
        sel->addItems({"Soft", "Linear", "Firm", "Your custom curve", "Linear + stabiliser 40", "Firm + stabiliser 40"});
        sel->setCurrentIndex(def);
        v->addWidget(sel);
        img = new QLabel;
        img->setMinimumSize(380, 260);
        img->setAlignment(Qt::AlignCenter);
        img->setFrameShape(QFrame::StyledPanel);
        v->addWidget(img, 1);
        row->addLayout(v);
    };
    mk(m_tryASel, m_tryA, "Setting A", 1);
    mk(m_tryBSel, m_tryB, "Setting B", 0);
    l->addLayout(row, 1);
    auto* btns = new QHBoxLayout;
    auto* replay = new QPushButton("Replay my last stroke");
    auto* useA = new QPushButton("Use A");
    auto* useB = new QPushButton("Use B");
    btns->addWidget(replay);
    btns->addStretch(1);
    btns->addWidget(useA);
    btns->addWidget(useB);
    l->addLayout(btns);
    auto* n = new QLabel("Choosing A or B only changes your tablet settings. It does not touch any open document.");
    n->setObjectName("dim");
    l->addWidget(n);
    auto apply = [this](QComboBox* sel) {
        const int i = sel->currentIndex();
        if (i == 0) { m_cfg.preset = CurvePreset::Soft; }
        else if (i == 1 || i == 4) { m_cfg.preset = CurvePreset::Linear; }
        else if (i == 2 || i == 5) { m_cfg.preset = CurvePreset::Firm; }
        else m_cfg.preset = CurvePreset::Custom;
        m_preset->setCurrentIndex(int(m_cfg.preset));
        m_curve->setCurve(m_cfg.preset == CurvePreset::Custom ? m_cfg.custom : m_cfg.effectiveCurve());
        if (i >= 4) AppState::I().setStabilisation(40);
    };
    connect(replay, &QPushButton::clicked, this, [this] { runTry(); });
    connect(m_tryASel, QOverload<int>::of(&QComboBox::activated), this, [this](int) { runTry(); });
    connect(m_tryBSel, QOverload<int>::of(&QComboBox::activated), this, [this](int) { runTry(); });
    connect(useA, &QPushButton::clicked, this, [=] { apply(m_tryASel); });
    connect(useB, &QPushButton::clicked, this, [=] { apply(m_tryBSel); });
    return w;
}

void TabletDialog::runTry() {
    const auto& s = m_pad->lastStroke();
    if (s.size() < 3) {
        m_tryA->setText("Draw a stroke on the Scratch pad page first.");
        m_tryB->setText("Draw a stroke on the Scratch pad page first.");
        return;
    }
    auto render = [&](QComboBox* sel, QLabel* out) {
        Curve c = Curve::linear();
        double stab = 0;
        switch (sel->currentIndex()) {
        case 0: c = Curve::soft(); break;
        case 1: c = Curve::linear(); break;
        case 2: c = Curve::firm(); break;
        case 3: c = m_cfg.custom; break;
        case 4: c = Curve::linear(); stab = 40; break;
        case 5: c = Curve::firm(); stab = 40; break;
        }
        const Theme th = AppState::I().theme();
        const QImage img = renderRecordedStroke(s, AppState::I().paintBrush(), std::min(AppState::I().size(BrushKind::Paint), 40.0), QColor(20, 22, 26),
                                                th.dark ? QColor(0xf4f1ea) : Qt::white, QSize(380, 260), c, stab);
        out->setPixmap(QPixmap::fromImage(img));
    };
    render(m_tryASel, m_tryA);
    render(m_tryBSel, m_tryB);
}

QWidget* TabletDialog::buildChecklistPage() {
    auto* w = new QWidget;
    auto* l = new QVBoxLayout(w);
    auto* t = new QTextBrowser;
    t->setOpenExternalLinks(false);
    t->setHtml(
        "<h3>The pen draws but every stroke is the same thickness</h3>"
        "<p>Work through these in order. After each step, go to <b>Scratch pad &amp; curve</b> and press lightly then firmly.</p>"
        "<ol>"
        "<li><b>Device page says 'Waiting for pen input'?</b> The app has not seen the pen at all. Check the USB cable, that the driver is running, and that the pen tip is within about 10 mm of the tablet.</li>"
        "<li><b>It says Mouse only?</b> The driver is sending mouse events. Open the GAOMON driver and turn <b>Windows Ink</b> on for the pen, then restart the driver and this app.</li>"
        "<li><b>It says pressure data is NOT reported?</b> Same fix: Windows Ink must be enabled in the driver. Some drivers have a separate switch for each application.</li>"
        "<li><b>Pressure is reported but never reaches the top (or is too sensitive)?</b> Pick Soft or Firm on the Scratch pad page, or drag the curve.</li>"
        "<li><b>Pressure works here but not in a brush?</b> The brush may have 'Pressure to size' at 0. Open the brush editor &gt; Dynamics. Blue Draft, Graphite HB and Ribbon Ink use pressure by default.</li>"
        "<li><b>Another app (Clip Studio, Krita, a screen recorder, remote desktop) is open?</b> Close it - some tablet drivers give pressure to one app at a time.</li>"
        "<li><b>Still stuck?</b> Set 'Input API preference' on the Device page to <i>Qt tablet events only</i> and test again; if that works, report which API did.</li>"
        "</ol>"
        "<p>Nothing on this page changes your drawings.</p>");
    l->addWidget(t);
    return w;
}

QWidget* TabletDialog::buildRatioPage() {
    auto* w = new QWidget;
    auto* l = new QVBoxLayout(w);
    auto* t = new QLabel(
        "<b>Monitor and Screen Ratio</b><br>A screenless tablet maps its whole active area to your screen. If the area and the screen have different shapes, "
        "circles become ovals. The M10K 2018 area is 10 x 6.25 in (16:10). A 16:9 monitor is slightly wider, so the driver either stretches (wrong) or crops the tablet area (right).<br>"
        "In the GAOMON driver: choose the correct monitor, then enable the option that keeps the screen's proportions (Screen Ratio / Force Proportions) so the working area is cropped instead of stretched.");
    t->setWordWrap(true);
    l->addWidget(t);
    auto* row = new QHBoxLayout;
    auto* circle = new QPushButton("Circle test");
    auto* corner = new QPushButton("Corner test");
    auto* clr = new QPushButton("Clear");
    row->addWidget(circle); row->addWidget(corner); row->addWidget(clr); row->addStretch(1);
    l->addLayout(row);
    m_ratioPad = new ScratchPad;
    m_ratioPad->setMinimumHeight(260);
    m_ratioPad->setTestMode(1);
    l->addWidget(m_ratioPad, 1);
    m_ratioResult = new QLabel("Draw one circle around the dashed target.");
    m_ratioResult->setWordWrap(true);
    l->addWidget(m_ratioResult);
    connect(circle, &QPushButton::clicked, this, [this] { m_ratioPad->setTestMode(1); m_ratioResult->setText("Draw one circle around the dashed target."); });
    connect(corner, &QPushButton::clicked, this, [this] { m_ratioPad->setTestMode(2); m_ratioResult->setText("Touch the pen tip on each corner mark."); });
    connect(clr, &QPushButton::clicked, this, [this] { m_ratioPad->clearPad(); });
    connect(m_ratioPad, &ScratchPad::testResultChanged, this, [this] { if (!m_ratioPad->testResult().isEmpty()) m_ratioResult->setText(m_ratioPad->testResult()); });
    return w;
}

void TabletDialog::rebuildKeyTable() {
    if (!m_keyTable) return;
    auto& g = AppState::I().keyGuide;
    QVector<int> order;
    for (int i = 0; i < g.size(); ++i) order << i;
    if (m_cfg.leftHanded) {
        // Reverse the physical order of the ten numbered keys so Key 1 is nearest the hand on the other side.
        QVector<int> keys;
        for (int i = 0; i < g.size(); ++i) if (g[i].control.startsWith("Key ")) keys << i;
        QVector<int> rev = keys;
        std::reverse(rev.begin(), rev.end());
        for (int i = 0; i < keys.size(); ++i) order[keys[i]] = rev[i];
    }
    m_keyTable->blockSignals(true);
    m_keyTable->setRowCount(g.size());
    for (int r = 0; r < g.size(); ++r) {
        const int src = order[r];
        auto mk = [](const QString& s, bool edit) { auto* it = new QTableWidgetItem(s); if (!edit) it->setFlags(it->flags() & ~Qt::ItemIsEditable); return it; };
        m_keyTable->setItem(r, 0, mk(g[r].control + (m_cfg.leftHanded && g[r].control.startsWith("Key ") ? QString("  (shown mirrored)") : QString()), false));
        m_keyTable->setItem(r, 1, mk(g[src].driverSends, true));
        const CommandDef* d = ShortcutMap::I().def(g[src].actionId);
        m_keyTable->setItem(r, 2, mk(d ? d->text : g[src].description, false));
        m_keyTable->setItem(r, 3, mk(g[src].suggestion ? "suggested" : "edited", false));
    }
    m_keyTable->blockSignals(false);
}

QWidget* TabletDialog::buildKeysPage() {
    auto* w = new QWidget;
    auto* l = new QVBoxLayout(w);
    auto* t = new QLabel(
        "<b>Suggested layout for the GAOMON M10K 2018</b><br>Program each key in the GAOMON driver to send the shortcut in the 'Driver sends' column. "
        "This app never edits driver files. The round function key stays in the driver (it switches ring functions). "
        "Edit the middle column if you chose different keys - it is a note for you and it also rebinds the matching command inside this app.");
    t->setWordWrap(true);
    l->addWidget(t);
    m_keyTable = new QTableWidget;
    m_keyTable->setColumnCount(4);
    m_keyTable->setHorizontalHeaderLabels({"Control", "Driver sends", "App action", "Status"});
    m_keyTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_keyTable->verticalHeader()->hide();
    l->addWidget(m_keyTable, 1);
    auto* row = new QHBoxLayout;
    auto* reset = new QPushButton("Restore suggested layout");
    row->addWidget(reset);
    row->addStretch(1);
    l->addLayout(row);
    rebuildKeyTable();
    connect(m_keyTable, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* it) {
        if (it->column() != 1) return;
        auto& g = AppState::I().keyGuide;
        const int r = it->row();
        if (r < 0 || r >= g.size() || m_cfg.leftHanded) return;
        g[r].driverSends = it->text();
        g[r].suggestion = false;
        const QKeySequence ks(it->text(), QKeySequence::PortableText);
        if (!g[r].actionId.isEmpty() && !ks.isEmpty() && ShortcutMap::I().def(g[r].actionId)) {
            const QString conflict = ShortcutMap::I().conflictFor(ks, g[r].actionId);
            if (conflict.isEmpty()) ShortcutMap::I().setKeys(g[r].actionId, {ks});
        }
        m_keyTable->blockSignals(true);
        m_keyTable->item(r, 3)->setText("edited");
        m_keyTable->blockSignals(false);
    });
    connect(reset, &QPushButton::clicked, this, [this] {
        AppState::I().keyGuide = defaultKeyGuide();
        for (const auto& e : AppState::I().keyGuide)
            if (!e.actionId.isEmpty() && ShortcutMap::I().def(e.actionId)) ShortcutMap::I().setKeys(e.actionId, {QKeySequence(e.driverSends.split(" or ").first(), QKeySequence::PortableText)});
        rebuildKeyTable();
    });
    return w;
}

QWidget* TabletDialog::buildRingPage() {
    auto* w = new QWidget;
    auto* l = new QVBoxLayout(w);
    auto* t = new QLabel(
        "<b>Teach the touch ring</b><br>The ring has no standard events: depending on the driver it sends keys (for example [ and ]) or a mouse wheel. "
        "Pick a ring mode, press <i>Teach clockwise</i>, then turn the ring one notch clockwise while the box below is waiting. "
        "Do the same for anticlockwise. The app stores exactly what it received. The round key in the middle switches the mode inside the driver; "
        "this app mirrors that by letting you step the active mode with the same key you assigned.");
    t->setWordWrap(true);
    l->addWidget(t);
    auto* row = new QHBoxLayout;
    m_ringMode = new QComboBox;
    for (const RingMode& m : AppState::I().ringModes) m_ringMode->addItem(m.name);
    m_ringMode->setCurrentIndex(std::clamp(AppState::I().activeRingMode, 0, std::max(0, int(AppState::I().ringModes.size()) - 1)));
    row->addWidget(new QLabel("Ring mode"));
    row->addWidget(m_ringMode, 1);
    l->addLayout(row);
    auto* g = new QFormLayout;
    m_cwLabel = new QLabel;
    m_ccwLabel = new QLabel;
    auto* cw = new QPushButton("Teach clockwise");
    auto* ccw = new QPushButton("Teach anticlockwise");
    auto* clear = new QPushButton("Forget this mode");
    auto* r1 = new QHBoxLayout; r1->addWidget(m_cwLabel, 1); r1->addWidget(cw);
    auto* r2 = new QHBoxLayout; r2->addWidget(m_ccwLabel, 1); r2->addWidget(ccw);
    g->addRow("Clockwise sends", r1);
    g->addRow("Anticlockwise sends", r2);
    l->addLayout(g);
    m_capture = new CaptureBox;
    l->addWidget(m_capture);
    auto* act = new QLabel;
    act->setObjectName("dim");
    act->setWordWrap(true);
    m_ringHint = act;
    l->addWidget(act);
    l->addWidget(clear, 0, Qt::AlignLeft);
    l->addStretch(1);
    rebuildRingLabels();
    connect(m_ringMode, QOverload<int>::of(&QComboBox::activated), this, [this](int i) { AppState::I().activeRingMode = i; rebuildRingLabels(); });
    connect(cw, &QPushButton::clicked, this, [this] { m_capturing = "cw"; m_capture->arm("turn the ring one notch clockwise"); });
    connect(ccw, &QPushButton::clicked, this, [this] { m_capturing = "ccw"; m_capture->arm("turn the ring one notch anticlockwise"); });
    connect(clear, &QPushButton::clicked, this, [this] {
        auto& m = AppState::I().ringModes[m_ringMode->currentIndex()];
        m.cw = {}; m.ccw = {};
        rebuildRingLabels();
    });
    connect(m_capture, &CaptureBox::captured, this, [this](const RingEvent& e) {
        auto& m = AppState::I().ringModes[m_ringMode->currentIndex()];
        if (m_capturing == "cw") m.cw = e; else m.ccw = e;
        if (m.cw.kind != RingEvent::None && m.cw == m.ccw) m_ringHint->setText("Both directions sent the same thing. A wheel direction or key must differ between clockwise and anticlockwise - teach again.");
        rebuildRingLabels();
    });
    return w;
}
void TabletDialog::rebuildRingLabels() {
    const int i = m_ringMode->currentIndex();
    if (i < 0 || i >= AppState::I().ringModes.size()) return;
    const RingMode& m = AppState::I().ringModes[i];
    m_cwLabel->setText(m.cw.text());
    m_ccwLabel->setText(m.ccw.text());
    QString what = m.action == "brush_size" ? "changes the brush size (HUD shows e.g. 'Brush 24 px')"
                 : m.action == "zoom" ? "zooms the canvas around the cursor"
                 : m.action == "rotate" ? "rotates the view in 5 degree steps"
                 : m.action == "opacity" ? "changes the paint opacity" : m.action;
    m_ringHint->setText("This mode " + what + ". Partial wheel steps are accumulated, so smooth high-resolution wheels behave the same as notched ones.");
}

void TabletDialog::applyConfig() {}
} // namespace wp
