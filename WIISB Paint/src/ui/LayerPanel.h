// Layer stack: thumbnails, visibility, locks, alpha lock, clipping, masks, drag-to-reorder with drop indicators.
#pragma once
#include "ui/AppState.h"
#include <QComboBox>
#include <QHash>
#include <QLineEdit>
#include <QSlider>
#include <QWidget>

namespace wp {
class LayerList : public QWidget {
    Q_OBJECT
public:
    explicit LayerList(QWidget* parent = nullptr);
    void setSession(DocSession* s);
    void refresh();                       // structure changed
    void invalidateThumbs(int layerId = -1);
    QSize sizeHint() const override;
    int rowHeight() const;
signals:
    void activeChanged();
    void edit(const QString& what, const std::function<void(Document&)>& fn);   // request a history-wrapped edit
    void toggled();                        // visibility etc. changed through a history-wrapped edit
    void contextRequested(int layerId, const QPoint& globalPos);
    void renameDone(int layerId, const QString& name);
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void contextMenuEvent(QContextMenuEvent*) override;
private:
    struct Hit { int row = -1; enum Part { None, Eye, Lock, Alpha, Thumb, Mask, Name, Fold } part = None; };
    Hit hitTest(const QPointF& p) const;
    QRect rowRect(int row) const { return QRect(0, row * rowHeight(), width(), rowHeight()); }
    QImage thumbFor(const Layer& l);
    int dropRowFor(const QPointF& p, bool& above, bool& into) const;
    DocSession* m_s = nullptr;
    std::vector<LayerRow> m_rows;
    QHash<int, QImage> m_thumbs;
    QHash<int, QImage> m_maskThumbs;
    int m_pressRow = -1;
    QPointF m_pressPos;
    bool m_dragging = false;
    int m_dropRow = -1;
    bool m_dropAbove = true, m_dropInto = false;
    QLineEdit* m_rename = nullptr;
    int m_renameId = -1;
};

class LayerPanel : public QWidget {
    Q_OBJECT
public:
    explicit LayerPanel(QWidget* parent = nullptr);
    void setSession(DocSession* s);
    void refresh();
    void syncControls();
    LayerList* list() { return m_list; }
    // actions (also used by menus / shortcuts)
    void addLayer();
    void addFolder();
    void addClipped();
    void duplicate();
    void mergeDown();
    void deleteLayer();
    void toggleAlphaLock();
    void addOrToggleMask();
    void editLayer(const QString& name, const std::function<void(Document&)>& fn);
signals:
    void layersEdited(const QString& what);   // history entry made; canvas must recomposite
    void activeChanged();
private:
    DocSession* m_s = nullptr;
    LayerList* m_list;
    QSlider* m_opacity;
    QComboBox* m_blend;
    QToolButton *m_clip, *m_alpha, *m_lock, *m_ref, *m_mask, *m_solo;
    bool m_sync = false;
    bool m_opacityDrag = false;
};
} // namespace wp
