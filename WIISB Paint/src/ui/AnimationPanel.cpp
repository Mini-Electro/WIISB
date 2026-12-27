#include "ui/AnimationPanel.h"
#include "ui/Icons.h"
#include <QApplication>
#include <QHBoxLayout>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QToolTip>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace wp {
void carryPaperLayers(std::vector<Layer>& layers) {
    for (Layer& l : layers) { if (!l.isFolder && l.name == "Paper") l.carry = true; carryPaperLayers(l.children); }
}
// =================================================================== FrameStrip
FrameStrip::FrameStrip(QWidget* parent) : QWidget(parent) {
    setMouseTracking(false);
    setFixedHeight(kCellH);
}
void FrameStrip::setSession(DocSession* s) {
    m_s = s;
    m_thumbs.clear();
    m_dragging = false;
    m_pressIndex = m_dropIndex = m_dragSound = m_playhead = -1;
    relayout();
}
void FrameStrip::relayout() {
    setFixedSize(sizeHint());
    update();
}
QSize FrameStrip::sizeHint() const {
    const int n = (m_s && m_s->doc) ? m_s->doc->frameCount() : 0;
    return QSize(std::max(1, n) * kCellW + 4, cellHeight() + lanes() * kLaneH);
}
void FrameStrip::setPlayhead(int frame) {
    if (m_playhead == frame) return;
    m_playhead = frame;
    update();
}
std::vector<FrameStrip::Bar> FrameStrip::bars() const {
    std::vector<Bar> out;
    if (!m_s || !m_s->doc || !m_s->doc->animated()) return out;
    const Document& d = *m_s->doc;
    std::vector<const SoundClip*> order;
    for (const SoundClip& c : d.sounds()) order.push_back(&c);
    std::stable_sort(order.begin(), order.end(), [](const SoundClip* a, const SoundClip* b) { return a->startFrame < b->startFrame; });
    const double end = double(d.frameCount()) * kCellW;
    std::vector<double> laneEnd;
    for (const SoundClip* c : order) {
        const double width = std::max(12.0, c->seconds() * d.fps() * kCellW);
        const double from = double(c->startFrame) * kCellW;
        size_t lane = 0;
        while (lane < laneEnd.size() && laneEnd[lane] > from) ++lane;   // the first lane that is free by then
        if (lane == laneEnd.size()) laneEnd.push_back(0);
        laneEnd[lane] = std::min(end, from + width);
        const double x = double(c->id == m_dragSound ? m_dragTo : c->startFrame) * kCellW;
        const double right = std::min(end, x + width);
        out.push_back({c->id, int(lane), QRect(int(x) + 2, int(lane) * kLaneH + 1, std::max(8, int(right - x) - 4), kLaneH - 2), x + width > end + 1});
    }
    const int top = kCellH - std::min(int(laneEnd.size()), 2) * kLaneH;   // below the thumbnails
    for (Bar& b : out) b.rect.translate(0, top);
    return out;
}
int FrameStrip::lanes() const {
    int n = 0;
    for (const Bar& b : bars()) n = std::max(n, b.lane + 1);
    return n;
}
int FrameStrip::barAt(const QPoint& p) const {
    for (const Bar& b : bars()) if (b.rect.contains(p)) return b.id;
    return -1;
}
void FrameStrip::paintSounds(QPainter& p, const QRect& exposed) {
    const Document& d = *m_s->doc;
    const Theme th = AppState::I().theme();
    const double secondsPerPixel = 1.0 / (double(d.fps()) * kCellW);
    for (const Bar& b : bars()) {
        if (!b.rect.intersects(exposed)) continue;
        const SoundClip* clip = nullptr;
        for (const SoundClip& c : d.sounds()) if (c.id == b.id) clip = &c;
        if (!clip) continue;
        QColor fill = th.accent;
        fill.setAlpha(b.id == m_dragSound ? 90 : 45);
        p.setPen(QPen(th.accent, 1));
        p.setBrush(fill);
        p.drawRoundedRect(QRectF(b.rect).adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
        // the wave: the loudest sample under every second pixel
        QColor wave = th.accent;
        wave.setAlpha(150);
        p.setPen(QPen(wave, 1));
        const int mid = b.rect.center().y();
        const double half = b.rect.height() / 2.0 - 1;
        const int16_t* s = clip->pcm->data();
        for (int x = std::max(b.rect.left() + 3, exposed.left()); x <= std::min(b.rect.right() - 3, exposed.right()); x += 2) {
            const size_t from = size_t((x - b.rect.left()) * secondsPerPixel * kSoundRate);
            const size_t to = std::min(clip->samples(), size_t((x + 2 - b.rect.left()) * secondsPerPixel * kSoundRate));
            if (from >= to) continue;
            const size_t stride = std::max<size_t>(1, (to - from) / 32);
            int peak = 0;
            for (size_t i = from; i < to; i += stride) peak = std::max(peak, std::abs(int(s[i * 2])));
            // square root: quiet sounds still show their shape
            const int h = int(std::sqrt(std::min(1.0, peak * double(clip->volume) / 32768.0)) * half + 0.5);
            p.drawLine(x, mid - h, x, mid + h);
        }
        QFont f = font();
        f.setPixelSize(11);
        p.setFont(f);
        const QRect label = b.rect.adjusted(5, 0, b.cut ? -16 : -4, 0);
        const QString name = p.fontMetrics().elidedText(clip->name, Qt::ElideRight, label.width() - 6);
        if (!name.isEmpty()) {
            QColor backing = th.panel;
            backing.setAlpha(215);
            p.fillRect(QRect(label.left(), label.top() + 1, p.fontMetrics().horizontalAdvance(name) + 6, label.height() - 1), backing);
            p.setPen(th.text);
            p.drawText(label.adjusted(3, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, name);
        }
        if (b.cut) p.drawText(b.rect.adjusted(0, 0, -5, 0), Qt::AlignRight | Qt::AlignVCenter, QString(QChar(0x00BB)));
    }
    const int head = m_playhead >= 0 ? m_playhead : d.currentFrame();
    if (!d.sounds().empty()) {
        p.setPen(QPen(th.accent, 1));
        p.drawLine(head * kCellW + 2, cellHeight(), head * kCellW + 2, height());
    }
}
bool FrameStrip::event(QEvent* e) {
    if (e->type() == QEvent::ToolTip && m_s && m_s->doc) {
        auto* help = static_cast<QHelpEvent*>(e);
        const int id = barAt(help->pos());
        QString tip;
        for (const SoundClip& c : m_s->doc->sounds())
            if (c.id == id)
                tip = QString("%1\n%2 s, starts on frame %3, volume %4%\nDrag to move, right-click for more")
                          .arg(c.name).arg(c.seconds(), 0, 'f', 2).arg(c.startFrame + 1).arg(int(c.volume * 100 + 0.5f));
        if (tip.isEmpty()) QToolTip::hideText(); else QToolTip::showText(help->globalPos(), tip, this);
        return true;
    }
    return QWidget::event(e);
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
    const int high = cellHeight();   // worked out once: it depends on how the sounds are laid out
    for (int i = 0; i < d.frameCount(); ++i) {
        const QRect cell(i * kCellW, 0, kCellW, high);
        if (!cell.intersects(ev->rect())) continue;
        const bool cur = i == (m_playhead >= 0 ? m_playhead : d.currentFrame());
        const QRect box = cell.adjusted(3, 3, -3, -3);
        p.setPen(QPen(cur ? th.accent : th.border, cur ? 2 : 1));
        p.setBrush(cur ? th.panelAlt : th.panel);
        p.drawRoundedRect(QRectF(box).adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
        // with sounds below, the thumbnail fills the cell and the number sits on it
        const bool compact = cell.height() < kCellH;
        const QRect ph = compact ? box.adjusted(3, 3, -3, -3) : QRect(box.left() + 4, box.top() + 4, box.width() - 8, 54);
        p.fillRect(ph, QColor(th.dark ? 0x3a3d42 : 0xd8d8d8));
        const auto it = m_thumbs.constFind(i);
        if (it != m_thumbs.constEnd()) {
            QSize size = it->size();
            if (size.width() > ph.width() || size.height() > ph.height()) size.scale(ph.size(), Qt::KeepAspectRatio);
            p.setRenderHint(QPainter::SmoothPixmapTransform, true);
            p.drawImage(QRect(QPoint(ph.left() + (ph.width() - size.width()) / 2, ph.top() + (ph.height() - size.height()) / 2), size), *it);
        } else missing = true;
        QFont f = font();
        f.setBold(cur);
        if (compact) f.setPixelSize(11);
        p.setFont(f);
        const QString number = QString::number(i + 1);
        QRect at(box.left() + 4, ph.bottom() + 1, box.width() - 8, 14);
        if (compact) {
            at = QRect(box.left() + 3, box.bottom() - 15, p.fontMetrics().horizontalAdvance(number) + 8, 13);
            p.fillRect(at, th.panel);
            at.translate(4, 0);
        }
        p.setPen(cur ? th.accent : th.textDim);
        p.drawText(at, Qt::AlignLeft | Qt::AlignVCenter, number);
    }
    if (m_dragging && m_dropIndex >= 0) {   // insertion marker
        const int x = (m_dropIndex > m_pressIndex ? m_dropIndex + 1 : m_dropIndex) * kCellW;
        p.setPen(QPen(th.accent, 3));
        p.drawLine(x, 4, x, cellHeight() - 4);
    }
    paintSounds(p, ev->rect());
    if (missing && !m_building) { m_building = true; QTimer::singleShot(0, this, [this] { buildNextThumb(); }); }
}
void FrameStrip::mousePressEvent(QMouseEvent* e) {
    if (e->pos().y() >= cellHeight()) {   // the sound lanes
        if (!m_s || !m_s->doc) return;
        const int id = barAt(e->pos());
        const int frame = std::clamp(e->pos().x() / kCellW, 0, m_s->doc->frameCount() - 1);
        if (e->button() == Qt::RightButton) emit soundMenuRequested(id, frame, e->globalPosition().toPoint());
        else if (e->button() == Qt::LeftButton && id >= 0)
            for (const SoundClip& c : m_s->doc->sounds())
                if (c.id == id) { m_dragSound = id; m_dragTo = c.startFrame; m_dragGrab = e->pos().x() / kCellW - c.startFrame; }
        return;
    }
    const int i = indexAt(e->pos());
    if (e->button() == Qt::RightButton) { if (i >= 0) emit menuRequested(i, e->globalPosition().toPoint()); return; }
    if (e->button() != Qt::LeftButton) return;
    m_pressIndex = i;
    m_pressPos = e->pos();
    m_dragging = false;
}
void FrameStrip::mouseMoveEvent(QMouseEvent* e) {
    if (m_dragSound >= 0 && m_s && m_s->doc) {
        const int to = std::clamp(int(std::floor(e->pos().x() / double(kCellW))) - m_dragGrab, 0, m_s->doc->frameCount() - 1);
        if (to != m_dragTo) { m_dragTo = to; update(); }
        return;
    }
    if (m_pressIndex < 0 || !(e->buttons() & Qt::LeftButton)) return;
    if (!m_dragging && (e->pos() - m_pressPos).manhattanLength() > 8) m_dragging = true;
    if (m_dragging) { m_dropIndex = std::clamp(indexAt(e->pos()), -1, 100000); update(); }
}
void FrameStrip::mouseReleaseEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton && m_dragSound >= 0) {
        const int id = m_dragSound, to = m_dragTo;
        m_dragSound = -1;
        update();
        emit soundMoved(id, to);
        return;
    }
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
    root->setContentsMargins(6, 2, 6, 2);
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
    auto* fromVideo = new QPushButton("Import video...");
    ol->addWidget(msg, 1);
    ol->addWidget(m_fpsOff);
    ol->addWidget(m_turnOn);
    ol->addWidget(fromVideo);
    connect(fromVideo, &QPushButton::clicked, this, [this] { emit importVideoRequested(); });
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
    m_export->setToolTip("Export the animation as a video (with its sounds), a GIF or PNG pictures");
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
    auto* bottom = new QHBoxLayout;
    bottom->setSpacing(3);
    bottom->addWidget(m_carry, 1);
    const int slim = int(20 * AppState::I().uiScale() + 0.5);   // no taller than the checkbox beside them
    auto textButton = [](const QString& text, const QString& tip) {
        auto* b = new QToolButton;
        b->setText(text);
        b->setToolTip(tip);
        b->setFocusPolicy(Qt::NoFocus);
        return b;
    };
    m_video = textButton("Import video...", "Turn a video into frames of this animation, or of a new one");
    m_addSound = textButton("Add sound...", "Put a sound (or a video's sound) into the animation, starting on the current frame");
    m_hear = chipButton("Sound on", "Hear the sounds while playing. Exported videos always include them.");
    for (QToolButton* b : {m_video, m_addSound, m_hear}) {
        b->setFixedHeight(slim);
        b->setStyleSheet("QToolButton { padding-top: 0px; padding-bottom: 0px; }");
    }
    bottom->addWidget(m_video);
    bottom->addWidget(m_addSound);
    bottom->addWidget(m_hear);
    vl->addLayout(bottom);
    m_pages->addWidget(on);
    m_soundOn = AppState::I().settings().value("anim/sound", true).toBool();
    connect(m_video, &QToolButton::clicked, this, [this] { emit importVideoRequested(); });
    connect(m_addSound, &QToolButton::clicked, this, [this] { emit addSoundRequested(-1); });
    connect(m_hear, &QToolButton::toggled, this, [this](bool b) { if (!m_sync) setSoundOn(b); });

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
    connect(m_strip, &FrameStrip::soundMoved, this, [this](int id, int frame) { moveSound(id, frame); });
    connect(m_strip, &FrameStrip::soundMenuRequested, this, [this](int id, int frame, const QPoint& g) { showSoundMenu(id, frame, g); });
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
        m_hear->setChecked(m_soundOn);
        m_hear->setText(m_soundOn ? "Sound on" : "Sound off");
        m_hear->setEnabled(!d.sounds().empty());
        m_strip->relayout();
        const int lanes = m_strip->lanes();
        m_scroll->setVerticalScrollBarPolicy(lanes > 2 ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
        m_scroll->ensureVisible(FrameStrip::kCellW * cur + FrameStrip::kCellW / 2, m_scroll->verticalScrollBar()->value(), FrameStrip::kCellW, 0);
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
        carryPaperLayers(d.root());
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
    if (m_playing) restartFromHere();   // keep going from here at the new speed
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
    if (m_playing) restartFromHere();
    refresh();
    emit settingsEdited();
}

// ------------------------------------------------------------------ sound
bool AnimationPanel::addSound(const SoundClip& clip) {
    bool added = false;
    edit("Add sound", [&] { added = m_s->doc->addSound(clip) >= 0; return added; });
    return added;
}
void AnimationPanel::moveSound(int id, int startFrame) {
    edit("Move sound", [&] { return m_s->doc->moveSound(id, startFrame); });
}
void AnimationPanel::removeSound(int id) {
    edit("Remove sound", [&] { return m_s->doc->removeSound(id); });
}
void AnimationPanel::setSoundVolume(int id, float volume) {
    edit("Sound volume", [&] { return m_s->doc->setSoundVolume(id, volume); });
}
void AnimationPanel::fitToSound(int id) {
    edit("Add frames for the sound", [&] {
        Document& d = *m_s->doc;
        int need = 0;
        for (const SoundClip& c : d.sounds()) if (c.id == id) need = std::min(kMaxFrames, c.startFrame + c.lengthInFrames(d.fps()));
        if (need <= d.frameCount()) return false;
        const int back = d.currentFrame();
        d.gotoFrame(d.frameCount() - 1);
        while (d.frameCount() < need && d.addFrame(false) >= 0) {}
        d.gotoFrame(back);
        return true;
    });
    emit frameSwitched();
}
void AnimationPanel::setSoundOn(bool on) {
    if (m_soundOn == on) return;
    m_soundOn = on;
    AppState::I().settings().setValue("anim/sound", on);
    if (m_playing) restartFromHere();
    refresh();
}
void AnimationPanel::showSoundMenu(int id, int frame, const QPoint& globalPos) {
    if (!m_s || !m_s->doc) return;
    const SoundClip* clip = nullptr;
    for (const SoundClip& c : m_s->doc->sounds()) if (c.id == id) clip = &c;
    QMenu m(this);
    if (!clip) {
        m.addAction("Add a sound starting here...", this, [this, frame] { emit addSoundRequested(frame); });
        m.exec(globalPos);
        return;
    }
    m.addAction(clip->name)->setEnabled(false);
    m.addSeparator();
    m.addAction("Start at the current frame", this, [this, id] { moveSound(id, m_s->doc->currentFrame()); });
    m.addAction("Start at the first frame", this, [this, id] { moveSound(id, 0); });
    QMenu* volume = m.addMenu("Volume");
    for (int percent : {25, 50, 75, 100, 150, 200}) {
        QAction* a = volume->addAction(QString("%1%").arg(percent), this, [this, id, percent] { setSoundVolume(id, percent / 100.f); });
        a->setCheckable(true);
        a->setChecked(std::abs(clip->volume - percent / 100.f) < 0.01f);
    }
    m.addAction("Add blank frames until this sound ends", this, [this, id] { fitToSound(id); })
        ->setEnabled(clip->startFrame + clip->lengthInFrames(m_s->doc->fps()) > m_s->doc->frameCount() && m_s->doc->frameCount() < kMaxFrames);
    m.addSeparator();
    m.addAction("Remove this sound", this, [this, id] { removeSound(id); });
    m.exec(globalPos);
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
    m_steps = 0;
    refresh();
    emit playbackChanged(true);
    startSound();
    m_clock.start();
    m_timer.start();
    tick();
}
void AnimationPanel::startSound() {
    m_sound.stop();
    if (!m_playing || !m_soundOn || !m_s || !m_s->doc || m_s->doc->sounds().empty()) return;
    const Document& d = *m_s->doc;
    m_sound.start(mixSounds(d.sounds(), d.frameCount(), d.fps()), soundSampleAt(m_startFrame, d.fps()), d.loopPlayback());
}
void AnimationPanel::restartFromHere() {
    m_startFrame = m_playFrame;
    m_lastIndexShown = -1;
    m_steps = 0;
    startSound();
    m_clock.restart();
}
void AnimationPanel::tick() {
    if (!m_playing || !m_s || !m_s->doc) return;
    const Document& d = *m_s->doc;
    const int n = d.frameCount();
    double secs = double(m_clock.nsecsElapsed()) / 1e9;
    if (m_sound.active()) {
        // Follow what is actually being heard, so picture and sound stay together. A sound device that stalls or
        // drifts away is ignored and the clock carries on.
        const double heard = m_sound.seconds();
        if ((heard > 0 || secs < 0.3) && std::abs(heard - secs) < 0.3) secs = heard;
    }
    m_steps = std::max(m_steps, static_cast<long long>(std::floor(secs * d.fps() + 0.001)));   // never step backwards
    const long long raw = m_startFrame + m_steps;
    int idx;
    if (d.loopPlayback()) idx = int(raw % n);
    else if (raw >= n) { m_playFrame = n - 1; pause(); return; }       // the last frame has had its full time
    else idx = int(raw);
    if (idx == m_lastIndexShown) return;
    m_lastIndexShown = idx;
    m_playFrame = idx;
    ++m_shown;
    m_frame->blockSignals(true); m_frame->setValue(idx + 1); m_frame->blockSignals(false);
    m_strip->setPlayhead(idx);
    m_scroll->ensureVisible(FrameStrip::kCellW * idx + FrameStrip::kCellW / 2, m_scroll->verticalScrollBar()->value(), FrameStrip::kCellW, 0);
    emit playbackImage(frameImage(idx));
}
void AnimationPanel::pause() {
    if (!m_playing) return;
    m_timer.stop();
    m_sound.stop();
    m_playing = false;
    m_strip->setPlayhead(-1);
    const double secs = double(m_clock.nsecsElapsed()) / 1e9;
    const long long wanted = m_steps;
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
