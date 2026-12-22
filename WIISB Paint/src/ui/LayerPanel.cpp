#include "LayerPanel.h"
#include "ui/Icons.h"
#include <QApplication>
#include <QContextMenuEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollArea>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>

namespace wp {
namespace {
QImage makeThumb(const Surface& s, int docW, int docH, int box, bool mask) {
    const double k = std::min(double(box) / docW, double(box) / docH);
    const int tw = std::max(1, int(docW * k)), th = std::max(1, int(docH * k));
    QImage img(tw, th, QImage::Format_ARGB32_Premultiplied);
    if (s.tileCount() == 0) {
        img.fill(mask ? QColor(pA(s.fill()), pA(s.fill()), pA(s.fill())) : QColor::fromRgba(s.fill()));
        return img;
    }
    std::vector<uint32_t> sum(size_t(tw) * th * 4, 0), cnt(size_t(tw) * th, 0);
    for (auto& kv : s.tiles()) {
        const int tx = keyX(kv.first) * kTile, ty = keyY(kv.first) * kTile;
        const u32* px = kv.second->px;
        for (int y = 0; y < kTile && ty + y < docH; ++y) {
            const int cy = std::min(th - 1, int((ty + y) * th / docH));
            for (int x = 0; x < kTile && tx + x < docW; ++x) {
                const int cx = std::min(tw - 1, int((tx + x) * tw / docW));
                const u32 p = px[(y << kTileShift) | x];
                const size_t i = (size_t(cy) * tw + cx) * 4;
                sum[i] += pA(p); sum[i + 1] += pR(p); sum[i + 2] += pG(p); sum[i + 3] += pB(p);
            }
        }
    }
    // pixels in tiles that do not exist are "fill": count the full cell area analytically
    for (int y = 0; y < th; ++y)
        for (int x = 0; x < tw; ++x) {
            const double area = (double(docW) / tw) * (double(docH) / th);
            const size_t i = (size_t(y) * tw + x) * 4;
            u32 a = u32(sum[i] / area), r = u32(sum[i + 1] / area), g = u32(sum[i + 2] / area), b = u32(sum[i + 3] / area);
            if (mask) { reinterpret_cast<u32*>(img.scanLine(y))[x] = pack(255, std::min<u32>(a, 255), std::min<u32>(a, 255), std::min<u32>(a, 255)); continue; }
            a = std::min<u32>(a, 255);
            reinterpret_cast<u32*>(img.scanLine(y))[x] = pack(a, std::min(r, a), std::min(g, a), std::min(b, a));
        }
    return img;
}
} // namespace

// =================================================================== LayerList
LayerList::LayerList(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setFocusPolicy(Qt::ClickFocus);
}
int LayerList::rowHeight() const { return int(46 * std::max(1.0, AppState::I().uiScale())); }
QSize LayerList::sizeHint() const { return QSize(220, std::max<int>(rowHeight(), int(m_rows.size()) * rowHeight())); }
void LayerList::setSession(DocSession* s) {
    m_s = s;
    m_thumbs.clear();
    m_maskThumbs.clear();
    refresh();
}
void LayerList::refresh() {
    m_rows.clear();
    if (m_s && m_s->doc) m_rows = m_s->doc->rows();
    setMinimumHeight(int(m_rows.size()) * rowHeight());
    updateGeometry();
    update();
}
void LayerList::invalidateThumbs(int id) {
    if (id < 0) { m_thumbs.clear(); m_maskThumbs.clear(); }
    else { m_thumbs.remove(id); m_maskThumbs.remove(id); }
    update();
}
QImage LayerList::thumbFor(const Layer& l) {
    auto it = m_thumbs.find(l.id);
    if (it != m_thumbs.end()) return *it;
    QImage t;
    if (l.isFolder) t = QImage();
    else t = makeThumb(l.pixels, m_s->doc->width(), m_s->doc->height(), 40, false);
    m_thumbs.insert(l.id, t);
    return t;
}

LayerList::Hit LayerList::hitTest(const QPointF& p) const {
    Hit h;
    h.row = int(p.y()) / rowHeight();
    if (h.row < 0 || h.row >= int(m_rows.size())) { h.row = -1; return h; }
    const int rh = rowHeight();
    const int depth = m_rows[h.row].depth;
    const int ind = depth * 14;
    const double x = p.x();
    if (x < 24) { h.part = Hit::Eye; return h; }
    if (x > width() - 22) { h.part = Hit::Lock; return h; }
    if (x > width() - 44) { h.part = Hit::Alpha; return h; }
    const int thumbX = 26 + ind;
    if (x >= thumbX && x < thumbX + rh - 4) { h.part = Hit::Thumb; return h; }
    const Layer* l = m_s->doc->find(m_rows[h.row].id);
    if (l && l->hasMask && x >= thumbX + rh && x < thumbX + rh + rh - 6) { h.part = Hit::Mask; return h; }
    h.part = Hit::Name;
    return h;
}

void LayerList::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const Theme th = AppState::I().theme();
    p.fillRect(rect(), th.panel);
    if (!m_s || !m_s->doc) return;
    Document& doc = *m_s->doc;
    const int rh = rowHeight();
    QFont nf = font();
    QFont sf = font();
    sf.setPointSizeF(std::max(6.5, sf.pointSizeF() * 0.82));
    for (int r = 0; r < int(m_rows.size()); ++r) {
        const Layer* l = doc.find(m_rows[r].id);
        if (!l) continue;
        const QRect rr = rowRect(r);
        const bool active = l->id == doc.activeId();
        if (active) {
            p.fillRect(rr, th.panelAlt);
            p.fillRect(QRect(0, rr.top(), 3, rr.height()), th.accent);
        }
        p.setPen(QPen(th.border, 1));
        p.drawLine(rr.bottomLeft(), rr.bottomRight());
        const bool effVisible = doc.isEffectivelyVisible(l->id) || doc.soloId() == l->id;
        const int ind = m_rows[r].depth * 14;
        // visibility
        const QPixmap eye = drawIcon(l->visible ? "eye" : "eye_off", 16, l->visible ? th.text : th.textDim, devicePixelRatioF());
        p.drawPixmap(QRect(4, rr.center().y() - 8, 16, 16), eye);
        // clip arrow
        int x0 = 26 + ind;
        if (l->clip) {
            p.setPen(QPen(th.accent, 1.5));
            p.drawLine(x0 - 10, rr.top() + 6, x0 - 10, rr.center().y());
            p.drawLine(x0 - 10, rr.center().y(), x0 - 4, rr.center().y());
        }
        // thumbnail with checkerboard
        const QRect tr(x0, rr.top() + 4, rh - 8, rh - 8);
        for (int cy = 0; cy < tr.height(); cy += 6)
            for (int cx = 0; cx < tr.width(); cx += 6) {
                p.fillRect(QRect(tr.left() + cx, tr.top() + cy, 6, 6).intersected(tr), ((cx / 6 + cy / 6) & 1) ? QColor(0xd8d8d8) : QColor(0xf2f2f2));
            }
        if (l->isFolder) {
            p.setOpacity(0.9);
            p.drawPixmap(tr.adjusted(6, 6, -6, -6), drawIcon("folder", 24, th.text, devicePixelRatioF()));
            p.setOpacity(1);
        } else {
            const QImage t = thumbFor(*l);
            if (!t.isNull()) p.drawImage(QRect(tr.left() + (tr.width() - t.width()) / 2, tr.top() + (tr.height() - t.height()) / 2, t.width(), t.height()), t);
        }
        const bool strokeHere = active && !doc.editMask();
        p.setPen(QPen(strokeHere ? th.accent : th.border, strokeHere ? 2 : 1));   // which plane receives strokes
        p.setBrush(Qt::NoBrush);
        p.drawRect(tr.adjusted(0, 0, -1, -1));
        int nameX = tr.right() + 8;
        if (l->hasMask) {
            QRect mr(tr.right() + 4, tr.top(), tr.width(), tr.height());
            auto mt = m_maskThumbs.find(l->id);
            QImage mi;
            if (mt == m_maskThumbs.end()) { mi = makeThumb(l->mask, doc.width(), doc.height(), 40, true); m_maskThumbs.insert(l->id, mi); }
            else mi = *mt;
            p.drawImage(QRect(mr.left() + (mr.width() - mi.width()) / 2, mr.top() + (mr.height() - mi.height()) / 2, mi.width(), mi.height()), mi);
            const bool maskHere = active && doc.editMask();
            p.setPen(QPen(maskHere ? th.accent : th.border, maskHere ? 2 : 1));
            p.drawRect(mr.adjusted(0, 0, -1, -1));
            if (!l->maskEnabled) { p.setPen(QPen(th.danger, 1.5)); p.drawLine(mr.topLeft(), mr.bottomRight()); }
            nameX = mr.right() + 8;
        }
        // name + details
        p.setOpacity(effVisible ? 1.0 : 0.5);
        p.setFont(nf);
        p.setPen(th.text);
        const QRect nr(nameX, rr.top() + 5, width() - nameX - 48, rh / 2 - 4);
        p.drawText(nr, Qt::AlignLeft | Qt::AlignVCenter, p.fontMetrics().elidedText(l->name, Qt::ElideRight, nr.width()));
        p.setFont(sf);
        p.setPen(th.textDim);
        QStringList det;
        if (l->opacity < 0.999f) det << QString("%1%").arg(int(l->opacity * 100 + 0.5f));
        if (l->blend != Blend::Normal) det << blendName(l->blend);
        if (l->clip) det << "clipped";
        if (l->reference) det << "reference";
        if (doc.soloId() == l->id) det << "solo";
        const QRect dr(nameX, rr.top() + rh / 2, width() - nameX - 48, rh / 2 - 4);
        p.drawText(dr, Qt::AlignLeft | Qt::AlignVCenter, p.fontMetrics().elidedText(det.join("  "), Qt::ElideRight, dr.width()));
        p.setOpacity(1);
        // lock + alpha lock
        p.drawPixmap(QRect(width() - 20, rr.center().y() - 8, 16, 16), drawIcon("lock", 16, l->locked ? th.accent : th.border, devicePixelRatioF()));
        p.drawPixmap(QRect(width() - 42, rr.center().y() - 8, 16, 16), drawIcon("alphalock", 16, l->alphaLock ? th.accent : th.border, devicePixelRatioF()));
    }
    // drag indicator
    if (m_dragging && m_dropRow >= 0 && m_dropRow < int(m_rows.size())) {
        const QRect rr = rowRect(m_dropRow);
        p.setPen(QPen(th.accent, 2));
        if (m_dropInto) { p.setBrush(QColor(th.accent.red(), th.accent.green(), th.accent.blue(), 50)); p.drawRect(rr.adjusted(1, 1, -1, -1)); }
        else {
            const int y = m_dropAbove ? rr.top() : rr.bottom();
            p.drawLine(4, y, width() - 4, y);
            p.setBrush(th.accent);
            p.drawEllipse(QPoint(6, y), 3, 3);
        }
    }
}

int LayerList::dropRowFor(const QPointF& p, bool& above, bool& into) const {
    int row = int(p.y()) / rowHeight();
    if (row < 0) { row = 0; }
    if (row >= int(m_rows.size())) { row = int(m_rows.size()) - 1; above = false; into = false; return row; }
    const double f = (p.y() - row * rowHeight()) / rowHeight();
    const Layer* l = m_s->doc->find(m_rows[row].id);
    into = l && l->isFolder && f > 0.3 && f < 0.7;
    above = f < 0.5;
    return row;
}

void LayerList::mousePressEvent(QMouseEvent* e) {
    if (!m_s || !m_s->doc) return;
    if (m_rename) { m_rename->deleteLater(); m_rename = nullptr; }
    const Hit h = hitTest(e->position());
    if (h.row < 0) return;
    Document& doc = *m_s->doc;
    const int id = m_rows[h.row].id;
    m_pressRow = h.row;
    m_pressPos = e->position();
    m_dragging = false;
    if (e->button() == Qt::RightButton) {
        doc.setActive(id);
        update();
        emit activeChanged();
        emit contextRequested(id, e->globalPosition().toPoint());
        return;
    }
    if (h.part == Hit::Eye) {
        if (e->modifiers() & Qt::AltModifier) { doc.setSolo(doc.soloId() == id ? -1 : id); emit toggled(); update(); return; }
        const bool v = !doc.find(id)->visible;
        emit edit(v ? "Show layer" : "Hide layer", [id, v](Document& d) { if (Layer* l = d.find(id)) l->visible = v; });
        return;
    }
    if (h.part == Hit::Lock) { const bool v = !doc.find(id)->locked; emit edit("Lock layer", [id, v](Document& d) { if (Layer* l = d.find(id)) l->locked = v; }); return; }
    if (h.part == Hit::Alpha) { const bool v = !doc.find(id)->alphaLock; emit edit("Alpha lock", [id, v](Document& d) { if (Layer* l = d.find(id)) l->alphaLock = v; }); return; }
    const bool wasActive = doc.activeId() == id;
    doc.setActive(id);
    if (h.part == Hit::Mask) doc.setEditMask(true);
    else if (h.part == Hit::Thumb || h.part == Hit::Name) { if (!wasActive || h.part == Hit::Thumb) doc.setEditMask(false); }
    update();
    emit activeChanged();
}
void LayerList::mouseMoveEvent(QMouseEvent* e) {
    if (!(e->buttons() & Qt::LeftButton) || m_pressRow < 0 || !m_s || !m_s->doc) return;
    if (!m_dragging && (e->position() - m_pressPos).manhattanLength() > 8) m_dragging = true;
    if (m_dragging) {
        m_dropRow = dropRowFor(e->position(), m_dropAbove, m_dropInto);
        setCursor(Qt::ClosedHandCursor);
        update();
    }
}
void LayerList::mouseReleaseEvent(QMouseEvent* e) {
    setCursor(Qt::ArrowCursor);
    if (m_dragging && m_s && m_s->doc && m_pressRow >= 0 && m_pressRow < int(m_rows.size())) {
        bool above, into;
        const int row = dropRowFor(e->position(), above, into);
        const int moving = m_rows[m_pressRow].id, target = m_rows[row].id;
        m_dragging = false;
        m_dropRow = -1;
        if (moving != target) emit edit("Move layer", [=](Document& d) { d.moveLayer(moving, target, into, above); });
        update();
    }
    m_dragging = false;
    m_dropRow = -1;
    m_pressRow = -1;
    update();
}
void LayerList::mouseDoubleClickEvent(QMouseEvent* e) {
    if (!m_s || !m_s->doc) return;
    const Hit h = hitTest(e->position());
    if (h.row < 0 || h.part != Hit::Name) return;
    const Layer* l = m_s->doc->find(m_rows[h.row].id);
    if (!l) return;
    if (!m_rename) {
        m_rename = new QLineEdit(this);
        connect(m_rename, &QLineEdit::editingFinished, this, [this] {
            if (!m_rename) return;
            const QString n = m_rename->text().trimmed();
            const int id = m_renameId;
            m_rename->deleteLater();
            m_rename = nullptr;
            if (!n.isEmpty()) emit renameDone(id, n);
        });
    }
    m_renameId = l->id;
    const int rh = rowHeight();
    m_rename->setGeometry(rowRect(h.row).left() + 60 + m_rows[h.row].depth * 14, rowRect(h.row).top() + 4, width() - 110 - m_rows[h.row].depth * 14, rh / 2);
    m_rename->setText(l->name);
    m_rename->show();
    m_rename->setFocus();
    m_rename->selectAll();
}
void LayerList::contextMenuEvent(QContextMenuEvent* e) { e->accept(); }

// =================================================================== LayerPanel
LayerPanel::LayerPanel(QWidget* parent) : QWidget(parent) {
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);
    const Theme th = AppState::I().theme();
    auto tb = [&](const char* icon, const QString& tip, std::function<void()> fn) {
        auto* b = new QToolButton;
        b->setIcon(makeIcon(icon, th.text, th.accent));
        b->setProperty("iconName", icon);
        b->setIconSize(QSize(18, 18));
        b->setToolTip(tip);
        b->setAutoRaise(true);
        connect(b, &QToolButton::clicked, this, [fn] { fn(); });
        return b;
    };
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(4, 3, 4, 3);
    bar->setSpacing(1);
    bar->addWidget(tb("layer_add", "New paint layer above the active layer", [this] { addLayer(); }));
    bar->addWidget(tb("folder", "New folder", [this] { addFolder(); }));
    bar->addWidget(tb("clip", "New layer clipped to the active layer", [this] { addClipped(); }));
    m_mask = tb("mask", "Add a mask (click again to switch between painting the layer and its mask)", [this] { addOrToggleMask(); });
    bar->addWidget(m_mask);
    bar->addWidget(tb("duplicate", "Duplicate layer", [this] { duplicate(); }));
    bar->addWidget(tb("merge", "Merge down", [this] { mergeDown(); }));
    bar->addStretch(1);
    bar->addWidget(tb("trash", "Delete layer", [this] { deleteLayer(); }));
    lay->addLayout(bar);
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    m_list = new LayerList;
    scroll->setWidget(m_list);
    lay->addWidget(scroll, 1);
    auto* grid = new QGridLayout;
    grid->setContentsMargins(6, 4, 6, 6);
    grid->setSpacing(4);
    m_blend = new QComboBox;
    for (Blend b : {Blend::Normal, Blend::Multiply, Blend::Screen, Blend::Overlay, Blend::Add}) m_blend->addItem(blendName(b), int(b));
    m_opacity = new QSlider(Qt::Horizontal);
    m_opacity->setRange(0, 100);
    grid->addWidget(new QLabel("Opacity"), 0, 0);
    grid->addWidget(m_opacity, 0, 1, 1, 3);
    grid->addWidget(new QLabel("Blend"), 1, 0);
    grid->addWidget(m_blend, 1, 1, 1, 3);
    auto toggle = [&](const QString& text, const QString& tip) {
        auto* b = new QToolButton;
        b->setText(text);
        b->setToolTip(tip);
        b->setCheckable(true);
        b->setToolButtonStyle(Qt::ToolButtonTextOnly);
        return b;
    };
    m_clip = toggle("Clip", "Clip to the layer below: only paints where that layer has pixels");
    m_alpha = toggle("Alpha", "Alpha lock: paint only where pixels already exist");
    m_ref = toggle("Ref", "Mark as a reference layer (fill boundary)");
    m_lock = toggle("Lock", "Lock: block all edits");
    m_solo = toggle("Solo", "Show only this layer");
    auto* chips = new QHBoxLayout;
    chips->setSpacing(3);
    for (QToolButton* b : {m_clip, m_alpha, m_ref, m_lock, m_solo}) { b->setObjectName("chip"); b->setAutoRaise(false); chips->addWidget(b); }
    grid->addLayout(chips, 2, 0, 1, 4);
    lay->addLayout(grid);

    connect(m_list, &LayerList::edit, this, [this](const QString& n, const std::function<void(Document&)>& fn) { editLayer(n, fn); });
    connect(m_list, &LayerList::toggled, this, [this] { emit layersEdited("Solo"); });
    connect(m_list, &LayerList::activeChanged, this, [this] { syncControls(); emit activeChanged(); });
    connect(m_list, &LayerList::renameDone, this, [this](int id, const QString& n) { editLayer("Rename layer", [=](Document& d) { if (Layer* l = d.find(id)) l->name = n; }); });
    connect(m_list, &LayerList::contextRequested, this, [this](int id, const QPoint& gp) {
        if (!m_s || !m_s->doc) return;
        Document& d = *m_s->doc;
        const Layer* l = d.find(id);
        if (!l) return;
        QMenu m;
        m.addAction("Duplicate", this, [this] { duplicate(); });
        m.addAction("Merge down", this, [this] { mergeDown(); });
        m.addAction("Delete", this, [this] { deleteLayer(); });
        m.addSeparator();
        m.addAction(l->hasMask ? "Remove mask (discard)" : "Add mask", this, [this, id, l] {
            const bool has = l->hasMask;
            editLayer(has ? "Remove mask" : "Add mask", [id, has](Document& d2) { if (has) d2.removeMask(id, false); else d2.addMask(id); });
        });
        if (l->hasMask) {
            m.addAction("Apply mask to layer", this, [this, id] { editLayer("Apply mask", [id](Document& d2) { d2.removeMask(id, true); }); });
            m.addAction(l->maskEnabled ? "Disable mask" : "Enable mask", this, [this, id] { editLayer("Toggle mask", [id](Document& d2) { if (Layer* x = d2.find(id)) x->maskEnabled = !x->maskEnabled; }); });
        }
        m.addSeparator();
        m.addAction("Add folder above", this, [this] { addFolder(); });
        m.addAction("Add clipped layer", this, [this] { addClipped(); });
        m.addAction(l->clip ? "Release clipping" : "Clip to layer below", this, [this, id] { editLayer("Clipping", [id](Document& d2) { if (Layer* x = d2.find(id)) x->clip = !x->clip; }); });
        m.addAction(l->reference ? "Unmark reference" : "Mark as reference (fill boundary)", this, [this, id] { editLayer("Reference layer", [id](Document& d2) { if (Layer* x = d2.find(id)) x->reference = !x->reference; }); });
        m.addAction(l->alphaLock ? "Alpha lock off" : "Alpha lock on", this, [this] { toggleAlphaLock(); });
        m.addAction(d.soloId() == id ? "Unsolo" : "Solo", this, [this, id] { m_s->doc->setSolo(m_s->doc->soloId() == id ? -1 : id); refresh(); emit layersEdited("Solo"); });
        if (l->isFolder) m.addAction(l->expanded ? "Collapse" : "Expand", this, [this, id] { if (Layer* x = m_s->doc->find(id)) { x->expanded = !x->expanded; refresh(); } });
        m.exec(gp);
    });
    connect(m_clip, &QToolButton::clicked, this, [this](bool c) { if (!m_sync && m_s) { const int id = m_s->doc->activeId(); editLayer("Clipping", [=](Document& d) { if (Layer* l = d.find(id)) l->clip = c; }); } });
    connect(m_alpha, &QToolButton::clicked, this, [this](bool c) { if (!m_sync && m_s) { const int id = m_s->doc->activeId(); editLayer("Alpha lock", [=](Document& d) { if (Layer* l = d.find(id)) l->alphaLock = c; }); } });
    connect(m_ref, &QToolButton::clicked, this, [this](bool c) { if (!m_sync && m_s) { const int id = m_s->doc->activeId(); editLayer("Reference layer", [=](Document& d) { if (Layer* l = d.find(id)) l->reference = c; }); } });
    connect(m_lock, &QToolButton::clicked, this, [this](bool c) { if (!m_sync && m_s) { const int id = m_s->doc->activeId(); editLayer("Lock layer", [=](Document& d) { if (Layer* l = d.find(id)) l->locked = c; }); } });
    connect(m_solo, &QToolButton::clicked, this, [this](bool c) {
        if (m_sync || !m_s) return;
        m_s->doc->setSolo(c ? m_s->doc->activeId() : -1);
        refresh();
        emit layersEdited("Solo");
    });
    connect(m_blend, QOverload<int>::of(&QComboBox::activated), this, [this](int i) {
        if (m_sync || !m_s) return;
        const int id = m_s->doc->activeId();
        const Blend b = Blend(m_blend->itemData(i).toInt());
        editLayer("Blend mode", [=](Document& d) { if (Layer* l = d.find(id)) l->blend = b; });
    });
    connect(m_opacity, &QSlider::sliderPressed, this, [this] { if (m_s && m_s->hist) { m_s->hist->begin(); m_opacityDrag = true; } });
    connect(m_opacity, &QSlider::valueChanged, this, [this](int v) {
        if (m_sync || !m_s || !m_s->doc) return;
        if (Layer* l = m_s->doc->active()) {
            if (!m_opacityDrag) m_s->hist->begin();
            l->opacity = v / 100.f;
            emit layersEdited("Layer opacity");
            if (!m_opacityDrag) { if (m_s->hist->commit("Layer opacity")) m_s->markDirty(); }
        }
    });
    connect(m_opacity, &QSlider::sliderReleased, this, [this] {
        if (m_s && m_opacityDrag) { m_opacityDrag = false; if (m_s->hist->commit("Layer opacity")) m_s->markDirty(); refresh(); }
    });
}
void LayerPanel::setSession(DocSession* s) {
    m_s = s;
    m_list->setSession(s);
    syncControls();
}
void LayerPanel::refresh() {
    m_list->refresh();
    syncControls();
}
void LayerPanel::syncControls() {
    m_sync = true;
    const Layer* l = (m_s && m_s->doc) ? m_s->doc->active() : nullptr;
    for (QWidget* w : {static_cast<QWidget*>(m_opacity), static_cast<QWidget*>(m_blend), static_cast<QWidget*>(m_clip), static_cast<QWidget*>(m_alpha), static_cast<QWidget*>(m_ref), static_cast<QWidget*>(m_lock), static_cast<QWidget*>(m_solo)})
        w->setEnabled(l != nullptr);
    if (l) {
        m_opacity->setValue(int(l->opacity * 100 + 0.5f));
        m_blend->setCurrentIndex(m_blend->findData(int(l->blend)));
        m_clip->setChecked(l->clip); m_alpha->setChecked(l->alphaLock); m_ref->setChecked(l->reference); m_lock->setChecked(l->locked);
        m_solo->setChecked(m_s->doc->soloId() == l->id);
        m_mask->setChecked(l->hasMask && m_s->doc->editMask());
    }
    m_sync = false;
}
void LayerPanel::editLayer(const QString& name, const std::function<void(Document&)>& fn) {
    if (!m_s || !m_s->doc || !m_s->hist || m_s->hist->recording()) return;
    m_s->hist->begin();
    fn(*m_s->doc);
    if (m_s->hist->commit(name)) m_s->markDirty();
    m_list->invalidateThumbs(-1);
    refresh();
    emit layersEdited(name);
}
void LayerPanel::addLayer() {
    if (!m_s) return;
    editLayer("New layer", [](Document& d) { const int id = d.addPaintLayer({}, d.activeId()); d.setActive(id); d.setEditMask(false); });
}
void LayerPanel::addFolder() {
    if (!m_s) return;
    editLayer("New folder", [](Document& d) { const int id = d.addFolder({}, d.activeId()); d.setActive(id); });
}
void LayerPanel::addClipped() {
    if (!m_s) return;
    editLayer("New clipped layer", [](Document& d) {
        if (d.activeId() < 0) return;
        const int id = d.addClippedLayer(d.activeId());
        if (id >= 0) { d.setActive(id); d.setEditMask(false); }
    });
}
void LayerPanel::duplicate() {
    if (!m_s) return;
    editLayer("Duplicate layer", [](Document& d) { const int id = d.duplicateLayer(d.activeId()); if (id >= 0) d.setActive(id); });
}
void LayerPanel::mergeDown() {
    if (!m_s) return;
    editLayer("Merge down", [](Document& d) { d.mergeDown(d.activeId()); });
}
void LayerPanel::deleteLayer() {
    if (!m_s || !m_s->doc || m_s->doc->root().size() <= 1) return;
    editLayer("Delete layer", [](Document& d) { d.removeLayer(d.activeId()); });
}
void LayerPanel::toggleAlphaLock() {
    if (!m_s) return;
    const int id = m_s->doc->activeId();
    editLayer("Alpha lock", [id](Document& d) { if (Layer* l = d.find(id)) l->alphaLock = !l->alphaLock; });
}
void LayerPanel::addOrToggleMask() {
    if (!m_s || !m_s->doc) return;
    Document& d = *m_s->doc;
    const Layer* l = d.active();
    if (!l) return;
    if (!l->hasMask) { editLayer("Add mask", [](Document& dd) { dd.addMask(dd.activeId()); dd.setEditMask(true); }); return; }
    d.setEditMask(!d.editMask());
    refresh();
    emit activeChanged();
}
} // namespace wp
