// Brush library panel (real sample strokes, favourites, tags) and the brush editor dialog.
#pragma once
#include "ui/AppState.h"
#include "ui/Widgets.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QSlider>
#include <QToolButton>
#include <QDialog>
#include <QHash>
#include <QLineEdit>
#include <QWidget>

namespace wp {
class BrushList : public QWidget {
    Q_OBJECT
public:
    explicit BrushList(QWidget* parent = nullptr);
    void refresh();
    void setFilter(const QString& tag, bool favouritesOnly, const QString& text);
    QSize sizeHint() const override;
signals:
    void editRequested(const QString& id);
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
private:
    QList<const BrushPreset*> visible() const;
    QImage sampleFor(const BrushPreset& b);
    int rowHeight() const { return 40; }
    QString m_tag, m_text;
    bool m_favOnly = false;
    QHash<QString, QImage> m_cache;
};

class BrushPanel : public QWidget {
    Q_OBJECT
public:
    explicit BrushPanel(QWidget* parent = nullptr);
    void refresh();
    void editCurrent();
    void importBrush();
private:
    void rebuildTags();
    BrushList* m_list;
    QComboBox* m_tags;
    QLineEdit* m_search;
    QWidget* m_favs;
    QToolButton* m_favOnly;
};

// A label + slider + spin box row.
class NumRow : public QWidget {
    Q_OBJECT
public:
    NumRow(const QString& label, double lo, double hi, double step, int decimals, QWidget* parent = nullptr);
    void setValue(double v);
    double value() const { return m_v; }
signals:
    void changed(double v);
private:
    double m_v = 0;
    QSlider* m_slider;
    QDoubleSpinBox* m_spin;
    double m_lo, m_hi;
    bool m_sync = false;
};

class BrushEditor : public QDialog {
    Q_OBJECT
public:
    explicit BrushEditor(const QString& brushId, QWidget* parent = nullptr);
signals:
    void saved();
private:
    void load();
    void updatePreview();
    BrushPreset m_b;
    QString m_origId;
    QLabel* m_preview;
    QLineEdit* m_name;
    QLineEdit* m_tagsEdit;
    CurveEditor *m_sizeCurve, *m_opCurve, *m_flowCurve;
    QList<QPair<NumRow*, std::function<void(double)>>> m_rows;
    QCheckBox *m_follow, *m_square, *m_aa, *m_grid, *m_fav, *m_applyColour;
    QComboBox *m_texture, *m_kind;
    bool m_loading = false;
};
} // namespace wp
