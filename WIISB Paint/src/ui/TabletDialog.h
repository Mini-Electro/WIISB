// Settings > Tablet: profile vs observed device, scratch pad, response curves, Try My Stroke, checklists, key guide, ring teaching.
#pragma once
#include "ui/AppState.h"
#include "ui/Widgets.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFrame>
#include <QProgressBar>
#include <QDialog>
#include <QLabel>
#include <QTableWidget>
#include <QTabWidget>
#include <QTimer>
#include <memory>

namespace wp {
class StrokeEngine;

// A pad that draws with the real brush engine, fed through the same InputRouter as the canvas.
class ScratchPad : public QWidget {
    Q_OBJECT
public:
    explicit ScratchPad(QWidget* parent = nullptr);
    ~ScratchPad() override;
    const std::vector<RecordedSample>& lastStroke() const { return m_last; }
    void clearPad();
    void setTestMode(int mode) { m_test = mode; clearPad(); }   // 0 free, 1 circle, 2 corners
    QString testResult() const { return m_result; }
signals:
    void pressure(float raw, float adjusted, bool contact);
    void strokeDone();
    void testResultChanged();
protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void tabletEvent(QTabletEvent* e) override;
    void leaveEvent(QEvent*) override;
private:
    void onPointer(const PointerEvent& e);
    void begin(const PointerEvent& e);
    void finish();
    void rebuild();
    void evaluateCircle();
    void evaluateCorner(const QPointF& p);
    QImage m_base, m_view;
    std::unique_ptr<Surface> m_cov;
    std::unique_ptr<StrokeEngine> m_eng;
    std::vector<RecordedSample> m_cur, m_last;
    QPointF m_hover;
    bool m_hoverValid = false, m_contact = false;
    int m_test = 0;
    QString m_result;
    QList<QPointF> m_cornerHits;
    QPointF m_pad0;
};

class CaptureBox : public QFrame {
    Q_OBJECT
public:
    explicit CaptureBox(QWidget* parent = nullptr);
    void arm(const QString& what) { m_armed = true; m_what = what; setText("Waiting... " + what); setFocus(); }
    bool armed() const { return m_armed; }
    void setText(const QString& t) { m_text = t; update(); }
signals:
    void captured(const RingEvent& e);
    void cancelled();
protected:
    void paintEvent(QPaintEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void focusOutEvent(QFocusEvent*) override;
private:
    bool m_armed = false;
    QString m_what, m_text;
};

class TabletDialog : public QDialog {
    Q_OBJECT
public:
    explicit TabletDialog(QWidget* parent = nullptr, int startPage = 0);
private:
    QWidget* buildDevicePage();
    QWidget* buildPadPage();
    QWidget* buildTryPage();
    QWidget* buildChecklistPage();
    QWidget* buildRatioPage();
    QWidget* buildKeysPage();
    QWidget* buildRingPage();
    void refreshStatus();
    void applyConfig();
    void rebuildKeyTable();
    void rebuildRingLabels();
    void runTry();
    TabletConfig m_cfg;
    QTimer m_timer;
    QLabel *m_profileInfo, *m_observed, *m_apiNote, *m_exePath;
    QComboBox *m_profile, *m_api;
    ScratchPad* m_pad;
    ScratchPad* m_ratioPad;
    QLabel* m_ratioResult;
    QProgressBar* m_pressureBar = nullptr;
    QLabel* m_pressureText;
    QComboBox* m_preset;
    CurveEditor* m_curve;
    QLabel *m_tryA, *m_tryB;
    QComboBox *m_tryASel, *m_tryBSel;
    QTableWidget* m_keyTable = nullptr;
    QComboBox* m_ringMode;
    QLabel *m_cwLabel, *m_ccwLabel, *m_ringHint;
    CaptureBox* m_capture;
    QString m_capturing;   // "cw" / "ccw"
    QCheckBox* m_left;
    QCheckBox* m_use;
};
} // namespace wp
