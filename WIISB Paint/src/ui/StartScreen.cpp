#include "ui/StartScreen.h"
#include "core/ProjectIO.h"
#include "ui/AppInfo.h"
#include "ui/AppState.h"
#include "ui/Icons.h"
#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QScreen>
#include <QThreadPool>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#ifdef _WIN32
#include <windows.h>
#endif

namespace wp {
namespace {
constexpr double kIntro = 0.46;     // seconds each element takes to arrive
constexpr double kLeave = 0.24;     // seconds the menu takes to get out of the way
constexpr int kMaxRecent = 8;

double clamp01(double v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
double easeOut(double t) { const double u = 1.0 - clamp01(t); return 1.0 - u * u * u; }
double easeInOut(double t) { t = clamp01(t); return t < 0.5 ? 4 * t * t * t : 1 - std::pow(-2 * t + 2, 3) / 2; }
QColor mix(const QColor& a, const QColor& b, double t) {
    return QColor::fromRgbF(float(a.redF() + (b.redF() - a.redF()) * t), float(a.greenF() + (b.greenF() - a.greenF()) * t),
                            float(a.blueF() + (b.blueF() - a.blueF()) * t), float(a.alphaF() + (b.alphaF() - a.alphaF()) * t));
}
QColor alpha(QColor c, double a) { c.setAlphaF(float(clamp01(a))); return c; }

// Windows > Accessibility > Visual effects > Animation effects. When it is off, the menu appears without movement.
bool systemAnimations() {
#ifdef _WIN32
    BOOL on = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0)) return on != FALSE;
#endif
    return true;
}
} // namespace

StartScreen::StartScreen(QWidget* parent) : QWidget(parent) {
    setObjectName("startScreen");
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_NoSystemBackground);
    m_animate = systemAnimations();
    m_timer.setTimerType(Qt::PreciseTimer);
    connect(&m_timer, &QTimer::timeout, this, [this] { tick(); });
    if (parent) parent->installEventFilter(this);
    hide();
}

double StartScreen::s() const { return AppState::I().uiScale(); }
double StartScreen::appear(double delay) const { return m_animate ? easeOut((m_t - delay) / kIntro) : 1.0; }

void StartScreen::showMenu(const QStringList& recentFiles, bool hasProject, bool showAtStartup) {
    m_recent.clear();
    for (const QString& p : recentFiles)
        if (m_recent.size() < kMaxRecent && QFileInfo::exists(p)) m_recent << p;
    m_hasProject = hasProject;
    m_showAtStartup = showAtStartup;
    m_active = true;
    m_leaving = false;
    m_hover = m_press = m_focus = -1;
    m_scroll = m_scrollTarget = 0;
    m_t = m_leaveT = 0;
    m_ambientDrawn = m_ambient - 1.0;
    m_snapshot = m_under = QPixmap();
    m_bg = QPixmap();
    ++m_generation;
    setAttribute(Qt::WA_TransparentForMouseEvents, false);
    setAttribute(Qt::WA_OpaquePaintEvent, true);      // the editor underneath is not repainted while we cover it
    if (parentWidget()) setGeometry(parentWidget()->rect());
    m_items.clear();
    relayout();
    show();
    raise();
    setFocus(Qt::OtherFocusReason);
    const double hz = screen() ? screen()->refreshRate() : 60.0;
    m_timer.setInterval(std::clamp(int(1000.0 / std::max(30.0, hz)), 6, 16));
    m_clock.start();
    m_timer.start();
    loadThumbnails();
}

void StartScreen::leave() {
    if (!m_active) return;
    m_active = false;
    m_hover = m_press = -1;
    unsetCursor();
    setAttribute(Qt::WA_TransparentForMouseEvents, true);   // the editor underneath is usable straight away
    if (!m_animate || !isVisible()) {
        m_timer.stop();
        hide();
        emit closed();
        return;
    }
    m_snapshot = grab();         // slide one picture of the menu away instead of redrawing every element
    m_under = QPixmap();
    m_leaveFrames = 0;
    m_leaving = true;
    m_leaveT = 0;
    m_clock.restart();
    m_timer.start();
}

// ------------------------------------------------------------------------------------------------ layout
void StartScreen::relayout() {
    const double k = s();
    const double W = width(), H = height();
    const double cw = std::max(320.0, std::min(1040 * k, W - 56 * k));
    const double x0 = std::floor((W - cw) / 2);
    const double gap = 12 * k;

    // keep loaded thumbnails and hover state across a resize
    std::vector<Item> old = std::move(m_items);
    m_items.clear();
    m_labels.clear();

    double y = 0;
    m_headerPos = QPointF(x0, y);
    y += 84 * k;

    auto section = [&](const QString& text, double delay) {
        m_labels.push_back({text, QPointF(x0, y), delay});
        y += 26 * k;
    };
    auto add = [&](Item it) { m_items.push_back(std::move(it)); };

    // ---- the four main actions
    section("START", 0.06);
    {
        struct A { Act act; const char* title; QString sub; const char* icon; };
        const A acts[] = {
            {Act::NewPicture, "New picture", "Choose a size", "plus"},
            {Act::NewAnimation, "New animation", "Draw frame by frame", "film"},
            {Act::Open, "Open", "A project or a picture", "folder"},
            {Act::Draw, m_hasProject ? "Back to my picture" : "Just draw", m_hasProject ? QString("Close this menu") : QString("Blank 2000 x 2000"), "brush"},
        };
        const double w = (cw - 3 * gap) / 4, h = 104 * k;
        for (int i = 0; i < 4; ++i) {
            Item it;
            it.act = acts[i].act;
            it.title = acts[i].title;
            it.sub = acts[i].sub;
            it.icon = acts[i].icon;
            it.r = QRectF(x0 + i * (w + gap), y, w, h);
            it.delay = 0.08 + i * 0.05;
            add(it);
        }
        y += h + 22 * k;
    }

    // ---- quick sizes
    section("QUICK SIZES", 0.22);
    {
        struct P { const char* title; const char* sub; int w, h, dpi; bool transparent, anim; int fps; };
        const P presets[] = {
            {"Sticker", "2000 x 2000", 2000, 2000, 300, true, false, 12},
            {"Wide", "1920 x 1080", 1920, 1080, 72, false, false, 12},
            {"Portrait", "1600 x 2400", 1600, 2400, 300, false, false, 12},
            {"A4 page", "2480 x 3508", 2480, 3508, 300, false, false, 12},
            {"Flip-book", "960 x 540, 12 fps", 960, 540, 96, false, true, 12},
        };
        const int n = int(std::size(presets));
        const double w = (cw - (n - 1) * gap) / n, h = 52 * k;
        for (int i = 0; i < n; ++i) {
            Item it;
            it.act = Act::Preset;
            it.title = presets[i].title;
            it.sub = presets[i].sub;
            it.preset.width = presets[i].w;
            it.preset.height = presets[i].h;
            it.preset.dpi = presets[i].dpi;
            it.preset.transparent = presets[i].transparent;
            it.preset.animation = presets[i].anim;
            it.preset.fps = presets[i].fps;
            it.r = QRectF(x0 + i * (w + gap), y, w, h);
            it.delay = 0.24 + i * 0.035;
            add(it);
        }
        y += h + 22 * k;
    }

    // ---- recent projects
    section("RECENT", 0.36);
    if (m_recent.isEmpty()) {
        m_labels.push_back({"Projects you save will show up here.", QPointF(x0, y + 4 * k), 0.4});
        y += 34 * k;
    } else {
        const int cols = std::clamp(int((cw + gap) / (190 * k + gap)), 1, 5);
        const double w = std::min(250 * k, (cw - (cols - 1) * gap) / cols), thumbH = 100 * k, h = thumbH + 44 * k;
        // one row, or two when there is room for it
        const bool twoRows = y + 2 * h + gap + 44 * k + 32 * k <= H;
        const int count = std::min<int>(m_recent.size(), cols * (twoRows ? 2 : 1));
        for (int i = 0; i < count; ++i) {
            const QFileInfo fi(m_recent[i]);
            Item it;
            it.act = Act::Recent;
            it.path = m_recent[i];
            it.title = fi.completeBaseName();
            const qint64 days = fi.lastModified().daysTo(QDateTime::currentDateTime());
            it.sub = days <= 0 ? "Today" : days == 1 ? "Yesterday" : fi.lastModified().toString("d MMM yyyy");
            it.r = QRectF(x0 + (i % cols) * (w + gap), y + (i / cols) * (h + gap), w, h);
            it.delay = 0.40 + i * 0.035;
            add(it);
        }
        const int rows = (count + cols - 1) / cols;
        y += rows * h + (rows - 1) * gap;
    }

    // ---- footer
    y += 18 * k;
    {
        Item it;
        it.act = Act::ShowAtStartup;
        it.title = "Show this menu when " WP_APP_NAME " starts";
        it.r = QRectF(x0, y, std::min(cw, 340 * k), 28 * k);
        it.delay = 0.5;
        add(it);
        y += 28 * k;
    }

    // centre vertically; scroll when the window is too short
    const double total = y, margin = 20 * k;
    const double top = std::max(margin, std::floor((H - total) / 2));
    for (auto& it : m_items) it.r.translate(0, top);
    for (auto& l : m_labels) l.pos.ry() += top;
    m_headerPos.ry() += top;
    m_maxScroll = std::max(0.0, total + 2 * margin - H);
    m_scrollTarget = std::clamp(m_scrollTarget, 0.0, m_maxScroll);
    m_scroll = std::clamp(m_scroll, 0.0, m_maxScroll);

    for (auto& it : m_items)
        for (auto& o : old)
            if (o.act == it.act && o.title == it.title && o.path == it.path) {
                it.hover = o.hover;
                it.thumb = o.thumb;
                it.thumbAt = o.thumbAt;
                it.thumbDone = o.thumbDone;
                break;
            }
    if (m_focus >= int(m_items.size())) m_focus = -1;
}

// Project thumbnails are read on a worker thread so a big file can never stall the animation.
void StartScreen::loadThumbnails() {
    const int gen = m_generation;
    QPointer<StartScreen> self(this);
    for (const Item& it : m_items) {
        if (it.act != Act::Recent || it.thumbDone) continue;
        const QString path = it.path;
        QThreadPool::globalInstance()->start([self, gen, path] {
            QImage img = readProjectThumbnail(path);
            if (!img.isNull()) img = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
            QMetaObject::invokeMethod(qApp, [self, gen, path, img] {
                if (!self || self->m_generation != gen) return;
                for (Item& t : self->m_items)
                    if (t.act == Act::Recent && t.path == path) {
                        t.thumb = img;
                        t.thumbDone = true;
                        t.thumbAt = self->m_t;
                    }
                self->update();
            }, Qt::QueuedConnection);
        });
    }
}

// ------------------------------------------------------------------------------------------------ animation
void StartScreen::tick() {
    const double dt = std::min(0.05, double(m_clock.nsecsElapsed()) / 1e9);    // a stall never makes things jump
    m_clock.restart();

    if (m_leaving) {
        if (m_under.isNull() && parentWidget()) {
            // One picture of the editor, taken now that it has laid itself out; each exit frame is then just two
            // copies instead of repainting the whole editor underneath.
            setVisible(false);
            m_under = parentWidget()->grab();
            setVisible(true);
            raise();
            m_clock.restart();
            update();
            return;
        }
        m_leaveT += dt;
        if (m_leaveT >= kLeave) {
            m_leaving = false;
            m_timer.stop();
            m_snapshot = m_under = QPixmap();
            hide();
            emit closed();
            return;
        }
        update();
        return;
    }

    // A window restored as maximised can change size without this menu hearing of it (seen on a real launch: the
    // status bar stuck out underneath), so follow it here as well as on resize events.
    if (parentWidget() && geometry() != parentWidget()->rect()) setGeometry(parentWidget()->rect());

    const bool introRunning = !introFinished();
    m_t += dt;
    const bool watching = window()->isActiveWindow() && !window()->isMinimized();
    if (m_animate && watching) m_ambient += dt;

    bool everything = introRunning;
    QRegion dirty;
    const double follow = m_animate ? 1.0 - std::exp(-dt * 16.0) : 1.0;       // same feel at 60 Hz and 144 Hz
    for (int i = 0; i < int(m_items.size()); ++i) {
        Item& it = m_items[size_t(i)];
        const float hot = (i == m_hover || i == m_focus) ? 1.f : 0.f;
        const float down = (i == m_press && i == m_hover) ? 1.f : 0.f;
        const float h0 = it.hover, p0 = it.press;
        it.hover += float((hot - it.hover) * follow);
        it.press += float((down - it.press) * std::min(1.0, follow * 1.8));
        if (std::abs(it.hover - hot) < 0.004f) it.hover = hot;
        if (std::abs(it.press - down) < 0.004f) it.press = down;
        if (it.hover != h0 || it.press != p0 || (it.thumbAt >= 0 && m_t - it.thumbAt < 0.4)) dirty += dirtyRect(it);
    }
    if (std::abs(m_scroll - m_scrollTarget) > 0.3) { m_scroll += (m_scrollTarget - m_scroll) * follow; everything = true; }
    else if (m_scroll != m_scrollTarget) { m_scroll = m_scrollTarget; everything = true; }

    // The background drifts slowly, so about 60 steps a second is plenty even on a faster screen. The limit sits
    // well under one 60 Hz tick, so ordinary timer jitter never drops a frame.
    if (m_animate && watching && m_ambient - m_ambientDrawn >= 1.0 / 85.0) {
        m_ambientDrawn = m_ambient;
        dirty += ribbonRegion();
    }
    if (everything) update();
    else if (!dirty.isEmpty()) update(dirty);
}

// The bands the three ribbons can ever touch (see paintRibbons): everything else on screen is still.
QRegion StartScreen::ribbonRegion() const {
    const double H = height(), pad = 12 * s();
    QRegion r;
    for (const auto& [y, amp] : {std::pair{0.83, 0.075}, std::pair{0.90, 0.055}, std::pair{0.17, 0.060}})
        r += QRect(0, int((y - amp) * H - pad), width(), int(2 * amp * H + 2 * pad));
    return r;
}
bool StartScreen::introFinished() const {
    if (!m_animate) return true;
    double last = 0;
    for (const Item& it : m_items) last = std::max(last, it.delay);
    return m_t >= last + kIntro;
}
bool StartScreen::thumbnailsLoaded() const {
    for (const Item& it : m_items) if (it.act == Act::Recent && !it.thumbDone) return false;
    return true;
}

// ------------------------------------------------------------------------------------------------ painting
void StartScreen::paintBackground(QPainter& p) {
    const qreal dpr = devicePixelRatioF();
    const QSize px = size() * dpr;
    if (m_bg.size() != px) {       // the still part is drawn once
        const Theme th = AppState::I().theme();
        m_bg = QPixmap(px);
        m_bg.setDevicePixelRatio(dpr);
        QPainter b(&m_bg);
        QLinearGradient g(0, 0, width() * 0.35, height());
        g.setColorAt(0, mix(th.workspace, th.panel, th.dark ? 0.9 : 0.6));
        g.setColorAt(1, th.workspace);
        b.fillRect(rect(), g);
        auto glow = [&](QPointF c, double r, const QColor& col, double a) {
            QRadialGradient rg(c, r);
            rg.setColorAt(0, alpha(col, a));
            rg.setColorAt(1, alpha(col, 0));
            b.fillRect(QRectF(c.x() - r, c.y() - r, 2 * r, 2 * r), rg);
        };
        const double m = std::max(width(), height());
        glow(QPointF(width() * 0.10, height() * 0.06), m * 0.38, th.accent, th.dark ? 0.13 : 0.16);
        glow(QPointF(width() * 0.96, height() * 0.92), m * 0.42, QColor(0x5a7cff), th.dark ? 0.10 : 0.12);
        glow(QPointF(width() * 0.88, height() * 0.10), m * 0.26, QColor(0xf08a24), th.dark ? 0.07 : 0.10);
    }
    p.drawPixmap(0, 0, m_bg);
}

// Three brush ribbons that paint themselves across the background, lift off and start again.
void StartScreen::paintRibbons(QPainter& p) {
    struct Ribbon { QRgb colour; double y, amp, freq, phase, period, offset, width; };
    static const Ribbon ribbons[] = {
        {0x5ee0b4, 0.83, 0.075, 1.35, 0.4, 7.5, 0.0, 17},
        {0xf08a24, 0.90, 0.055, 1.90, 2.3, 9.0, 3.1, 11},
        {0x6d8bff, 0.17, 0.060, 1.10, 4.1, 11.0, 6.4, 13},
    };
    const double k = s(), W = width(), H = height();
    p.setPen(Qt::NoPen);
    for (const Ribbon& r : ribbons) {
        double head = 1.0, tail = 0.0;
        if (m_animate) {
            const double u = std::fmod(m_ambient + r.offset + r.period * 0.3, r.period) / r.period;
            head = easeInOut(u / 0.55);
            tail = easeInOut((u - 0.45) / 0.55);
        }
        if (head - tail < 0.01) continue;
        const int N = 90;
        QPointF top[N + 1], bottom[N + 1];
        for (int i = 0; i <= N; ++i) {
            const double v = tail + (head - tail) * i / N;
            const double a = v * r.freq * 6.283185 + r.phase;
            const QPointF c(-0.05 * W + v * 1.1 * W, r.y * H + std::sin(a) * r.amp * H);
            const double dy = std::cos(a) * r.amp * H * r.freq * 6.283185, dx = 1.1 * W, len = std::hypot(dx, dy);
            const double half = 0.5 * r.width * k * std::pow(std::sin(3.14159265 * (double(i) / N)), 0.7) * (0.75 + 0.25 * std::sin(a * 2.0));
            const QPointF n(-dy / len * half, dx / len * half);
            top[i] = c + n;
            bottom[N - i] = c - n;
        }
        QPainterPath path(top[0]);
        for (int i = 1; i <= N; ++i) path.lineTo(top[i]);
        for (int i = 0; i <= N; ++i) path.lineTo(bottom[i]);
        path.closeSubpath();
        p.setBrush(alpha(QColor::fromRgb(r.colour), AppState::I().theme().dark ? 0.17 : 0.24));
        p.drawPath(path);
    }
}

void StartScreen::paintHeader(QPainter& p) {
    const Theme th = AppState::I().theme();
    const double k = s();
    const double a = appear(0.0);
    const double x = m_headerPos.x(), y = m_headerPos.y() + (1 - a) * 14 * k;
    p.save();
    p.setOpacity(a);
    const int logo = int(56 * k);
    const qreal dpr = devicePixelRatioF();
    if (m_logo.width() != int(logo * dpr)) { m_logo = appIconPixmap(int(logo * dpr)); m_logo.setDevicePixelRatio(dpr); }
    const double grow = 0.82 + 0.18 * a;
    p.drawPixmap(QRectF(x + logo * (1 - grow) / 2, y + logo * (1 - grow) / 2, logo * grow, logo * grow), m_logo, QRectF(QPointF(0, 0), QSizeF(m_logo.size())));

    QFont f = font();
    f.setPixelSize(int(32 * k));
    f.setWeight(QFont::DemiBold);
    p.setFont(f);
    p.setPen(th.text);
    const double tx = x + logo + 16 * k;
    p.drawText(QPointF(tx, y + 30 * k), WP_APP_NAME);
    const double titleW = QFontMetricsF(f).horizontalAdvance(WP_APP_NAME);
    f.setPixelSize(int(13 * k));
    f.setWeight(QFont::Normal);
    p.setFont(f);
    p.setPen(th.textDim);
    p.drawText(QPointF(tx, y + 68 * k - 14 * k), QString("Offline drawing and animation  -  version %1").arg(WP_APP_VERSION));

    // a single brush stroke draws itself under the name
    const double u = m_animate ? easeInOut((m_t - 0.18) / 0.75) : 1.0;
    if (u > 0.001) {
        const int N = 60;
        QPainterPath top;
        QVector<QPointF> lower;
        for (int i = 0; i <= N; ++i) {
            const double v = u * i / N;
            const QPointF c(tx + v * titleW, y + 38 * k + std::sin(v * 3.6 + 0.3) * 2.2 * k);
            const double half = 1.9 * k * std::pow(std::sin(3.14159265 * std::min(0.999, 0.04 + 0.96 * (double(i) / N))), 0.6);
            if (i == 0) top.moveTo(c + QPointF(0, -half)); else top.lineTo(c + QPointF(0, -half));
            lower.prepend(c + QPointF(0, half));
        }
        for (const QPointF& q : lower) top.lineTo(q);
        top.closeSubpath();
        p.setPen(Qt::NoPen);
        p.setBrush(th.accent);
        p.drawPath(top);
    }
    p.restore();
}

QRect StartScreen::dirtyRect(const Item& it) const {
    const double k = s();
    return it.r.adjusted(-12 * k, -14 * k, 12 * k, 30 * k).translated(0, -m_scroll).toAlignedRect();
}

void StartScreen::paintItem(QPainter& p, int i) {
    Item& it = m_items[size_t(i)];
    const double k = s();
    const double a = appear(it.delay);
    if (a <= 0.001) return;
    const double fade = it.thumbAt < 0 ? 0.0 : m_animate ? easeOut((m_t - it.thumbAt) / 0.35) : 1.0;
    const bool checked = it.act == Act::ShowAtStartup && m_showAtStartup;
    const quint64 key = 1ull | (quint64(it.hover * 255) << 1) | (quint64(it.press * 255) << 9) | (quint64(fade * 255) << 17) |
                        (quint64(i == m_focus) << 25) | (quint64(checked) << 26) | (quint64(it.thumbDone) << 27);
    const qreal dpr = devicePixelRatioF();
    const QRectF outer = it.r.adjusted(-10 * k, -10 * k, 10 * k, 18 * k);
    const QPointF origin(std::floor(outer.x() * dpr) / dpr, std::floor(outer.y() * dpr) / dpr);   // whole device pixels: stays sharp
    const QSize size(int(std::ceil((outer.right() - origin.x()) * dpr)), int(std::ceil((outer.bottom() - origin.y()) * dpr)));
    if (it.cacheKey != key || it.cache.size() != size) {
        it.cache = QPixmap(size);
        it.cache.setDevicePixelRatio(dpr);
        it.cache.fill(Qt::transparent);
        QPainter c(&it.cache);
        c.setRenderHint(QPainter::Antialiasing, true);
        c.setRenderHint(QPainter::TextAntialiasing, true);
        c.setFont(font());
        c.translate(-origin);
        drawCard(c, it, i);
        it.cacheKey = key;
    }
    p.save();
    p.setOpacity(a);
    const double lift = it.act == Act::ShowAtStartup ? 0.0 : (-4.0 * it.hover + 3.0 * it.press) * k;
    p.translate(0, (1 - a) * 22 * k + lift);
    if (it.press > 0.001f) {
        const QPointF mid = it.r.center();
        const double scale = 1.0 - 0.025 * it.press;
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.translate(mid);
        p.scale(scale, scale);
        p.translate(-mid);
    }
    p.drawPixmap(origin, it.cache);
    p.restore();
}

void StartScreen::drawCard(QPainter& p, const Item& it, int i) {
    const Theme th = AppState::I().theme();
    const double k = s();
    const double h = it.hover;
    QFont f = font();

    if (it.act == Act::ShowAtStartup) {
        const QRectF box(it.r.left() + 1, it.r.center().y() - 8 * k, 16 * k, 16 * k);
        p.setPen(QPen(mix(th.border, th.accent, h), 1.4));
        p.setBrush(m_showAtStartup ? th.accent : mix(th.workspace, th.panelAlt, h));
        p.drawRoundedRect(box, 4 * k, 4 * k);
        if (m_showAtStartup) {
            p.setPen(QPen(th.accentText, 2.0 * k, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPolyline(QPolygonF({box.topLeft() + QPointF(3.5 * k, 8 * k), box.topLeft() + QPointF(6.8 * k, 11.3 * k), box.topLeft() + QPointF(12.5 * k, 5 * k)}));
        }
        f.setPixelSize(int(12.5 * k));
        p.setFont(f);
        p.setPen(mix(th.textDim, th.text, h));
        p.drawText(QRectF(box.right() + 10 * k, it.r.top(), it.r.width() - box.width() - 10 * k, it.r.height()), Qt::AlignVCenter | Qt::AlignLeft, it.title);
        return;
    }

    // card: soft shadow that deepens on hover, then the panel with an accent edge
    const double radius = 10 * k;
    p.setPen(Qt::NoPen);
    for (int layer = 3; layer >= 1; --layer) {
        p.setBrush(QColor(0, 0, 0, int((th.dark ? 20 : 9) * (0.6 + h))));
        p.drawRoundedRect(it.r.adjusted(-layer * 1.4 * k, -layer * 0.4 * k, layer * 1.4 * k, (layer * 2.2 + 3 * h) * k), radius + layer, radius + layer);
    }
    p.setBrush(mix(th.panel, th.panelAlt, 0.35 + 0.65 * h));
    p.setPen(QPen(mix(th.border, th.accent, h), 1.0 + 0.6 * h));
    p.drawRoundedRect(it.r, radius, radius);
    if (i == m_focus) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(alpha(th.accent, 0.75), 2.0 * k));
        p.drawRoundedRect(it.r.adjusted(-3.5 * k, -3.5 * k, 3.5 * k, 3.5 * k), radius + 3 * k, radius + 3 * k);
    }

    if (it.act == Act::Preset) {
        // a little page in the preset's real proportions
        const double box = 26 * k, aspect = double(it.preset.width) / it.preset.height;
        const QSizeF sz = aspect >= 1 ? QSizeF(box, box / aspect) : QSizeF(box * aspect, box);
        const QRectF page(it.r.left() + 12 * k + (box - sz.width()) / 2, it.r.center().y() - sz.height() / 2, sz.width(), sz.height());
        p.setPen(QPen(mix(th.textDim, th.accent, h), 1.4));
        p.setBrush(alpha(th.accent, 0.06 + 0.16 * h));
        p.drawRoundedRect(page, 2.5 * k, 2.5 * k);
        const double tx = it.r.left() + 12 * k + box + 10 * k, tw = it.r.right() - tx - 6 * k;
        f.setPixelSize(int(13 * k));
        f.setWeight(QFont::DemiBold);
        p.setFont(f);
        p.setPen(th.text);
        p.drawText(QRectF(tx, it.r.top() + 9 * k, tw, 18 * k), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(f).elidedText(it.title, Qt::ElideRight, int(tw)));
        f.setPixelSize(int(11 * k));
        f.setWeight(QFont::Normal);
        p.setFont(f);
        p.setPen(th.textDim);
        p.drawText(QRectF(tx, it.r.top() + 27 * k, tw, 16 * k), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(f).elidedText(it.sub, Qt::ElideRight, int(tw)));
    } else if (it.act == Act::Recent) {
        const QRectF area(it.r.left() + 7 * k, it.r.top() + 7 * k, it.r.width() - 14 * k, 100 * k - 7 * k);
        QPainterPath clip;
        clip.addRoundedRect(area, 6 * k, 6 * k);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(th.dark ? 0x303338 : 0xd6d4cf));
        p.drawPath(clip);
        if (!it.thumb.isNull()) {
            const double fade = m_animate ? easeOut((m_t - it.thumbAt) / 0.35) : 1.0;
            const QSizeF sz = QSizeF(it.thumb.size()).scaled(area.size() - QSizeF(8 * k, 8 * k), Qt::KeepAspectRatio) * (1.0 + 0.04 * h);
            const QRectF dst(area.center() - QPointF(sz.width() / 2, sz.height() / 2), sz);
            p.save();
            p.setClipPath(clip, Qt::IntersectClip);
            p.setOpacity(fade);
            const double cell = 7 * k;       // checkerboard so transparent pictures read correctly
            const QRectF bg = dst.intersected(area);
            p.fillRect(bg, QColor(255, 255, 255));
            for (int row = 0; row * cell < bg.height(); ++row)
                for (int col = row % 2; col * cell < bg.width(); col += 2)
                    p.fillRect(QRectF(bg.left() + col * cell, bg.top() + row * cell, cell, cell).intersected(bg), QColor(214, 214, 214));
            p.setRenderHint(QPainter::SmoothPixmapTransform, true);
            p.drawImage(dst, it.thumb);
            p.restore();
        } else if (it.thumbDone) {
            f.setPixelSize(int(11 * k));
            p.setFont(f);
            p.setPen(th.textDim);
            p.drawText(area, Qt::AlignCenter, "No preview");
        }
        const double tw = it.r.width() - 20 * k;
        f.setPixelSize(int(12.5 * k));
        f.setWeight(QFont::DemiBold);
        p.setFont(f);
        p.setPen(th.text);
        p.drawText(QRectF(it.r.left() + 10 * k, it.r.top() + 104 * k, tw, 18 * k), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(f).elidedText(it.title, Qt::ElideRight, int(tw)));
        f.setPixelSize(int(11 * k));
        f.setWeight(QFont::Normal);
        p.setFont(f);
        p.setPen(th.textDim);
        p.drawText(QRectF(it.r.left() + 10 * k, it.r.top() + 122 * k, tw, 16 * k), Qt::AlignLeft | Qt::AlignVCenter, it.sub);
    } else {                                    // main action
        const double badge = 36 * k;
        const QRectF b(it.r.left() + 14 * k, it.r.top() + 14 * k, badge, badge);
        p.setPen(Qt::NoPen);
        p.setBrush(mix(alpha(th.accent, 0.16), th.accent, h));
        p.drawRoundedRect(b, 9 * k, 9 * k);
        const double is = 21 * k * (1.0 + 0.12 * h);
        const QColor ic = mix(th.accent, th.accentText, h);
        makeIcon(it.icon, ic, ic).paint(&p, QRectF(b.center() - QPointF(is / 2, is / 2), QSizeF(is, is)).toRect());
        const double tw = it.r.width() - 24 * k;
        f.setPixelSize(int(14.5 * k));
        f.setWeight(QFont::DemiBold);
        p.setFont(f);
        p.setPen(th.text);
        p.drawText(QRectF(it.r.left() + 14 * k, it.r.top() + 57 * k, tw, 20 * k), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(f).elidedText(it.title, Qt::ElideRight, int(tw)));
        f.setPixelSize(int(11.5 * k));
        f.setWeight(QFont::Normal);
        p.setFont(f);
        p.setPen(th.textDim);
        p.drawText(QRectF(it.r.left() + 14 * k, it.r.top() + 77 * k, tw, 17 * k), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(f).elidedText(it.sub, Qt::ElideRight, int(tw)));
    }
}

void StartScreen::paintEvent(QPaintEvent*) {
    QPainter p(this);
    if (m_leaving) {
        const double u = easeInOut(m_leaveT / kLeave);
        const int up = int(std::round(u * height()));
        if (!m_under.isNull()) p.drawPixmap(0, 0, m_under);
        p.drawPixmap(0, -up, m_snapshot);                    // the menu lifts away like a curtain
        p.fillRect(QRect(0, height() - up, width(), std::max(1, int(3 * s()))), AppState::I().theme().accent);
        ++m_leaveFrames;
        return;
    }
    QElapsedTimer cost;
    cost.start();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    paintBackground(p);
    paintRibbons(p);
    p.translate(0, -m_scroll);
    paintHeader(p);
    const Theme th = AppState::I().theme();
    const double k = s();
    for (const Label& l : m_labels) {
        const double a = appear(l.delay);
        const bool heading = l.text == l.text.toUpper();
        QFont f = font();
        f.setPixelSize(int((heading ? 11.0 : 12.5) * k));
        f.setWeight(heading ? QFont::Bold : QFont::Normal);
        if (heading) f.setLetterSpacing(QFont::AbsoluteSpacing, 1.4 * k);
        p.setFont(f);
        p.setOpacity(a);
        p.setPen(th.textDim);
        p.drawText(l.pos + QPointF(1, 12 * k + (1 - a) * 12 * k), l.text);
    }
    p.setOpacity(1.0);
    // the card under the pointer is drawn last so its shadow sits over its neighbours
    for (int i = 0; i < int(m_items.size()); ++i) if (i != m_hover) paintItem(p, i);
    if (m_hover >= 0 && m_hover < int(m_items.size())) paintItem(p, m_hover);

    const double ms = double(cost.nsecsElapsed()) / 1e6;
    m_paintTotalMs += ms;
    m_paintWorstMs = std::max(m_paintWorstMs, ms);
    ++m_paintCount;
}

// ------------------------------------------------------------------------------------------------ input
int StartScreen::hitTest(const QPointF& pos) const {
    const QPointF p = pos + QPointF(0, m_scroll);
    for (int i = 0; i < int(m_items.size()); ++i)
        if (m_items[size_t(i)].r.contains(p) && appear(m_items[size_t(i)].delay) > 0.25) return i;
    return -1;
}
void StartScreen::mouseMoveEvent(QMouseEvent* e) {
    if (!m_active) return;
    const int i = hitTest(e->position());
    if (i != m_hover) {
        m_hover = i;
        if (i >= 0) { m_focus = -1; setCursor(Qt::PointingHandCursor); }
        else unsetCursor();
        const bool recent = i >= 0 && m_items[size_t(i)].act == Act::Recent;
        setToolTip(recent ? QDir::toNativeSeparators(m_items[size_t(i)].path) : QString());
        update();
    }
}
void StartScreen::mousePressEvent(QMouseEvent* e) {
    if (!m_active || e->button() != Qt::LeftButton) return;
    mouseMoveEvent(e);              // a pen tap may arrive without any hover first
    m_press = hitTest(e->position());
}
void StartScreen::mouseReleaseEvent(QMouseEvent* e) {
    if (!m_active || e->button() != Qt::LeftButton) return;
    const int pressed = m_press, over = hitTest(e->position());
    m_press = -1;
    if (pressed >= 0 && pressed == over) activate(over);
}
void StartScreen::leaveEvent(QEvent*) {
    m_hover = -1;
    unsetCursor();
}
void StartScreen::wheelEvent(QWheelEvent* e) {
    m_scrollTarget = std::clamp(m_scrollTarget - e->angleDelta().y() * 0.6, 0.0, m_maxScroll);
    e->accept();
}

void StartScreen::setFocusItem(int i) {
    const int n = int(m_items.size());
    if (!n) return;
    m_focus = ((i % n) + n) % n;
    m_hover = -1;
    const QRectF r = m_items[size_t(m_focus)].r;
    if (r.top() - m_scrollTarget < 0) m_scrollTarget = std::max(0.0, r.top() - 20 * s());
    else if (r.bottom() - m_scrollTarget > height()) m_scrollTarget = std::min(m_maxScroll, r.bottom() - height() + 20 * s());
    update();
}
bool StartScreen::focusNextPrevChild(bool next) {
    setFocusItem(m_focus < 0 ? (next ? 0 : -1) : m_focus + (next ? 1 : -1));
    return true;
}
void StartScreen::keyPressEvent(QKeyEvent* e) {
    if (!m_active) return;
    const bool ctrl = e->modifiers() & Qt::ControlModifier;
    switch (e->key()) {
    case Qt::Key_Escape: emit drawRequested(); return;
    case Qt::Key_Return: case Qt::Key_Enter: case Qt::Key_Space:
        if (!e->isAutoRepeat()) { if (m_focus >= 0) activate(m_focus); else if (e->key() != Qt::Key_Space) emit drawRequested(); }
        return;
    case Qt::Key_Right: case Qt::Key_Down: focusNextPrevChild(true); return;
    case Qt::Key_Left: case Qt::Key_Up: focusNextPrevChild(false); return;
    case Qt::Key_N: if (ctrl) { emit newPictureRequested(); return; } break;
    case Qt::Key_O: if (ctrl) { emit openRequested(); return; } break;
    case Qt::Key_Q: if (ctrl) { window()->close(); return; } break;
    default: break;
    }
    e->accept();    // nothing typed here reaches the drawing shortcuts
}

void StartScreen::activate(int i) {
    if (!m_active || i < 0 || i >= int(m_items.size())) return;
    const Item it = m_items[size_t(i)];    // a copy: the action may rebuild the list
    switch (it.act) {
    case Act::NewPicture: emit newPictureRequested(); break;
    case Act::NewAnimation: emit newAnimationRequested(); break;
    case Act::Open: emit openRequested(); break;
    case Act::Draw: emit drawRequested(); break;
    case Act::Preset: emit presetRequested(it.preset); break;
    case Act::Recent: emit recentRequested(it.path); break;
    case Act::ShowAtStartup:
        m_showAtStartup = !m_showAtStartup;
        emit showAtStartupChanged(m_showAtStartup);
        update();
        break;
    }
}

void StartScreen::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    if (m_active) { relayout(); loadThumbnails(); }
}
bool StartScreen::eventFilter(QObject* o, QEvent* e) {
    if (o == parentWidget() && e->type() == QEvent::Resize && isVisible()) setGeometry(parentWidget()->rect());
    return QWidget::eventFilter(o, e);
}

// ------------------------------------------------------------------------------------------------ automation
int StartScreen::indexOf(Act a, int n) const {
    for (int i = 0; i < int(m_items.size()); ++i)
        if (m_items[size_t(i)].act == a && n-- == 0) return i;
    return -1;
}
QRect StartScreen::itemRect(int i) const {
    return i >= 0 && i < int(m_items.size()) ? m_items[size_t(i)].r.translated(0, -m_scroll).toRect() : QRect();
}
QString StartScreen::itemTitle(int i) const { return i >= 0 && i < int(m_items.size()) ? m_items[size_t(i)].title : QString(); }
float StartScreen::hoverAmount(int i) const { return i >= 0 && i < int(m_items.size()) ? m_items[size_t(i)].hover : 0.f; }
} // namespace wp
