#include "Widgets.h"
#include "core/StrokeEngine.h"
#include "ui/AppState.h"
#include "ui/Icons.h"
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QToolButton>
#include <QPainterPath>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <cmath>

namespace wp {
namespace {
constexpr double kPi = 3.14159265358979323846;
}

// =================================================================== ColourWheel
ColourWheel::ColourWheel(QWidget* parent) : QWidget(parent) {
    setMinimumSize(120, 120);
    setCursor(Qt::CrossCursor);
}
QColor ColourWheel::colour() const { return QColor::fromHsvF(std::clamp(m_h, 0.0, 0.9999), m_s, m_v); }
void ColourWheel::setColour(const QColor& c) {
    float h, s, v;
    c.getHsvF(&h, &s, &v);
    if (s > 0.001f && v > 0.001f) m_h = h < 0 ? m_h : h;
    m_s = s; m_v = v;
    update();
}
QPointF ColourWheel::centre() const { return QPointF(width() / 2.0, height() / 2.0); }
double ColourWheel::outerR() const { return std::min(width(), height()) / 2.0 - 3; }
double ColourWheel::innerR() const { return outerR() * 0.80; }
QRectF ColourWheel::squareRect() const {
    const double half = innerR() * 0.70710678 * 0.97;
    return QRectF(centre().x() - half, centre().y() - half, half * 2, half * 2);
}
void ColourWheel::resizeEvent(QResizeEvent*) { m_ring = QImage(); m_square = QImage(); }
void ColourWheel::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const double dpr = devicePixelRatioF();
    if (m_ring.isNull() || m_ring.size() != size() * dpr) {
        m_ring = QImage(size() * dpr, QImage::Format_ARGB32_Premultiplied);
        m_ring.setDevicePixelRatio(dpr);
        m_ring.fill(0);
        QPainter rp(&m_ring);
        rp.setRenderHint(QPainter::Antialiasing, true);
        QConicalGradient g(centre(), 0);
        for (int i = 0; i <= 12; ++i) g.setColorAt(i / 12.0, QColor::fromHsvF(std::fmod(1.0 - i / 12.0, 1.0) * 0.9999, 1.0, 1.0));
        rp.setPen(QPen(QBrush(g), outerR() - innerR()));
        rp.drawEllipse(centre(), (outerR() + innerR()) / 2, (outerR() + innerR()) / 2);
    }
    p.drawImage(0, 0, m_ring);
    // saturation / value square for the current hue
    const QRectF sq = squareRect();
    if (m_square.isNull() || m_squareHue != m_h || m_square.size() != QSize(int(sq.width() * dpr), int(sq.height() * dpr))) {
        const int w = int(sq.width() * dpr), h = int(sq.height() * dpr);
        m_square = QImage(w, h, QImage::Format_ARGB32_Premultiplied);
        for (int y = 0; y < h; ++y) {
            QRgb* row = reinterpret_cast<QRgb*>(m_square.scanLine(y));
            for (int x = 0; x < w; ++x) row[x] = QColor::fromHsvF(std::clamp(m_h, 0.0, 0.9999), x / double(w - 1), 1.0 - y / double(h - 1)).rgba();
        }
        m_squareHue = m_h;
    }
    p.drawImage(sq, m_square);
    p.setPen(QPen(QColor(0, 0, 0, 120), 1));
    p.setBrush(Qt::NoBrush);
    p.drawRect(sq);
    // markers: hue on the ring, S/V on the square (double edge for contrast)
    const double ha = -m_h * 2 * kPi;
    const double hr = (outerR() + innerR()) / 2;
    const QPointF hp(centre().x() + std::cos(ha) * hr, centre().y() + std::sin(ha) * hr);
    p.setPen(QPen(Qt::black, 3)); p.drawEllipse(hp, 6, 6);
    p.setPen(QPen(Qt::white, 1.5)); p.drawEllipse(hp, 6, 6);
    const QPointF sp(sq.left() + m_s * sq.width(), sq.top() + (1.0 - m_v) * sq.height());
    p.setPen(QPen(Qt::black, 3)); p.drawEllipse(sp, 5, 5);
    p.setPen(QPen(Qt::white, 1.5)); p.drawEllipse(sp, 5, 5);
}
void ColourWheel::pick(const QPointF& pt) {
    if (m_drag == Ring) {
        const double a = std::atan2(pt.y() - centre().y(), pt.x() - centre().x());
        m_h = std::fmod(-a / (2 * kPi) + 1.0, 1.0);
    } else if (m_drag == Square) {
        const QRectF sq = squareRect();
        m_s = std::clamp((pt.x() - sq.left()) / sq.width(), 0.0, 1.0);
        m_v = 1.0 - std::clamp((pt.y() - sq.top()) / sq.height(), 0.0, 1.0);
    }
    update();
    emit colourChanged(colour(), false);
}
void ColourWheel::mousePressEvent(QMouseEvent* e) {
    const QPointF pt = e->position();
    const double d = std::hypot(pt.x() - centre().x(), pt.y() - centre().y());
    if (d >= innerR() - 2 && d <= outerR() + 3) m_drag = Ring;
    else if (squareRect().adjusted(-4, -4, 4, 4).contains(pt)) m_drag = Square;
    else m_drag = None;
    if (m_drag != None) pick(pt);
}
void ColourWheel::mouseMoveEvent(QMouseEvent* e) { if (m_drag != None) pick(e->position()); }
void ColourWheel::mouseReleaseEvent(QMouseEvent*) {
    if (m_drag != None) emit colourChanged(colour(), true);
    m_drag = None;
}


// =================================================================== swatch strips (no moc needed)
namespace {
class SwatchStrip : public QWidget {
public:
    std::function<QList<QColor>()> source;
    std::function<void(const QColor&, bool right)> onClick;
    int cell = 22;
    SwatchStrip() { setMouseTracking(false); setMinimumHeight(cell + 3); }
    QSize sizeHint() const override { return QSize(200, rowsNeeded() * (cell + 3)); }
    int perRow() const { return std::max(1, (width() + 3) / (cell + 3)); }
    int rowsNeeded() const { const int n = source ? int(source().size()) : 0; return std::max(1, (n + perRow() - 1) / perRow()); }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const Theme th = AppState::I().theme();
        const auto list = source ? source() : QList<QColor>();
        const int pr = perRow();
        for (int i = 0; i < list.size(); ++i) {
            const QRect r((i % pr) * (cell + 3), (i / pr) * (cell + 3), cell, cell);
            p.setPen(QPen(th.border, 1));
            p.setBrush(list[i]);
            p.drawRoundedRect(r, 4, 4);
        }
        const int need = rowsNeeded() * (cell + 3);
        if (minimumHeight() != need) { setMinimumHeight(need); }
    }
    void mousePressEvent(QMouseEvent* e) override {
        const auto list = source ? source() : QList<QColor>();
        const int pr = perRow();
        const int i = int(e->position().y()) / (cell + 3) * pr + int(e->position().x()) / (cell + 3);
        if (i >= 0 && i < list.size() && onClick) onClick(list[i], e->button() == Qt::RightButton);
    }
};
class FgBgWidget : public QWidget {
public:
    FgBgWidget() { setFixedSize(56, 40); setToolTip("Foreground / background colour - click to swap (X)"); }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const Theme th = AppState::I().theme();
        p.setPen(QPen(th.border, 1));
        p.setBrush(AppState::I().bg());
        p.drawRoundedRect(QRectF(20, 12, 34, 26), 4, 4);
        p.setPen(QPen(th.text, 1.4));
        p.setBrush(AppState::I().fg());
        p.drawRoundedRect(QRectF(2, 2, 34, 26), 4, 4);
    }
    void mousePressEvent(QMouseEvent*) override { AppState::I().swapColours(); }
};
} // namespace

// =================================================================== ColourPanel
ColourPanel::ColourPanel(QWidget* parent) : QWidget(parent) {
    AppState& st = AppState::I();
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(6, 6, 6, 6);
    lay->setSpacing(5);
    m_wheel = new ColourWheel;
    m_wheel->setMaximumHeight(210);
    lay->addWidget(m_wheel, 1);
    auto* row = new QHBoxLayout;
    m_fgBg = new FgBgWidget;
    row->addWidget(m_fgBg);
    m_hex = new QLineEdit;
    m_hex->setMaxLength(7);
    m_hex->setFixedWidth(84);
    m_hex->setToolTip("Hex colour, e.g. #ffd23f");
    row->addWidget(m_hex);
    row->addStretch(1);
    lay->addLayout(row);
    auto* numeric = new QWidget;
    auto* grid = new QGridLayout(numeric);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(3);
    auto mk = [&](const char* label, int max, QSpinBox*& sb, int r, int c) {
        sb = new QSpinBox;
        sb->setRange(0, max);
        sb->setButtonSymbols(QAbstractSpinBox::NoButtons);
        auto* l = new QLabel(label);
        l->setObjectName("dim");
        grid->addWidget(l, r, c * 2);
        grid->addWidget(sb, r, c * 2 + 1);
    };
    mk("R", 255, m_r, 0, 0); mk("G", 255, m_g, 0, 1); mk("B", 255, m_b, 0, 2);
    mk("H", 359, m_hh, 1, 0); mk("S", 255, m_ss, 1, 1); mk("V", 255, m_vv, 1, 2);
    numeric->setVisible(AppState::I().showNumericColour);
    lay->addWidget(numeric);
    auto* rl = new QLabel("Recent");
    rl->setObjectName("dim");
    lay->addWidget(rl);
    auto* rs = new SwatchStrip;
    rs->source = [] { return AppState::I().recentColours(); };
    rs->onClick = [](const QColor& c, bool) { AppState::I().setFg(c, true); };
    m_swatches = rs;
    lay->addWidget(rs);
    auto* ps = new SwatchStrip;
    ps->source = [] { return AppState::I().pinnedColours(); };
    ps->onClick = [](const QColor& c, bool right) {
        auto& s = AppState::I();
        if (right) { s.pinnedColours().removeAll(c); emit s.recentChanged(); }
        else s.setFg(c, true);
    };
    m_pinned = ps;
    lay->addWidget(ps);
    ps->setVisible(!AppState::I().pinnedColours().isEmpty());
    connect(&AppState::I(), &AppState::recentChanged, ps, [ps] { ps->setVisible(!AppState::I().pinnedColours().isEmpty()); });
    auto* pin = new QPushButton("Pin");
    pin->setToolTip("Pin the current colour to the palette (right-click a pinned swatch to remove it)");
    pin->setMaximumWidth(48);
    auto* num = new QToolButton;
    num->setObjectName("chip");
    num->setText("RGB");
    num->setCheckable(true);
    num->setChecked(AppState::I().showNumericColour);
    num->setToolTip("Show RGB / HSV number boxes");
    connect(num, &QToolButton::toggled, this, [numeric](bool on) { AppState::I().showNumericColour = on; numeric->setVisible(on); });
    row->addWidget(num);
    row->addWidget(pin);
    connect(pin, &QPushButton::clicked, this, [] {
        auto& s = AppState::I();
        if (!s.pinnedColours().contains(s.fg())) s.pinnedColours().append(s.fg());
        emit s.recentChanged();
    });
    connect(m_wheel, &ColourWheel::colourChanged, this, [this](const QColor& c, bool done) {
        if (m_sync) return;
        AppState::I().setFg(c, done);
    });
    for (QSpinBox* s : {m_r, m_g, m_b}) connect(s, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { if (!m_sync) setFromFields(false); });
    for (QSpinBox* s : {m_hh, m_ss, m_vv}) connect(s, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) {
        if (m_sync) return;
        AppState::I().setFg(QColor::fromHsv(std::clamp(m_hh->value(), 0, 359), std::clamp(m_ss->value(), 0, 255), std::clamp(m_vv->value(), 0, 255)), true);
    });
    connect(m_hex, &QLineEdit::editingFinished, this, [this] { if (!m_sync) setFromFields(true); });
    connect(&st, &AppState::colourChanged, this, &ColourPanel::syncFromState);
    connect(&st, &AppState::recentChanged, this, [this] { m_swatches->update(); m_pinned->update(); });
    syncFromState();
}
void ColourPanel::syncFromState() {
    m_sync = true;
    const QColor c = AppState::I().fg();
    m_wheel->setColour(c);
    m_hex->setText(c.name());
    m_r->setValue(c.red()); m_g->setValue(c.green()); m_b->setValue(c.blue());
    m_hh->setValue(std::max(0, c.hue())); m_ss->setValue(c.saturation()); m_vv->setValue(c.value());
    m_fgBg->update();
    m_swatches->update();
    m_sync = false;
}
void ColourPanel::setFromFields(bool fromHex) {
    QColor c;
    if (fromHex) {
        c = QColor(m_hex->text());
        if (!c.isValid()) { syncFromState(); return; }
    } else c = QColor(m_r->value(), m_g->value(), m_b->value());
    AppState::I().setFg(c, true);
}

// =================================================================== VSlider
VSlider::VSlider(const QString& title, QWidget* parent) : QWidget(parent), title_(title) {
    setMinimumWidth(40);
    setToolTip(title + ": drag up/down, scroll, or double-click to type a value");
}
double VSlider::toFrac(double v) const {
    const double t = (v - m_lo) / (m_hi - m_lo);
    return std::clamp(m_curved ? std::sqrt(std::clamp(t, 0.0, 1.0)) : t, 0.0, 1.0);
}
double VSlider::fromFrac(double f) const {
    f = std::clamp(f, 0.0, 1.0);
    return m_lo + (m_curved ? f * f : f) * (m_hi - m_lo);
}
void VSlider::setRange(double lo, double hi, bool curved) { m_lo = lo; m_hi = hi; m_curved = curved; update(); }
void VSlider::setValue(double v) { m_value = std::clamp(v, m_lo, m_hi); update(); }
void VSlider::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const Theme th = AppState::I().theme();
    const int top = 15, bottom = height() - 16;
    const QRectF track(width() / 2.0 - 8, top, 16, std::max(10, bottom - top));
    p.setPen(QPen(th.border, 1));
    p.setBrush(th.workspace);
    p.drawRoundedRect(track, 8, 8);
    const double f = toFrac(m_value);
    const double y = track.bottom() - f * track.height();
    p.setPen(Qt::NoPen);
    p.setBrush(th.accent);
    p.drawRoundedRect(QRectF(track.left() + 2, y, track.width() - 4, track.bottom() - y - 2), 6, 6);
    p.setBrush(th.text);
    p.drawEllipse(QPointF(track.center().x(), y), 8, 8);
    p.setBrush(th.accent);
    p.drawEllipse(QPointF(track.center().x(), y), 4, 4);
    QFont ft = font();
    ft.setPointSizeF(std::max(6.5, ft.pointSizeF() * 0.8));
    p.setFont(ft);
    p.setPen(th.textDim);
    p.drawText(QRect(0, 0, width(), top), Qt::AlignCenter, title_);
    p.setPen(th.text);
    p.drawText(QRect(0, bottom + 1, width(), 15), Qt::AlignCenter, QString::number(m_value, 'f', m_dec) + m_suffix);
}
void VSlider::setFromY(double y) {
    const int top = 15, bottom = height() - 16;
    const double f = 1.0 - (y - top - 0) / std::max(10, bottom - top);
    double v = fromFrac(f);
    if (m_dec == 0) v = std::round(v);
    if (std::fabs(v - m_value) > 1e-9) { m_value = std::clamp(v, m_lo, m_hi); emit valueChanged(m_value); update(); }
}
void VSlider::mousePressEvent(QMouseEvent* e) { m_drag = true; emit dragging(true); setFromY(e->position().y()); }
void VSlider::mouseMoveEvent(QMouseEvent* e) { if (m_drag) setFromY(e->position().y()); }
void VSlider::mouseReleaseEvent(QMouseEvent*) { if (m_drag) { m_drag = false; emit dragging(false); } }
void VSlider::wheelEvent(QWheelEvent* e) {
    const double step = e->angleDelta().y() > 0 ? 1 : -1;
    const double f = toFrac(m_value) + step * 0.02;
    double v = fromFrac(f);
    if (m_dec == 0) v = std::round(v) == std::round(m_value) ? m_value + step : std::round(v);
    m_value = std::clamp(v, m_lo, m_hi);
    emit valueChanged(m_value);
    update();
    e->accept();
}
void VSlider::mouseDoubleClickEvent(QMouseEvent*) {
    if (!m_edit) {
        m_edit = new QLineEdit(this);
        m_edit->setAlignment(Qt::AlignCenter);
        connect(m_edit, &QLineEdit::editingFinished, this, [this] {
            bool ok = false;
            const double v = m_edit->text().toDouble(&ok);
            if (ok) { m_value = std::clamp(v, m_lo, m_hi); emit valueChanged(m_value); }
            m_edit->hide();
            update();
        });
    }
    m_edit->setGeometry(2, height() / 2 - 12, width() - 4, 24);
    m_edit->setText(QString::number(m_value, 'f', m_dec));
    m_edit->show();
    m_edit->setFocus();
    m_edit->selectAll();
}

// =================================================================== CurveEditor
CurveEditor::CurveEditor(QWidget* parent) : QWidget(parent) {
    setMinimumSize(150, 150);
    setMouseTracking(true);
    setToolTip("Drag points to shape the response. Double-click to add a point, right-click a point to remove it.");
}
QRectF CurveEditor::plot() const { return QRectF(10, 8, width() - 20, height() - 18); }
QPointF CurveEditor::toPlot(const QPointF& w) const {
    const QRectF r = plot();
    return QPointF((w.x() - r.left()) / r.width(), 1.0 - (w.y() - r.top()) / r.height());
}
QPointF CurveEditor::toWidget(const QPointF& p) const {
    const QRectF r = plot();
    return QPointF(r.left() + p.x() * r.width(), r.top() + (1.0 - p.y()) * r.height());
}
int CurveEditor::hit(const QPointF& w) const {
    const auto& pts = m_curve.points();
    for (int i = 0; i < int(pts.size()); ++i) if (QLineF(toWidget(pts[i]), w).length() < 9) return i;
    return -1;
}
void CurveEditor::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const Theme th = AppState::I().theme();
    const QRectF r = plot();
    p.setPen(QPen(th.border, 1));
    p.setBrush(th.workspace);
    p.drawRect(r);
    p.setPen(QPen(th.border, 1, Qt::DotLine));
    for (int i = 1; i < 4; ++i) {
        p.drawLine(QPointF(r.left() + r.width() * i / 4, r.top()), QPointF(r.left() + r.width() * i / 4, r.bottom()));
        p.drawLine(QPointF(r.left(), r.top() + r.height() * i / 4), QPointF(r.right(), r.top() + r.height() * i / 4));
    }
    p.setPen(QPen(th.textDim, 1, Qt::DashLine));
    p.drawLine(r.bottomLeft(), r.topRight());
    QPainterPath path;
    for (int i = 0; i <= 120; ++i) {
        const double x = i / 120.0;
        const QPointF w = toWidget(QPointF(x, m_curve.eval(float(x))));
        if (i == 0) path.moveTo(w); else path.lineTo(w);
    }
    p.setPen(QPen(th.accent, 2.2));
    p.setBrush(Qt::NoBrush);
    p.drawPath(path);
    if (m_markerOn) {
        const QPointF a = toWidget(QPointF(m_marker, 0)), b = toWidget(QPointF(m_marker, m_curve.eval(m_marker)));
        p.setPen(QPen(th.text, 1));
        p.drawLine(a, b);
        p.setBrush(th.text);
        p.drawEllipse(b, 3.5, 3.5);
    }
    const auto& pts = m_curve.points();
    for (int i = 0; i < int(pts.size()); ++i) {
        p.setPen(QPen(th.panel, 2));
        p.setBrush(i == m_sel ? th.accent : th.text);
        p.drawEllipse(toWidget(pts[i]), 5, 5);
    }
}
void CurveEditor::mousePressEvent(QMouseEvent* e) {
    const int h = hit(e->position());
    if (e->button() == Qt::RightButton) {
        if (h > 0 && h < int(m_curve.points().size()) - 1) { m_curve.removePoint(h); m_sel = -1; update(); emit curveEdited(m_curve); }
        return;
    }
    m_sel = h;
    update();
}
void CurveEditor::mouseMoveEvent(QMouseEvent* e) {
    if (m_sel >= 0 && (e->buttons() & Qt::LeftButton)) {
        m_sel = m_curve.movePoint(m_sel, toPlot(e->position()));
        update();
        emit curveEdited(m_curve);
    }
}
void CurveEditor::mouseReleaseEvent(QMouseEvent*) { m_sel = -1; update(); }
void CurveEditor::mouseDoubleClickEvent(QMouseEvent* e) {
    if (hit(e->position()) >= 0) return;
    const QPointF p = toPlot(e->position());
    m_sel = m_curve.addPoint(QPointF(p.x(), m_curve.eval(float(p.x()))));
    update();
    emit curveEdited(m_curve);
}

// =================================================================== brush sample rendering (same engine as the canvas)
static QImage compositeCoverage(const Surface& cov, const QSize& size, const QColor& ink, const QColor& paper, float opacity) {
    QImage img(size, QImage::Format_ARGB32_Premultiplied);
    img.fill(paper);
    const int op = clamp255(int(opacity * 255.f + 0.5f));
    const u32 ip = ink.rgb() & 0xFFFFFF;
    for (int y = 0; y < size.height(); ++y) {
        u32* row = reinterpret_cast<u32*>(img.scanLine(y));
        for (int x = 0; x < size.width(); ++x) {
            const int c = pA(cov.pixel(x, y));
            if (!c) continue;
            const int a = mul255(c, op);
            row[x] = over(row[x], pack(a, mul255((ip >> 16) & 255, a), mul255((ip >> 8) & 255, a), mul255(ip & 255, a)));
        }
    }
    return img;
}

QImage renderBrushSample(const BrushPreset& b, const QSize& size, const QColor& ink, const QColor& paper, double sizeOverride, const Curve& tablet, double pressureScale) {
    const int w = size.width(), h = size.height();
    Surface cov(w, h, 0);
    StrokeParams sp;
    sp.brush = b;
    sp.size = sizeOverride > 0 ? sizeOverride : std::min(b.size, h * 0.5);
    sp.tabletCurve = tablet;
    sp.stabilisation = 0;
    const bool smudge = b.kind == BrushKind::Smudge;
    Surface layer(w, h, 0);
    if (smudge) {
        // two colour bands to blend across
        const u32 a = premultiply(255, ink.red(), ink.green(), ink.blue());
        const u32 c = premultiply(255, 60, 120, 220);
        for (int y = h / 4; y < h * 3 / 4; ++y)
            for (int x = w / 8; x < w * 7 / 8; ++x) layer.setPixel(x, y, (y < h / 2) ? a : c);
    }
    StrokeEngine eng(sp, smudge ? nullptr : &cov, smudge ? &layer : nullptr, nullptr, QRect(0, 0, w, h));
    const int n = 90;
    const double margin = std::max(10.0, std::min(h * 0.35, sp.size * 0.8));
    for (int i = 0; i <= n; ++i) {
        const double t = i / double(n);
        InputSample s;
        s.x = margin + (w - 2 * margin) * t;
        s.y = h / 2.0 + std::sin(t * 2 * kPi * 1.25) * h * 0.2;
        s.pressure = float(std::clamp(std::pow(std::sin(t * kPi), 0.85) * pressureScale, 0.02, 1.0));
        s.tMs = i * 6.0;
        if (i == 0) eng.begin(s); else eng.add(s);
    }
    eng.end();
    if (smudge) {
        QImage img(size, QImage::Format_ARGB32_Premultiplied);
        img.fill(paper);
        QImage l = layer.toImage();
        QPainter p(&img);
        p.drawImage(0, 0, l);
        return img;
    }
    const bool eraser = b.kind == BrushKind::Eraser;
    QImage img = compositeCoverage(cov, size, eraser ? QColor(120, 120, 120) : ink, paper, float(b.opacity));
    return img;
}

QImage renderRecordedStroke(const std::vector<RecordedSample>& s, const BrushPreset& b, double sz, const QColor& ink, const QColor& paper, const QSize& out,
                            const Curve& tablet, double stab) {
    if (s.size() < 1) { QImage e(out, QImage::Format_ARGB32_Premultiplied); e.fill(paper); return e; }
    double x0 = 1e18, y0 = 1e18, x1 = -1e18, y1 = -1e18;
    for (auto& p : s) { x0 = std::min(x0, p.x); y0 = std::min(y0, p.y); x1 = std::max(x1, p.x); y1 = std::max(y1, p.y); }
    const double m = sz * 0.8 + 6;
    const int w = std::max(8, int(x1 - x0 + 2 * m)), h = std::max(8, int(y1 - y0 + 2 * m));
    Surface cov(w, h, 0);
    StrokeParams sp;
    sp.brush = b;
    sp.size = sz;
    sp.tabletCurve = tablet;
    sp.stabilisation = stab;
    StrokeEngine eng(sp, &cov, nullptr, nullptr, QRect(0, 0, w, h));
    for (size_t i = 0; i < s.size(); ++i) {
        InputSample is{s[i].x - x0 + m, s[i].y - y0 + m, s[i].pressure, s[i].t};
        if (i == 0) eng.begin(is); else eng.add(is);
    }
    eng.end();
    QImage img = compositeCoverage(cov, QSize(w, h), ink, paper, float(b.opacity));
    QImage scaled(out, QImage::Format_ARGB32_Premultiplied);
    scaled.fill(paper);
    QPainter p(&scaled);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const double k = std::min(double(out.width()) / w, double(out.height()) / h);
    const QSizeF ts(w * k, h * k);
    p.drawImage(QRectF((out.width() - ts.width()) / 2, (out.height() - ts.height()) / 2, ts.width(), ts.height()), img);
    return scaled;
}
} // namespace wp
