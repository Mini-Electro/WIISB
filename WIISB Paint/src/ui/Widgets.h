// Small reusable widgets: colour wheel + panel, size/opacity drag controls, pressure-curve editor, brush previews.
#pragma once
#include "core/Brush.h"
#include "core/Curve.h"
#include <QImage>
#include <QLineEdit>
#include <QPixmap>
#include <QSpinBox>
#include <QWidget>
#include <functional>

namespace wp {
// ---- hue ring + saturation/value square
class ColourWheel : public QWidget {
    Q_OBJECT
public:
    explicit ColourWheel(QWidget* parent = nullptr);
    QColor colour() const;
    void setColour(const QColor& c);
    QSize sizeHint() const override { return QSize(200, 200); }
    QSize minimumSizeHint() const override { return QSize(120, 120); }
signals:
    void colourChanged(const QColor& c, bool finished);
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void resizeEvent(QResizeEvent*) override;
private:
    void pick(const QPointF& p);
    QRectF squareRect() const;
    QPointF centre() const;
    double outerR() const;
    double innerR() const;
    double m_h = 0, m_s = 0, m_v = 0;
    enum { None, Ring, Square } m_drag = None;
    QImage m_ring;
    QImage m_square;
    double m_squareHue = -1;
};

// ---- colour panel: wheel, numeric entry, swatches
class ColourPanel : public QWidget {
    Q_OBJECT
public:
    explicit ColourPanel(QWidget* parent = nullptr);
private:
    void syncFromState();
    void setFromFields(bool fromHex);
    ColourWheel* m_wheel;
    QLineEdit* m_hex;
    QSpinBox *m_r, *m_g, *m_b, *m_hh, *m_ss, *m_vv;
    QWidget* m_swatches;
    QWidget* m_pinned;
    QWidget* m_fgBg;
    bool m_sync = false;
};

// ---- vertical drag control (size / opacity). Drag to change, double-click to type a value.
class VSlider : public QWidget {
    Q_OBJECT
public:
    explicit VSlider(const QString& title, QWidget* parent = nullptr);
    void setRange(double lo, double hi, bool curved);
    void setValue(double v);
    double value() const { return m_value; }
    void setSuffix(const QString& s) { m_suffix = s; update(); }
    void setDecimals(int d) { m_dec = d; }
    QSize sizeHint() const override { return QSize(44, 150); }
signals:
    void valueChanged(double v);
    void dragging(bool on);
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
private:
    double toFrac(double v) const;
    double fromFrac(double f) const;
    void setFromY(double y);
    QString title_, m_suffix;
    double m_lo = 0, m_hi = 1, m_value = 0.5;
    bool m_curved = false;
    int m_dec = 0;
    bool m_drag = false;
    QLineEdit* m_edit = nullptr;
};

// ---- pressure response curve editor (also used for per-brush curves)
class CurveEditor : public QWidget {
    Q_OBJECT
public:
    explicit CurveEditor(QWidget* parent = nullptr);
    void setCurve(const Curve& c) { m_curve = c; update(); }
    const Curve& curve() const { return m_curve; }
    void setMarker(float x, bool active) { m_marker = x; m_markerOn = active; update(); }
    QSize sizeHint() const override { return QSize(220, 220); }
signals:
    void curveEdited(const Curve& c);
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
private:
    QRectF plot() const;
    QPointF toPlot(const QPointF& w) const;
    QPointF toWidget(const QPointF& p) const;
    int hit(const QPointF& w) const;
    Curve m_curve;
    int m_sel = -1;
    float m_marker = 0;
    bool m_markerOn = false;
};

// Renders one sample stroke of a preset with the real engine (same code path as the canvas).
QImage renderBrushSample(const BrushPreset& b, const QSize& size, const QColor& ink, const QColor& paper, double sizeOverride = -1,
                         const Curve& tablet = Curve::linear(), double pressureScale = 1.0);
// Renders a recorded stroke (positions, times, pressure) with a brush - used by "Try My Stroke".
struct RecordedSample { double x, y, t; float pressure; };
QImage renderRecordedStroke(const std::vector<RecordedSample>& s, const BrushPreset& b, double size, const QColor& ink, const QColor& paper,
                            const QSize& out, const Curve& tablet, double stab = -1);
} // namespace wp
