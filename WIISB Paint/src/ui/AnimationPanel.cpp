#include "ui/AnimationPanel.h"
#include "ui/Icons.h"
#include <QApplication>
#include <QHBoxLayout>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace wp {
// =================================================================== FrameStrip
FrameStrip::FrameStrip(QWidget* parent) : QWidget(parent) {
    setMouseTracking(false);
    setFixedHeight(kCellH);
}
void FrameStrip::setSession(DocSession* s) {
    m_s = s;
    m_thumbs.clear();
    m_dragging = false;
    m_pressIndex = m_dropIndex = -1;
    relayout();
}
void FrameStrip::relayout() {
    const int n = (m_s && m_s->doc) ? m_s->doc->frameCount() : 0;
    setMinimumWidth(std::max(1, n) * kCellW + 4);
    updateGeometry();
    update();
}
QSize FrameStrip::sizeHint() const {
    const int n = (m_s && m_s->doc) ? m_s->doc->frameCount() : 0;
    return QSize(std::max(1, n) * kCellW + 4, kCellH);
}
void FrameStrip::invalidate(int frame) {
    if (frame < 0) m_thumbs.clear(); else m_thumbs.remove(frame);
    update();
}
int FrameStrip::indexAt(const QPoint& p) const {
    if (!m_s || !m_s->doc) return -1;
    const int i = p.x() / kCellW;
    return (p.x() >= 0 && i < m_s->doc->frameCount()) ? i : -1;
}
void FrameStrip::buildNextThumb() {
    m_building = false;
    if (!m_s || !m_s->doc) return;
    const Document& d = *m_s->doc;
    const QRect vis = visibleRegion().boundingRect();
    const int first = std::max(0, vis.left() / kCellW), last = std::min(d.frameCount() - 1, vis.right() / kCellW);
    for (int i = first; i <= last; ++i) {
        if (m_thumbs.contains(i)) continue;
        const QImage full = d.compositeFrame(i);
        m_thumbs.insert(i, full.scaled(QSize(kCellW - 10, 54), Qt::KeepAspectRatio, Qt::SmoothTransformation));
        update(cellRect(i));
        m_building = true;           // more may follow; one per event-loop turn keeps the window responsive
        QTimer::singleShot(0, this, [this] { buildNextThumb(); });
        return;
    }
}
void FrameStrip::paintEvent(QPaintEvent* ev) {
    QPainter p(this);
    const Theme th = AppState::I().theme();
    p.fillRect(ev->rect(), th.panel);
    if (!m_s || !m_s->doc) return;
    const Document& d = *m_s->doc;
    p.setRenderHint(QPainter::Antialiasing, true);
    bool missing = false;
    for (int i = 0; i < d.frameCount(); ++i) {
        const QRect cell = cellRect(i);
        if (!cell.intersects(ev->rect())) continue;
        const bool cur = i == d.currentFrame();
        const QRect box = cell.adjusted(3, 3, -3, -3);
        p.setPen(QPen(cur ? th.accent : th.border, cur ? 2 : 1));
        p.setBrush(cur ? th.panelAlt : th.panel);
        p.drawRoundedRect(QRectF(box).adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
        const QRect ph(box.left() + 4, box.top() + 4, box.width() - 8, 54);
        p.fillRect(ph, QColor(th.dark ? 0x3a3d42 : 0xd8d8d8));
        const auto it = m_thumbs.constFind(i);
        if (it != m_thumbs.constEnd()) {
            const QImage& t = *it;
            p.drawImage(QPoint(ph.left() + (ph.width() - t.width()) / 2, ph.top() + (ph.height() - t.height()) / 2), t);
        } else missing = true;
        p.setPen(cur ? th.accent : th.textDim);
        QFont f = font();
        f.setBold(cur);
        p.setFont(f);
        p.drawText(QRect(box.left() + 4, ph.bottom() + 1, box.width() - 8, 14), Qt::AlignLeft | Qt::AlignVCenter, QString::number(i + 1));
    }
    if (m_dragging && m_dropIndex >= 0) {   // insertion marker
        const int x = (m_dropIndex > m_pressIndex ? m_dropIndex + 1 : m_dropIndex) * kCellW;
        p.setPen(QPen(th.accent, 3));
        p.drawLine(x, 4, x, kCellH - 4);
    }
    if (missing && !m_building) { m_building = true; QTimer::singleShot(0, this, [this] { buildNextThumb(); }); }
}
void FrameStrip::mousePressEvent(QMouseEvent* e) {
    const int i = indexAt(e->pos());
    if (e->button() == Qt::RightButton) { if (i >= 0) emit menuRequested(i, e->globalPosition().toPoint()); return; }
    if (e->button() != Qt::LeftButton) return;
    m_pressIndex = i;
    m_pressPos = e->pos();
    m_dragging = false;
}
void FrameStrip::mouseMoveEvent(QMouseEvent* e) {
    if (m_pressIndex < 0 || !(e->buttons() & Qt::LeftButton)) return;
    if (!m_dragging && (e->pos() - m_pressPos).manhattanLength() > 8) m_dragging = true;
    if (m_dragging) { m_dropIndex = std::clamp(indexAt(e->pos()), -1, 100000); update(); }
}
void FrameStrip::mouseReleaseEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton || m_pressIndex < 0) return;
    const int from = m_pressIndex, to = m_dragging ? indexAt(e->pos()) : -1;
    const bool wasDrag = m_dragging;
    m_pressIndex = m_dropIndex = -1;
    m_dragging = false;
    update();
    if (!wasDrag) emit frameClicked(from);
    else if (to >= 0 && to != from) emit frameDropped(from, to);
}

// =================================================================== AnimationPanel
namespace {
QToolButton* iconButton(const QString& icon, const QString& tip) {
    const Theme th = AppState::I().theme();
    auto* b = new QToolButton;
    b->setAutoRaise(true);
    b->setFocusPolicy(Qt::NoFocus);
    b->setIcon(makeIcon(icon, th.text, th.accent));
    b->setProperty("iconName", icon);
    b->setIconSize(QSize(18, 18));
    b->setToolTip(tip);
    return b;
}
QToolButton* chipButton(const QString& text, const QString& tip) {
    auto* b = new QToolButton;
    b->setObjectName("chip");
    b->setText(text);
    b->setCheckable(true);
    b->setFocusPolicy(Qt::NoFocus);
    b->setToolTip(tip);
    return b;
}
} // namespace

AnimationPanel::AnimationPanel(QWidget* parent) : QWidget(parent) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 4, 6, 4);
    root->setSpacing(4);
    m_pages = new QStackedWidget;
    root->addWidget(m_pages);

    // ---- page 0: a still image ----
    auto* off = new QWidget;
    auto* ol = new QHBoxLayout(off);
    auto* msg = new QLabel("This is a still picture. Turn on animation to make it a flip-book: every frame is a full set of layers, "
                           "you can draw, copy and re-order frames, change the speed at any time, and export a GIF.");
    msg->setWordWrap(true);
    msg->setObjectName("dim");
    m_fpsOff = new QSpinBox;
    m_fpsOff->setRange(kMinFps, kMaxFps);
    m_fpsOff->setValue(12);
    m_fpsOff->setSuffix(" fps");
    m_fpsOff->setToolTip("Frames per second. You can change it later.");
    m_turnOn = new QPushButton("Turn on animation");
    ol->addWidget(msg, 1);
    ol->addWidget(m_fpsOff);
    ol->addWidget(m_turnOn);
    m_pages->addWidget(off);

    // ---- page 1: the timeline ----
    auto* on = new QWidget;
    auto* vl = new QVBoxLayout(on);
    vl->setContentsMargins(0, 0, 0, 0);
    vl->setSpacing(4);
    auto* row = new QHBoxLayout;
    row->setSpacing(3);
    m_first = iconButton("first", "First frame");
    m_prev = iconButton("step_prev", "Previous frame  ( , )");
    m_play = iconButton("play", "Play / pause  ( P )");
    m_next = iconButton("step_next", "Next frame  ( . )");
    m_last = iconButton("last", "Last frame");
    for (auto* b : {m_first, m_prev, m_play, m_next, m_last}) row->addWidget(b);
    row->addSpacing(8);
    row->addWidget(new QLabel("Frame"));
    m_frame = new QSpinBox;
    m_frame->setRange(1, 1);
    m_frame->setMinimumWidth(56);
    m_frame->setToolTip("Go to a frame");
    row->addWidget(m_frame);
    m_count = new QLabel("/ 1");
    row->addWidget(m_count);
    row->addSpacing(8);
    row->addWidget(new QLabel("Speed"));
    m_fps = new QSpinBox;
    m_fps->setRange(kMinFps, kMaxFps);
    m_fps->setSuffix(" fps");
    m_fps->setMinimumWidth(78);
    m_fps->setToolTip("Frames per second. Changes how fast it plays and how long a GIF export lasts. Saved with the project.");
    row->addWidget(m_fps);
    m_loop = chipButton("Loop", "Start again from the first frame after the last");
    m_onion = chipButton("Onion skin", "Show the previous frame in red and the next frame in green while you draw");
    row->addWidget(m_loop);
    row->addWidget(m_onion);
    row->addSpacing(8);
    m_info = new QLabel;
    m_info->setObjectName("dim");
    row->addWidget(m_info, 1);
    m_new = iconButton("plus", "New blank frame after this one  ( N )");
    m_dup = iconButton("duplicate", "Duplicate this frame  ( Shift+N )");
    m_del = iconButton("trash", "Delete this frame");
    m_left = iconButton("step_prev", "Move this frame earlier");
    m_right = iconButton("step_next", "Move this frame later");
    for (auto* b : {m_new, m_dup, m_del, m_left, m_right}) row->addWidget(b);
    m_export = new QToolButton;
    m_export->setText("Export...");
    m_export->setToolTip("Export the animation as a GIF or as PNG pictures");
    m_export->setFocusPolicy(Qt::NoFocus);
    row->addWidget(m_export);
    vl->addLayout(row);
    m_scroll = new QScrollArea;
    m_scroll->setWidgetResizable(false);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_strip = new FrameStrip;
    m_scroll->setWidget(m_strip);
    m_scroll->setFixedHeight(FrameStrip::kCellH + 16);
    vl->addWidget(m_scroll);
    m_carry = new QCheckBox("Keep the selected layer in every new frame (paper, background)");
    m_carry->setToolTip("Each frame has its own layers. A new blank frame copies your layer setup; layers marked like this also keep their pixels.");
    vl->addWidget(m_carry);
    m_pages->addWidget(on);

    m_timer.setTimerType(Qt::PreciseTimer);
    m_timer.setInterval(4);
    connect(&m_timer, &QTimer::timeout, this, [this] { tick(); });

    connect(m_turnOn, &QPushButton::clicked, this, [this] { turnOn(m_fpsOff->value()); });
    connect(m_first, &QToolButton::clicked, this, [this] { goTo(0); });
    connect(m_last, &QToolButton::clicked, this, [this] { if (m_s && m_s->doc) goTo(m_s->doc->frameCount() - 1); });
    connect(m_prev, &QToolButton::clicked, this, [this] { step(-1); });
    connect(m_next, &QToolButton::clicked, this, [this] { step(+1); });
    connect(m_play, &QToolButton::clicked, this, [this] { togglePlay(); });
    connect(m_frame, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int v) { if (!m_sync) goTo(v - 1); });
    connect(m_fps, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int v) { if (!m_sync) setFps(v); });
    connect(m_loop, &QToolButton::toggled, this, [this](bool b) { if (!m_sync) setLoop(b); });
    connect(m_onion, &QToolButton::toggled, this, [this](bool b) { if (!m_sync) setOnion(b); });
    connect(m_new, &QToolButton::clicked, this, [this] { newFrame(); });
    connect(m_dup, &QToolButton::clicked, this, [this] { duplicateFrame(); });
    connect(m_del, &QToolButton::clicked, this, [this] { deleteFrame(); });
    connect(m_left, &QToolButton::clicked, this, [this] {
        if (m_s && m_s->doc) { const int c = m_s->doc->currentFrame(); edit("Move frame", [&] { return m_s->doc->moveFrame(c, c - 1); }); }
    });
    connect(m_right, &QToolButton::clicked, this, [this] {
        if (m_s && m_s->doc) { const int c = m_s->doc->currentFrame(); edit("Move frame", [&] { return m_s->doc->moveFrame(c, c + 1); }); }
    });
    connect(m_export, &QToolButton::clicked, this, [this] { emit exportRequested(); });
    connect(m_strip, &FrameStrip::frameClicked, this, [this](int i) { goTo(i); });
    connect(m_strip, &FrameStrip::frameDropped, this, [this](int from, int to) {
        if (m_s && m_s->doc) edit("Move frame", [&] { return m_s->doc->moveFrame(from, to); });
    });
    connect(m_strip, &FrameStrip::menuRequested, this, [this](int i, const QPoint& g) { showMenu(i, g); });
    connect(m_carry, &QCheckBox::toggled, this, [this](bool on) {
        if (m_sync || !m_s || !m_s->doc) return;
        edit("Keep layer in new frames", [&] {
            Layer* l = m_s->doc->active();
            if (!l || l->isFolder || l->carry == on) return false;
            l->carry = on;
            return true;
        });
    });
    refresh();
}

void AnimationPanel::setSession(DocSession* s) {
    pause();
    m_s = s;
    m_strip->setSession(s);
    refresh();
}

void AnimationPanel::refresh() {
    m_sync = true;
    const bool anim = m_s && m_s->doc && m_s->doc->animated();
    m_pages->setCurrentIndex(anim ? 1 : 0);
    if (anim) {
        const Document& d = *m_s->doc;
        const int n = d.frameCount(), cur = m_playing ? m_playFrame : d.currentFrame();
        m_frame->setRange(1, n);
        m_frame->setValue(cur + 1);
        m_count->setText(QString("/ %1").arg(n));
        m_fps->setValue(d.fps());
        m_loop->setChecked(d.loopPlayback());
        m_onion->setChecked(d.onionSkin());
        QString info = QString("%1 frame%2, %3 s").arg(n).arg(n == 1 ? "" : "s").arg(d.durationSeconds(), 0, 'f', d.durationSeconds() < 10 ? 2 : 1);
        if (d.fps() > 50) info += " (GIF caps at 50 fps)";
        if (!m_playing && !m_report.isEmpty()) info = m_report;
        m_info->setText(info);
        m_play->setIcon(makeIcon(m_playing ? "pause" : "play", AppState::I().theme().text, AppState::I().theme().accent));
        m_play->setProperty("iconName", m_playing ? "pause" : "play");
        m_prev->setEnabled(n > 1); m_next->setEnabled(n > 1); m_first->setEnabled(cur > 0); m_last->setEnabled(cur < n - 1);
        m_play->setEnabled(n > 1);
        m_new->setEnabled(!m_playing && n < kMaxFrames); m_dup->setEnabled(!m_playing && n < kMaxFrames);
        m_del->setEnabled(!m_playing && n > 1);
        m_left->setEnabled(!m_playing && cur > 0); m_right->setEnabled(!m_playing && cur < n - 1);
        const Layer* al = d.activeId() >= 0 ? d.find(d.activeId()) : nullptr;
        m_carry->setEnabled(al && !al->isFolder && !m_playing);
        m_carry->setChecked(al && al->carry);
        m_strip->relayout();
        m_scroll->ensureVisible(FrameStrip::kCellW * cur + FrameStrip::kCellW / 2, 0, FrameStrip::kCellW, 0);
        m_strip->update();
    }
    m_sync = false;
}

void AnimationPanel::currentFrameEdited() {
    if (m_s && m_s->doc && m_s->doc->animated()) m_strip->invalidate(m_s->doc->currentFrame());
}

void AnimationPanel::edit(const QString& name, const std::function<bool()>& fn) {
    if (!m_s || !m_s->doc || !m_s->hist) return;
    pause();
    m_s->hist->begin();
    if (!fn()) { m_s->hist->cancel(); return; }
    m_s->hist->commit(name);
    m_strip->invalidate();
    refresh();
    emit structureEdited(name);
}

void AnimationPanel::turnOn(int fps) {
    edit("Turn on animation", [&] {
        Document& d = *m_s->doc;
        if (d.animated()) return false;
        d.enableAnimation(fps);
        std::function<void(std::vector<Layer>&)> mark = [&](std::vector<Layer>& v) {
            for (Layer& l : v) { if (!l.isFolder && l.name == "Paper") l.carry = true; mark(l.children); }
        };
        mark(d.root());
        return true;
    });
}
void AnimationPanel::turnOff() {
    edit("Turn off animation", [&] {
        Document& d = *m_s->doc;
        if (!d.animated()) return false;
        d.disableAnimation();
        return true;
    });
}
void AnimationPanel::newFrame() {
    if (!m_s || !m_s->doc || !m_s->doc->animated()) return;
    edit("New frame", [&] { return m_s->doc->addFrame(false) >= 0; });
}
void AnimationPanel::duplicateFrame() {
    if (!m_s || !m_s->doc || !m_s->doc->animated()) return;
    edit("Duplicate frame", [&] { return m_s->doc->addFrame(true) >= 0; });
}
void AnimationPanel::deleteFrame() {
    if (!m_s || !m_s->doc || !m_s->doc->animated()) return;
    edit("Delete frame", [&] { return m_s->doc->removeFrame(m_s->doc->currentFrame()); });
}
void AnimationPanel::goTo(int index) {
    if (!m_s || !m_s->doc || !m_s->doc->animated()) return;
    pause();
    if (index == m_s->doc->currentFrame() || !m_s->doc->gotoFrame(index)) { refresh(); return; }
    m_report.clear();
    refresh();
    emit frameSwitched();
}
void AnimationPanel::step(int delta) {
    if (!m_s || !m_s->doc || !m_s->doc->animated()) return;
    const Document& d = *m_s->doc;
    const int n = d.frameCount();
    int i = (m_playing ? m_playFrame : d.currentFrame()) + delta;
    if (d.loopPlayback()) i = ((i % n) + n) % n; else i = std::clamp(i, 0, n - 1);
    goTo(i);
}
void AnimationPanel::setFps(int fps) {
    if (!m_s || !m_s->doc || !m_s->doc->animated()) return;
    fps = std::clamp(fps, kMinFps, kMaxFps);
    if (m_s->doc->fps() == fps) return;
    m_s->doc->setFps(fps);
    m_s->markDirty();
    if (m_playing) { m_startFrame = m_playFrame; m_clock.restart(); m_lastIndexShown = -1; }   // keep going from here at the new speed
    refresh();
    emit settingsEdited();
}
void AnimationPanel::setOnion(bool on) {
    if (!m_s || !m_s->doc || !m_s->doc->animated() || m_s->doc->onionSkin() == on) return;
    m_s->doc->setOnionSkin(on);
    m_s->markDirty();
    refresh();
    emit settingsEdited();
}
void AnimationPanel::setLoop(bool on) {
    if (!m_s || !m_s->doc || !m_s->doc->animated() || m_s->doc->loopPlayback() == on) return;
    m_s->doc->setLoopPlayback(on);
    m_s->markDirty();
    refresh();
    emit settingsEdited();
}

// ------------------------------------------------------------------ playback
// Frames are shown by the clock, not by counting timer ticks: if drawing a frame is slow, frames are skipped and the
// animation still lasts exactly frameCount / fps seconds.
void AnimationPanel::buildPlaybackCache() {
    m_cache.clear();
    m_cached = false;
    const Document& d = *m_s->doc;
    const qint64 bytes = qint64(d.frameCount()) * d.width() * d.height() * 4;
    if (bytes > (qint64(700) << 20)) return;          // too big to hold: composite each frame as it is shown
    QApplication::setOverrideCursor(Qt::BusyCursor);
    m_cache.reserve(size_t(d.frameCount()));
    for (int i = 0; i < d.frameCount(); ++i) m_cache.push_back(d.compositeFrame(i));
    m_cached = true;
    QApplication::restoreOverrideCursor();
}
QImage AnimationPanel::frameImage(int i) {
    if (m_cached && i >= 0 && i < int(m_cache.size())) return m_cache[size_t(i)];
    return m_s->doc->compositeFrame(i);
}
void AnimationPanel::togglePlay() { if (m_playing) pause(); else play(); }
void AnimationPanel::play() {
    if (m_playing || !m_s || !m_s->doc || !m_s->doc->animated() || m_s->doc->frameCount() < 2) return;
    m_report.clear();
    buildPlaybackCache();
    m_playing = true;
    m_startFrame = m_playFrame = m_s->doc->currentFrame();
    m_shown = 0;
    m_lastIndexShown = -1;
    refresh();
    emit playbackChanged(true);
    m_clock.start();
    m_timer.start();
    tick();
}
void AnimationPanel::tick() {
    if (!m_playing || !m_s || !m_s->doc) return;
    const Document& d = *m_s->doc;
    const int n = d.frameCount();
    const double secs = double(m_clock.nsecsElapsed()) / 1e9;
    const long long steps = static_cast<long long>(std::floor(secs * d.fps()));
    const long long raw = m_startFrame + steps;
    int idx;
    if (d.loopPlayback()) idx = int(raw % n);
    else if (raw >= n) { m_playFrame = n - 1; pause(); return; }       // the last frame has had its full time
    else idx = int(raw);
    if (idx == m_lastIndexShown) return;
    m_lastIndexShown = idx;
    m_playFrame = idx;
    ++m_shown;
    m_frame->blockSignals(true); m_frame->setValue(idx + 1); m_frame->blockSignals(false);
    m_strip->update();
    m_scroll->ensureVisible(FrameStrip::kCellW * idx + FrameStrip::kCellW / 2, 0, FrameStrip::kCellW, 0);
    emit playbackImage(frameImage(idx));
}
void AnimationPanel::pause() {
    if (!m_playing) return;
    m_timer.stop();
    m_playing = false;
    const double secs = double(m_clock.nsecsElapsed()) / 1e9;
    const long long wanted = static_cast<long long>(std::floor(secs * (m_s && m_s->doc ? m_s->doc->fps() : 12)));
    m_report = QString("Played %1 frames in %2 s").arg(m_shown).arg(secs, 0, 'f', 1);
    if (wanted - m_shown > 2) m_report += QString(" (%1 skipped: the picture is large for this computer)").arg(wanted - m_shown);
    if (m_s && m_s->doc && m_s->doc->animated()) m_s->doc->gotoFrame(m_playFrame);   // stay on the frame you stopped at
    m_cache.clear();
    m_cached = false;
    emit playbackChanged(false);
    refresh();
    emit frameSwitched();
}

void AnimationPanel::showMenu(int index, const QPoint& globalPos) {
    QMenu m(this);
    m.addAction("Go to frame", this, [this, index] { goTo(index); });
    m.addSeparator();
    m.addAction("New blank frame after this", this, [this, index] { goTo(index); newFrame(); });
    m.addAction("Duplicate", this, [this, index] { goTo(index); duplicateFrame(); });
    m.addAction("Delete", this, [this, index] { goTo(index); deleteFrame(); })->setEnabled(m_s && m_s->doc && m_s->doc->frameCount() > 1);
    m.exec(globalPos);
}
} // namespace wp
