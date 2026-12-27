// Small dialogs: new document, export, floating reference window.
#pragma once
#include "ui/AppState.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLineEdit>
#include <QLabel>
#include <QSpinBox>
#include <QWidget>

namespace wp {
struct NewDocParams {
    int width = 2000, height = 2000, dpi = 300;
    bool transparent = true;     // otherwise a removable white "Paper" layer is added
    QString name = "Untitled";   // project name shown on the tab (the file name is chosen when saving)
    bool animation = false;      // start as an animation (a timeline with one frame)
    int fps = 12;
};
class NewDocumentDialog : public QDialog {
    Q_OBJECT
public:
    explicit NewDocumentDialog(QWidget* parent = nullptr);
    NewDocParams params() const;
    void setAnimation(bool on) { m_animation->setChecked(on); }
private:
    void applyPreset(int i);
    QComboBox* m_preset;
    QSpinBox *m_w, *m_h, *m_dpi;
    QCheckBox* m_transparent;
    QLineEdit* m_name;
    QCheckBox* m_animation;
    QSpinBox* m_fps;
    QLabel* m_info;
    bool m_loading = false;
};

enum class ExportKind { Png, Jpeg };
struct ExportParams { ExportKind kind = ExportKind::Png; QColor matte = Qt::white; int quality = 92; };
class ExportDialog : public QDialog {
    Q_OBJECT
public:
    ExportDialog(const Document& doc, QWidget* parent = nullptr);
    ExportParams params() const;
private:
    void refreshPreview();
    const Document& m_doc;
    QComboBox *m_kind, *m_matte;
    QSpinBox* m_q;
    QLabel* m_prev;
    QLabel* m_note;
};

enum class AnimKind { Gif, PngSequence, Mp4 };
struct AnimExportParams {
    AnimKind kind = AnimKind::Gif;
    QColor matte;          // invalid = transparent background (GIF only; a video uses white then)
    bool loop = true;      // GIF only
};
class AnimExportDialog : public QDialog {
    Q_OBJECT
public:
    AnimExportDialog(const Document& doc, QWidget* parent = nullptr);
    AnimExportParams params() const;
private:
    void refresh();
    const Document& m_doc;
    QComboBox *m_kind, *m_matte;
    QCheckBox* m_loop;
    QLabel* m_info;
};

// Floating reference picture window with its own pan / zoom / eyedropper. Never part of exports or the project.
class ReferenceWindow : public QWidget {
    Q_OBJECT
public:
    explicit ReferenceWindow(QWidget* parent = nullptr);
    bool loadFile(const QString& path);
    void setImage(const QImage& img, const QString& title);
signals:
    void colourSampled(const QColor& c);
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
private:
    QTransform xf() const;
    QImage m_img;
    QPointF m_centre;
    double m_zoom = 1.0;
    bool m_fitted = false;
    bool m_touched = false;     // zoomed or moved by hand: keep that view when the size changes
    bool m_panning = false;
    QPointF m_last;
    bool m_eyedrop = false;
};
} // namespace wp
