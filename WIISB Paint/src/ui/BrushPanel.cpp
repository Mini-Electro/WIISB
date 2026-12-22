#include "BrushPanel.h"
#include "ui/Icons.h"
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonDocument>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>

namespace wp {
// =================================================================== BrushList
BrushList::BrushList(QWidget* parent) : QWidget(parent) { setMinimumWidth(180); }
QList<const BrushPreset*> BrushList::visible() const {
    QList<const BrushPreset*> v;
    for (const BrushPreset& b : AppState::I().brushes().all()) {
        if (m_favOnly && !b.favourite) continue;
        if (!m_tag.isEmpty() && !b.tags.contains(m_tag)) continue;
        if (!m_text.isEmpty() && !b.name.contains(m_text, Qt::CaseInsensitive)) continue;
        v << &b;
    }
    return v;
}
QSize BrushList::sizeHint() const { return QSize(220, std::max(1, int(visible().size())) * rowHeight()); }
void BrushList::refresh() {
    m_cache.clear();
    setMinimumHeight(std::max(1, int(visible().size())) * rowHeight());
    updateGeometry();
    update();
}
void BrushList::setFilter(const QString& tag, bool fav, const QString& text) {
    m_tag = tag; m_favOnly = fav; m_text = text;
    refresh();
}
QImage BrushList::sampleFor(const BrushPreset& b) {
    const QString key = b.id + QString::number(qHash(QJsonDocument(b.toJson()).toJson()));
    auto it = m_cache.find(key);
    if (it != m_cache.end()) return *it;
    const Theme th = AppState::I().theme();
    const int w = 190, h = 26;
    const QColor ink = b.kind == BrushKind::Eraser ? QColor(0x888888) : (b.applySuggestedColour && b.suggestColour.isValid() ? b.suggestColour : AppState::I().fg());
    QImage img = renderBrushSample(b, QSize(w, h), ink.alpha() ? ink : QColor(30, 30, 30), th.dark ? QColor(0xf4f1ea) : QColor(0xffffff), std::min(b.size, 22.0));
    m_cache.insert(key, img);
    return img;
}
void BrushList::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const Theme th = AppState::I().theme();
    p.fillRect(rect(), th.panel);
    const auto list = visible();
    AppState& st = AppState::I();
    int y = 0;
    for (const BrushPreset* b : list) {
        const QRect rr(0, y, width(), rowHeight());
        const bool cur = st.brushId(b->kind) == b->id;
        if (cur) { p.fillRect(rr, th.panelAlt); p.fillRect(QRect(0, y, 3, rowHeight()), th.accent); }
        const QImage img = sampleFor(*b);
        const QRect ir(8, y + 2, std::min(width() - 16, img.width()), 24);
        p.drawImage(ir, img);
        p.setPen(th.text);
        QFont f = font();
        f.setBold(cur);
        p.setFont(f);
        p.drawText(QRect(8, y + 26, width() - 40, 13), Qt::AlignLeft | Qt::AlignVCenter, b->name);
        p.setPen(th.textDim);
        QFont sf = font();
        sf.setPointSizeF(std::max(6.5, sf.pointSizeF() * 0.8));
        p.setFont(sf);
        p.drawText(QRect(width() - 120, y + 26, 112, 13), Qt::AlignRight | Qt::AlignVCenter, b->tags.join(" / "));
        if (b->favourite) p.drawPixmap(QRect(width() - 22, y + 3, 14, 14), drawIcon("star", 14, th.accent, devicePixelRatioF()));
        p.setPen(QPen(th.border, 1));
        p.drawLine(0, y + rowHeight() - 1, width(), y + rowHeight() - 1);
        y += rowHeight();
    }
    if (list.isEmpty()) { p.setPen(th.textDim); p.drawText(rect(), Qt::AlignCenter, "No brushes match"); }
}
void BrushList::mousePressEvent(QMouseEvent* e) {
    const auto list = visible();
    const int i = int(e->position().y()) / rowHeight();
    if (i < 0 || i >= list.size()) return;
    const BrushPreset* b = list[i];
    const QString id = b->id;
    AppState& st = AppState::I();
    if (e->button() == Qt::RightButton) {
        QMenu m;
        m.addAction(b->favourite ? "Remove from favourites" : "Add to favourites", this, [&st, id, this] {
            const BrushPreset* x = st.brushes().find(id);
            st.brushes().setFavourite(id, !x->favourite);
            refresh();
            emit st.brushChanged();
        });
        m.addAction("Edit brush...", this, [this, id] { emit editRequested(id); });
        m.addAction("Duplicate", this, [&st, id, this] { const QString n = st.brushes().duplicate(id); if (!n.isEmpty()) { st.selectBrush(n); refresh(); } });
        m.addAction("Rename...", this, [&st, id, this] {
            BrushPreset* x = st.brushes().findMutable(id);
            if (!x) return;
            bool ok;
            const QString n = QInputDialog::getText(this, "Rename brush", "Name:", QLineEdit::Normal, x->name, &ok);
            if (ok && !n.trimmed().isEmpty()) { x->name = n.trimmed(); st.brushes().update(*x); refresh(); }
        });
        m.addAction("Edit tags...", this, [&st, id, this] {
            BrushPreset* x = st.brushes().findMutable(id);
            if (!x) return;
            bool ok;
            const QString t = QInputDialog::getText(this, "Tags", "Comma-separated tags:", QLineEdit::Normal, x->tags.join(", "), &ok);
            if (ok) {
                x->tags.clear();
                for (auto s : t.split(',', Qt::SkipEmptyParts)) x->tags << s.trimmed();
                st.brushes().update(*x);
                refresh();
                emit st.brushChanged();
            }
        });
        m.addAction("Export preset...", this, [&st, id, this] {
            const QString f = QFileDialog::getSaveFileName(this, "Export brush", id + ".wbrush", "WIISB brush (*.wbrush)");
            if (!f.isEmpty()) st.brushes().exportTo(id, f);
        });
        if (b->builtin) m.addAction("Reset to factory settings", this, [&st, id, this] { st.brushes().reset(id); refresh(); emit st.brushChanged(); });
        else m.addAction("Delete", this, [&st, id, this] { st.brushes().remove(id); refresh(); emit st.brushChanged(); });
        m.exec(e->globalPosition().toPoint());
        return;
    }
    if (e->position().x() > width() - 26 && e->position().y() - i * rowHeight() < 22) {
        st.brushes().setFavourite(id, !b->favourite);
        refresh();
        emit st.brushChanged();
        return;
    }
    st.selectBrush(id);
    update();
}
void BrushList::mouseDoubleClickEvent(QMouseEvent* e) {
    const auto list = visible();
    const int i = int(e->position().y()) / rowHeight();
    if (i >= 0 && i < list.size()) emit editRequested(list[i]->id);
}

// =================================================================== BrushPanel
BrushPanel::BrushPanel(QWidget* parent) : QWidget(parent) {
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(4, 4, 4, 4);
    lay->setSpacing(4);
    m_favs = new QWidget;
    auto* fl = new QHBoxLayout(m_favs);
    fl->setContentsMargins(0, 0, 0, 0);
    fl->setSpacing(3);
    lay->addWidget(m_favs);
    auto* row = new QHBoxLayout;
    m_search = new QLineEdit;
    m_search->setPlaceholderText("Search brushes");
    m_search->setClearButtonEnabled(true);
    m_tags = new QComboBox;
    m_favOnly = new QToolButton;
    m_favOnly->setCheckable(true);
    m_favOnly->setIcon(makeIcon("star", AppState::I().theme().text, AppState::I().theme().accent));
    m_favOnly->setProperty("iconName", "star");
    m_favOnly->setToolTip("Favourites only");
    row->addWidget(m_search, 1);
    row->addWidget(m_tags);
    row->addWidget(m_favOnly);
    lay->addLayout(row);
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    m_list = new BrushList;
    scroll->setMinimumHeight(2 * 40 + 20);
    scroll->setWidget(m_list);
    lay->addWidget(scroll, 1);
    auto* bl = new QHBoxLayout;
    auto* edit = new QPushButton("Edit brush...");
    auto* imp = new QPushButton("Import...");
    bl->addWidget(edit);
    bl->addWidget(imp);
    lay->addLayout(bl);
    auto apply = [this] { m_list->setFilter(m_tags->currentIndex() > 0 ? m_tags->currentText() : QString(), m_favOnly->isChecked(), m_search->text()); };
    connect(m_search, &QLineEdit::textChanged, this, apply);
    connect(m_tags, QOverload<int>::of(&QComboBox::activated), this, apply);
    connect(m_favOnly, &QToolButton::toggled, this, apply);
    connect(edit, &QPushButton::clicked, this, [this] { editCurrent(); });
    connect(imp, &QPushButton::clicked, this, [this] { importBrush(); });
    connect(m_list, &BrushList::editRequested, this, [this](const QString& id) {
        BrushEditor dlg(id, this);
        connect(&dlg, &BrushEditor::saved, this, [this] { refresh(); });
        dlg.exec();
        refresh();
    });
    connect(&AppState::I(), &AppState::brushChanged, this, [this] { m_list->update(); refresh(); });
    connect(&AppState::I(), &AppState::colourChanged, this, [this] { m_list->refresh(); });
    rebuildTags();
}
void BrushPanel::rebuildTags() {
    const QString cur = m_tags->currentText();
    m_tags->clear();
    m_tags->addItem("All tags");
    m_tags->addItems(AppState::I().brushes().allTags());
    const int i = m_tags->findText(cur);
    if (i >= 0) m_tags->setCurrentIndex(i);
}
void BrushPanel::refresh() {
    rebuildTags();
    m_list->refresh();
    // favourite strip
    auto* fl = qobject_cast<QHBoxLayout*>(m_favs->layout());
    while (QLayoutItem* it = fl->takeAt(0)) { if (it->widget()) it->widget()->deleteLater(); delete it; }
    const Theme th = AppState::I().theme();
    for (const BrushPreset& b : AppState::I().brushes().all()) {
        if (!b.favourite) continue;
        auto* btn = new QToolButton;
        btn->setToolTip(b.name);
        btn->setIconSize(QSize(54, 24));
        btn->setIcon(QIcon(QPixmap::fromImage(renderBrushSample(b, QSize(54, 24), (b.applySuggestedColour && b.suggestColour.isValid()) ? b.suggestColour : QColor(30, 30, 30), th.dark ? QColor(0xf4f1ea) : Qt::white, std::min(b.size, 10.0)))));
        btn->setCheckable(true);
        btn->setChecked(AppState::I().brushId(b.kind) == b.id);
        const QString id = b.id;
        connect(btn, &QToolButton::clicked, this, [id] { AppState::I().selectBrush(id); });
        fl->addWidget(btn);
    }
    fl->addStretch(1);
}
void BrushPanel::editCurrent() {
    BrushEditor dlg(AppState::I().currentBrush().id, this);
    connect(&dlg, &BrushEditor::saved, this, [this] { refresh(); });
    dlg.exec();
    refresh();
}
void BrushPanel::importBrush() {
    const QString f = QFileDialog::getOpenFileName(this, "Import brush", {}, "WIISB brush (*.wbrush *.json)");
    if (f.isEmpty()) return;
    const QString id = AppState::I().brushes().importFrom(f);
    if (id.isEmpty()) { QMessageBox::warning(this, "Import brush", "That file is not a readable brush preset."); return; }
    AppState::I().selectBrush(id);
    refresh();
}

// =================================================================== NumRow
NumRow::NumRow(const QString& label, double lo, double hi, double step, int decimals, QWidget* parent) : QWidget(parent), m_lo(lo), m_hi(hi) {
    auto* l = new QHBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    auto* lab = new QLabel(label);
    lab->setMinimumWidth(110);
    m_slider = new QSlider(Qt::Horizontal);
    m_slider->setRange(0, 1000);
    m_spin = new QDoubleSpinBox;
    m_spin->setRange(lo, hi);
    m_spin->setSingleStep(step);
    m_spin->setDecimals(decimals);
    m_spin->setMinimumWidth(70);
    l->addWidget(lab);
    l->addWidget(m_slider, 1);
    l->addWidget(m_spin);
    connect(m_slider, &QSlider::valueChanged, this, [this](int v) {
        if (m_sync) return;
        m_sync = true;
        m_v = m_lo + (m_hi - m_lo) * v / 1000.0;
        m_spin->setValue(m_v);
        m_sync = false;
        emit changed(m_v);
    });
    connect(m_spin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double v) {
        if (m_sync) return;
        m_sync = true;
        m_v = v;
        m_slider->setValue(int((v - m_lo) / (m_hi - m_lo) * 1000 + 0.5));
        m_sync = false;
        emit changed(m_v);
    });
}
void NumRow::setValue(double v) {
    m_sync = true;
    m_v = std::clamp(v, m_lo, m_hi);
    m_spin->setValue(m_v);
    m_slider->setValue(int((m_v - m_lo) / (m_hi - m_lo) * 1000 + 0.5));
    m_sync = false;
}

// =================================================================== BrushEditor
BrushEditor::BrushEditor(const QString& brushId, QWidget* parent) : QDialog(parent), m_origId(brushId) {
    setWindowTitle("Brush editor");
    resize(760, 640);
    const BrushPreset* b = AppState::I().brushes().find(brushId);
    m_b = b ? *b : AppState::I().brushes().all().first();
    auto* top = new QVBoxLayout(this);
    m_preview = new QLabel;
    m_preview->setMinimumHeight(96);
    m_preview->setAlignment(Qt::AlignCenter);
    top->addWidget(m_preview);
    auto* nameRow = new QHBoxLayout;
    m_name = new QLineEdit(m_b.name);
    m_tagsEdit = new QLineEdit(m_b.tags.join(", "));
    m_tagsEdit->setPlaceholderText("tags, comma separated");
    m_fav = new QCheckBox("Favourite");
    nameRow->addWidget(new QLabel("Name"));
    nameRow->addWidget(m_name, 1);
    nameRow->addWidget(m_tagsEdit, 1);
    nameRow->addWidget(m_fav);
    top->addLayout(nameRow);
    auto* tabs = new QTabWidget;
    top->addWidget(tabs, 1);

    auto addRow = [&](QVBoxLayout* lay, const QString& label, double lo, double hi, double step, int dec, std::function<double()> get, std::function<void(double)> set) {
        auto* r = new NumRow(label, lo, hi, step, dec);
        r->setValue(get());
        connect(r, &NumRow::changed, this, [this, set](double v) { if (m_loading) return; set(v); updatePreview(); });
        m_rows.append({r, [r, get](double) { r->setValue(get()); }});
        lay->addWidget(r);
    };
    // --- tip
    auto* tip = new QWidget;
    auto* tl = new QVBoxLayout(tip);
    addRow(tl, "Default size (px)", 1, 400, 1, 0, [&] { return m_b.size; }, [&](double v) { m_b.size = v; });
    addRow(tl, "Minimum size", 0, 1, 0.01, 2, [&] { return m_b.minSize; }, [&](double v) { m_b.minSize = v; });
    addRow(tl, "Hardness", 0, 1, 0.01, 2, [&] { return m_b.hardness; }, [&](double v) { m_b.hardness = v; });
    addRow(tl, "Spacing", 0.01, 1, 0.01, 2, [&] { return m_b.spacing; }, [&](double v) { m_b.spacing = v; });
    addRow(tl, "Tip roundness", 0.05, 1, 0.01, 2, [&] { return m_b.roundness; }, [&](double v) { m_b.roundness = v; });
    addRow(tl, "Tip angle (deg)", -180, 180, 1, 0, [&] { return m_b.angle; }, [&](double v) { m_b.angle = v; });
    addRow(tl, "Opacity (ceiling)", 0.05, 1, 0.01, 2, [&] { return m_b.opacity; }, [&](double v) { m_b.opacity = v; });
    addRow(tl, "Flow", 0.01, 1, 0.01, 2, [&] { return m_b.flow; }, [&](double v) { m_b.flow = v; });
    auto* checks = new QHBoxLayout;
    m_follow = new QCheckBox("Angle follows stroke direction");
    m_square = new QCheckBox("Square tip");
    m_aa = new QCheckBox("Anti-aliasing");
    m_grid = new QCheckBox("Snap to pixel grid");
    for (auto* c : {m_follow, m_square, m_aa, m_grid}) checks->addWidget(c);
    tl->addLayout(checks);
    tl->addStretch(1);
    tabs->addTab(tip, "Tip");
    // --- dynamics
    auto* dyn = new QWidget;
    auto* dl = new QVBoxLayout(dyn);
    addRow(dl, "Pressure -> size", 0, 1, 0.01, 2, [&] { return m_b.sizePressure; }, [&](double v) { m_b.sizePressure = v; });
    addRow(dl, "Pressure -> opacity", 0, 1, 0.01, 2, [&] { return m_b.opacityPressure; }, [&](double v) { m_b.opacityPressure = v; });
    addRow(dl, "Pressure -> flow", 0, 1, 0.01, 2, [&] { return m_b.flowPressure; }, [&](double v) { m_b.flowPressure = v; });
    addRow(dl, "Speed -> size", -1, 1, 0.01, 2, [&] { return m_b.speedSize; }, [&](double v) { m_b.speedSize = v; });
    addRow(dl, "Taper start (x size)", 0, 12, 0.1, 1, [&] { return m_b.taperStart; }, [&](double v) { m_b.taperStart = v; });
    addRow(dl, "Taper start min", 0, 1, 0.01, 2, [&] { return m_b.taperStartMin; }, [&](double v) { m_b.taperStartMin = v; });
    addRow(dl, "Taper end (x size)", 0, 16, 0.1, 1, [&] { return m_b.taperEnd; }, [&](double v) { m_b.taperEnd = v; });
    addRow(dl, "Taper end min", 0, 1, 0.01, 2, [&] { return m_b.taperEndMin; }, [&](double v) { m_b.taperEndMin = v; });
    addRow(dl, "Stabilisation", 0, 100, 1, 0, [&] { return m_b.stabilisation; }, [&](double v) { m_b.stabilisation = v; });
    addRow(dl, "Pressure smoothing", 0, 1, 0.01, 2, [&] { return m_b.pressureSmooth; }, [&](double v) { m_b.pressureSmooth = v; });
    dl->addStretch(1);
    tabs->addTab(dyn, "Dynamics");
    // --- curves
    auto* cur = new QWidget;
    auto* cl = new QHBoxLayout(cur);
    auto mkCurve = [&](const QString& title, CurveEditor*& ce, std::function<Curve&()> ref) {
        auto* box = new QVBoxLayout;
        box->addWidget(new QLabel(title));
        ce = new CurveEditor;
        ce->setCurve(ref());
        connect(ce, &CurveEditor::curveEdited, this, [this, ref](const Curve& c) { if (m_loading) return; ref() = c; updatePreview(); });
        box->addWidget(ce, 1);
        auto* reset = new QPushButton("Linear");
        connect(reset, &QPushButton::clicked, this, [ce, ref, this] { ref() = Curve::linear(); ce->setCurve(ref()); updatePreview(); });
        box->addWidget(reset);
        cl->addLayout(box);
    };
    mkCurve("Pressure -> size", m_sizeCurve, [this]() -> Curve& { return m_b.sizeCurve; });
    mkCurve("Pressure -> opacity", m_opCurve, [this]() -> Curve& { return m_b.opacityCurve; });
    mkCurve("Pressure -> flow", m_flowCurve, [this]() -> Curve& { return m_b.flowCurve; });
    tabs->addTab(cur, "Pressure curves");
    // --- texture + colour
    auto* tex = new QWidget;
    auto* xl = new QVBoxLayout(tex);
    auto* tr = new QHBoxLayout;
    tr->addWidget(new QLabel("Texture"));
    m_texture = new QComboBox;
    m_texture->addItems({"None", "Paper grain", "Bristles", "Canvas weave"});
    tr->addWidget(m_texture);
    tr->addWidget(new QLabel("Type"));
    m_kind = new QComboBox;
    m_kind->addItems({"Paint", "Smudge / blend", "Eraser"});
    tr->addWidget(m_kind);
    tr->addStretch(1);
    xl->addLayout(tr);
    addRow(xl, "Texture scale", 0.2, 6, 0.05, 2, [&] { return m_b.texScale; }, [&](double v) { m_b.texScale = v; });
    addRow(xl, "Texture depth", 0, 1, 0.01, 2, [&] { return m_b.texDepth; }, [&](double v) { m_b.texDepth = v; });
    addRow(xl, "Pressure fills grain", 0, 1, 0.01, 2, [&] { return m_b.texPressure; }, [&](double v) { m_b.texPressure = v; });
    addRow(xl, "Smudge strength", 0, 1, 0.01, 2, [&] { return m_b.smudgeStrength; }, [&](double v) { m_b.smudgeStrength = v; });
    addRow(xl, "Smudge pick-up", 0, 1, 0.01, 2, [&] { return m_b.smudgePickup; }, [&](double v) { m_b.smudgePickup = v; });
    m_applyColour = new QCheckBox("Switch to this brush's suggested colour when chosen");
    xl->addWidget(m_applyColour);
    xl->addStretch(1);
    tabs->addTab(tex, "Texture");

    auto* btns = new QHBoxLayout;
    auto* save = new QPushButton("Save");
    auto* copy = new QPushButton("Save as copy");
    auto* close = new QPushButton("Close");
    btns->addStretch(1);
    btns->addWidget(save);
    btns->addWidget(copy);
    btns->addWidget(close);
    top->addLayout(btns);

    auto sync = [this] {
        if (m_loading) return;
        m_b.followDirection = m_follow->isChecked(); m_b.squareTip = m_square->isChecked();
        m_b.antialias = m_aa->isChecked(); m_b.snapToGrid = m_grid->isChecked();
        m_b.texture = TexKind(m_texture->currentIndex()); m_b.kind = BrushKind(m_kind->currentIndex());
        m_b.applySuggestedColour = m_applyColour->isChecked();
        updatePreview();
    };
    for (auto* c : {m_follow, m_square, m_aa, m_grid, m_applyColour}) connect(c, &QCheckBox::toggled, this, sync);
    connect(m_texture, QOverload<int>::of(&QComboBox::activated), this, sync);
    connect(m_kind, QOverload<int>::of(&QComboBox::activated), this, sync);
    connect(save, &QPushButton::clicked, this, [this] {
        m_b.name = m_name->text().trimmed().isEmpty() ? m_b.name : m_name->text().trimmed();
        m_b.tags.clear();
        for (auto t : m_tagsEdit->text().split(',', Qt::SkipEmptyParts)) m_b.tags << t.trimmed();
        m_b.favourite = m_fav->isChecked();
        if (m_applyColour->isChecked() && !m_b.suggestColour.isValid()) m_b.suggestColour = AppState::I().fg();
        AppState::I().brushes().update(m_b);
        emit AppState::I().brushChanged();
        emit saved();
    });
    connect(copy, &QPushButton::clicked, this, [this] {
        BrushPreset c = m_b;
        c.id = "user-" + uniqueId();
        c.builtin = false;
        c.name = m_name->text().trimmed() + " copy";
        c.tags.clear();
        for (auto t : m_tagsEdit->text().split(',', Qt::SkipEmptyParts)) c.tags << t.trimmed();
        AppState::I().brushes().update(c);
        AppState::I().selectBrush(c.id);
        emit saved();
    });
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    load();
}
void BrushEditor::load() {
    m_loading = true;
    for (auto& r : m_rows) r.second(0);
    m_follow->setChecked(m_b.followDirection); m_square->setChecked(m_b.squareTip);
    m_aa->setChecked(m_b.antialias); m_grid->setChecked(m_b.snapToGrid);
    m_texture->setCurrentIndex(int(m_b.texture)); m_kind->setCurrentIndex(int(m_b.kind));
    m_applyColour->setChecked(m_b.applySuggestedColour);
    m_fav->setChecked(m_b.favourite);
    m_sizeCurve->setCurve(m_b.sizeCurve); m_opCurve->setCurve(m_b.opacityCurve); m_flowCurve->setCurve(m_b.flowCurve);
    m_loading = false;
    updatePreview();
}
void BrushEditor::updatePreview() {
    const Theme th = AppState::I().theme();
    const QImage img = renderBrushSample(m_b, QSize(std::max(600, width() - 40), 92), AppState::I().fg(), th.dark ? QColor(0xf4f1ea) : Qt::white, std::min(m_b.size, 40.0));
    m_preview->setPixmap(QPixmap::fromImage(img));
}
} // namespace wp
