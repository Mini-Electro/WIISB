// Reference pictures: a gallery beside the canvas, a zoomable view of the chosen one, and "show behind the drawing".
#pragma once
#include "ui/AppState.h"
#include <QImage>
#include <QStringList>
#include <QWidget>

class QCheckBox;
class QLabel;
class QListWidget;
class QSlider;
class QToolButton;

namespace wp {
class ReferenceWindow;

class ReferencePanel : public QWidget {
    Q_OBJECT
public:
    explicit ReferencePanel(QWidget* parent = nullptr);
    void setSession(DocSession* s);
    // Adds the pictures that can be read and selects the last one. Returns how many are now in the gallery because of this call.
    int addImages(const QStringList& paths);
    void chooseImages();
    bool pasteImage();
    void removeSelected();
    int count() const;
    void select(int row);
    QString selectedPath() const;
    QStringList paths() const;
    // Remembers this project's background picture; called after the project gets (or changes) its file name.
    void rememberFor(const DocSession* s) const;
    QCheckBox* backgroundBox() const { return m_behind; }
    QSlider* opacitySlider() const { return m_opacity; }

signals:
    void previewRequested(const QImage& img, const QString& title);
    void colourSampled(const QColor& c);
    void backgroundChanged();

protected:
    void showEvent(QShowEvent*) override;
    void dragEnterEvent(QDragEnterEvent*) override;
    void dropEvent(QDropEvent*) override;

private:
    void loadGallery();
    void saveGallery() const;
    void addThumb(const QString& path);
    int rowOf(const QString& path) const;
    void showSelected();
    void setBackground(const QString& path, const QImage& img);
    void sync();

    DocSession* m_s = nullptr;
    QImage m_img;               // the selected picture
    ReferenceWindow* m_view;
    QListWidget* m_list;
    QLabel *m_empty, *m_note;
    QCheckBox* m_behind;
    QSlider* m_opacity;
    QToolButton *m_remove, *m_popOut;
    bool m_loaded = false, m_sync = false;
};
} // namespace wp
