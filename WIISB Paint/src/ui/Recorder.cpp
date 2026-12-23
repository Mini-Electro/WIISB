#include "ui/Recorder.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImageReader>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QSlider>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>

namespace wp {
namespace {
constexpr int kMaxRecorded = 20000;

QString mapKey(const QString& projectPath) {
    const QString p = QDir::cleanPath(QFileInfo(projectPath).absoluteFilePath()).toLower();
    return "rec/project/" + QString::fromLatin1(QCryptographicHash::hash(p.toUtf8(), QCryptographicHash::Sha1).toHex());
}
QRect fitted(const QSize& s, const QRect& box) {
    const QSize f = s.scaled(box.size(), Qt::KeepAspectRatio);
    return QRect(box.x() + (box.width() - f.width()) / 2, box.y() + (box.height() - f.height()) / 2, f.width(), f.height());
}
QImage shrink(const QImage& img, int side) {
    if (img.isNull()) return img;
    // quick first step, smooth second: a full-size smooth scale of a large canvas is slow
    return img.scaled(side * 3, side * 3, Qt::KeepAspectRatio, Qt::FastTransformation)
              .scaled(side, side, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}
void caption(QPainter& p, int x, int y, const QString& text) {
    QFont f = p.font(); f.setPixelSize(12); f.setBold(true); p.setFont(f);
    p.setPen(QColor(140, 144, 160));
    p.drawText(QPoint(x, y), text);
    f.setBold(false); f.setPixelSize(14); p.setFont(f);
}
} // namespace

QString Recorder::rootDir() {
    const QString d = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/recordings";
    QDir().mkpath(d);
    return d;
}

QStringList Recorder::frames(const QString& dir) {
    QStringList out;
    if (dir.isEmpty()) return out;
    const QDir d(dir);
    for (const QString& n : d.entryList({"*.jpg"}, QDir::Files, QDir::Name)) out << d.filePath(n);
    return out;
}

QString Recorder::rememberedFor(const QString& projectPath) {
    const QString dir = AppState::I().settings().value(mapKey(projectPath)).toString();
    return !dir.isEmpty() && QDir(dir).exists() ? dir : QString();
}
void Recorder::remember(const QString& projectPath, const QString& dir) {
    if (!projectPath.isEmpty() && !dir.isEmpty()) AppState::I().settings().setValue(mapKey(projectPath), dir);
}

void Recorder::start(DocSession* s) {
    const QString dir = rootDir() + "/" + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss") + "-" + s->uid;
    if (!QDir().mkpath(dir)) return;
    s->recDir = dir;
    s->recCount = 0;
    s->recOn = true;
    s->recSignature.clear();
}

void Recorder::resume(DocSession* s, const QString& dir) {
    s->recDir = dir;
    const QStringList f = frames(dir);
    s->recCount = f.isEmpty() ? 0 : QFileInfo(f.last()).completeBaseName().toInt();
    s->recOn = true;
    s->recSignature.clear();
}

void Recorder::release(DocSession* s) {
    if (s->recDir.isEmpty() || s->recCount > 1) return;
    // one picture or none: nothing was made. Only ever a folder of our own, under the recordings root.
    if (QFileInfo(s->recDir).absolutePath() == QFileInfo(rootDir()).absoluteFilePath()) QDir(s->recDir).removeRecursively();
    s->recDir.clear();
}

QImage Recorder::cached(const QString& key, bool refresh, const std::function<QImage()>& make) {
    auto it = m_thumbs.find(key);
    if (it != m_thumbs.end() && !refresh) return *it;
    return m_thumbs[key] = make();
}

bool Recorder::capture(DocSession* s, const QImage& artwork, const QStringList& references) {
    if (!s || !s->doc || !s->recOn || s->recDir.isEmpty() || artwork.isNull() || s->recCount >= kMaxRecorded) return false;
    const Document& d = *s->doc;
    const QString sig = QString("%1/%2/%3/%4/%5/%6/%7")
        .arg(s->dirtyRevision).arg(d.currentFrame()).arg(d.frameCount()).arg(d.activeId())
        .arg(references.join('|'), s->bgReferencePath).arg(s->bgReferenceOpacity);
    if (sig == s->recSignature) return false;
    const QImage out = compose(s, artwork, references);
    const QString file = QString("%1/%2.jpg").arg(s->recDir).arg(s->recCount + 1, 6, 10, QChar('0'));
    if (!out.save(file, "JPG", 88)) return false;
    ++s->recCount;
    s->recSignature = sig;
    return true;
}

QImage Recorder::compose(DocSession* s, const QImage& artwork, const QStringList& references) {
    const Document& d = *s->doc;
    const bool anim = d.animated();
    QImage out(kRecordW, kRecordH, QImage::Format_RGB32);
    out.fill(QColor(22, 23, 29));
    QPainter p(&out);
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform | QPainter::TextAntialiasing);

    // header
    QFont f("Segoe UI"); f.setPixelSize(18); f.setBold(true); p.setFont(f);
    p.setPen(QColor(236, 237, 242));
    p.drawText(QRect(16, 8, 700, 32), Qt::AlignVCenter, p.fontMetrics().elidedText(s->title, Qt::ElideRight, 690));
    f.setBold(false); f.setPixelSize(14); p.setFont(f);
    p.setPen(QColor(150, 154, 170));
    p.drawText(QRect(560, 8, 384, 32), Qt::AlignVCenter | Qt::AlignRight,
               anim ? QString("Frame %1 of %2  |  %3 fps").arg(d.currentFrame() + 1).arg(d.frameCount()).arg(d.fps())
                    : QString("%1 x %2 px").arg(d.width()).arg(d.height()));

    // artwork, with the picture behind it drawn the way the canvas shows it
    const QRect stage(16, 48, 928, anim ? 528 : 656);
    const QRect at = fitted(QSize(d.width(), d.height()), stage);
    p.fillRect(at, Qt::white);
    p.save();
    p.setClipRect(at);
    const bool behind = !s->bgReferenceImg.isNull();
    const QRect refAt = behind ? fitted(s->bgReferenceImg.size(), at) : QRect();
    bool paper = false;   // an opaque bottom layer: the reference goes on top, multiplied, or it would be hidden
    for (const Layer& l : d.root()) {
        if (!l.visible) continue;
        paper = !l.isFolder && l.opacity >= 0.999f && pA(l.pixels.pixel(0, 0)) == 255 && pA(l.pixels.pixel(d.width() - 1, d.height() - 1)) == 255;
        break;
    }
    if (behind && !paper) { p.setOpacity(s->bgReferenceOpacity); p.drawImage(refAt, s->bgReferenceImg); p.setOpacity(1.0); }
    p.drawImage(at, artwork);
    if (behind && paper) { p.setCompositionMode(QPainter::CompositionMode_Multiply); p.setOpacity(s->bgReferenceOpacity); p.drawImage(refAt, s->bgReferenceImg); }
    p.restore();

    // layers, top first, keeping the active one in view
    caption(p, 964, 62, "LAYERS");
    const std::vector<LayerRow> rows = d.rows();
    constexpr int kRows = 8;
    int activeRow = 0;
    for (int i = 0; i < int(rows.size()); ++i) if (rows[i].id == d.activeId()) activeRow = i;
    const int first = std::clamp(activeRow - kRows / 2, 0, std::max(0, int(rows.size()) - kRows));
    for (int i = first; i < int(rows.size()) && i < first + kRows; ++i) {
        const Layer* l = d.find(rows[i].id);
        if (!l) continue;
        const bool active = l->id == d.activeId();
        const QRect row(960 + rows[i].depth * 12, 72 + (i - first) * 44, 304 - rows[i].depth * 12, 42);
        p.setPen(Qt::NoPen);
        p.setBrush(active ? QColor(58, 98, 190) : QColor(34, 36, 45));
        p.drawRoundedRect(row, 6, 6);
        const QRect box(row.x() + 4, row.y() + 3, 36, 36);
        p.fillRect(box, QColor(235, 235, 238));
        const int id = l->id;
        const QImage t = cached(QString("%1/L%2/%3").arg(s->uid).arg(id).arg(anim ? d.currentFrame() : 0), active,
                                [&] { return shrink(d.compositeSource(1, id), 36); });
        if (!t.isNull()) p.drawImage(fitted(t.size(), box), t);
        p.setPen(l->visible ? QColor(236, 237, 242) : QColor(120, 123, 138));
        const QString name = l->name + (l->visible ? "" : "  (hidden)");
        p.drawText(row.adjusted(48, 0, -6, 0), Qt::AlignVCenter, p.fontMetrics().elidedText(name, Qt::ElideRight, row.width() - 56));
    }

    // reference pictures
    caption(p, 964, 446, "REFERENCE PICTURES");
    QStringList refs = references;
    if (!s->bgReferencePath.isEmpty() && !refs.contains(s->bgReferencePath)) refs.prepend(s->bgReferencePath);
    if (refs.isEmpty()) { p.setPen(QColor(100, 103, 118)); p.drawText(964, 472, "None"); }
    for (int i = 0; i < refs.size() && i < 4; ++i) {
        const QRect box(960 + (i % 2) * 154, 456 + (i / 2) * 130, 150, 124);
        p.setPen(Qt::NoPen); p.setBrush(QColor(34, 36, 45)); p.drawRoundedRect(box, 6, 6);
        const QString path = refs[i];
        const QImage t = cached("R" + path, false, [&] {
            QImageReader r(path);
            r.setAutoTransform(true);
            const QSize sz = r.size();
            if (sz.isValid()) r.setScaledSize(sz.scaled(300, 250, Qt::KeepAspectRatio));
            return r.read();
        });
        if (!t.isNull()) p.drawImage(fitted(t.size(), box.adjusted(4, 4, -4, -4)), t);
        if (path == s->bgReferencePath) {
            p.setPen(QPen(QColor(90, 140, 255), 2)); p.setBrush(Qt::NoBrush); p.drawRoundedRect(box, 6, 6);
        }
    }

    // animation frames around the current one
    if (anim) {
        if (m_frameCounts.value(s->uid) != d.frameCount()) {     // frames added or removed: thumbnails have moved
            for (auto it = m_thumbs.begin(); it != m_thumbs.end();) it = it.key().startsWith(s->uid + "/F") ? m_thumbs.erase(it) : std::next(it);
            m_frameCounts[s->uid] = d.frameCount();
        }
        constexpr int kStrip = 9;
        const int start = std::clamp(d.currentFrame() - kStrip / 2, 0, std::max(0, d.frameCount() - kStrip));
        for (int i = start; i < d.frameCount() && i < start + kStrip; ++i) {
            const bool current = i == d.currentFrame();
            const QRect cell(16 + (i - start) * 104, 592, 96, 96);
            p.fillRect(cell, Qt::white);
            const QImage t = cached(QString("%1/F%2").arg(s->uid).arg(i), current, [&] { return shrink(d.compositeFrame(i), 96); });
            if (!t.isNull()) p.drawImage(fitted(t.size(), cell), t);
            p.setPen(QPen(current ? QColor(90, 140, 255) : QColor(60, 63, 76), current ? 4 : 1));
            p.setBrush(Qt::NoBrush);
            p.drawRect(cell);
            p.setPen(current ? QColor(236, 237, 242) : QColor(130, 134, 150));
            p.drawText(QRect(cell.x(), 692, cell.width(), 20), Qt::AlignCenter, QString::number(i + 1));
        }
    }
    p.end();
    return out;
}

RecordingDialog::RecordingDialog(const QStringList& frames, QWidget* parent) : QDialog(parent) {
    setWindowTitle("Recording");
    auto* v = new QVBoxLayout(this);
    auto* view = new QLabel;
    view->setFixedSize(kRecordW * 3 / 4, kRecordH * 3 / 4);
    view->setAlignment(Qt::AlignCenter);
    v->addWidget(view);
    auto* slider = new QSlider(Qt::Horizontal);
    slider->setRange(0, std::max(0, int(frames.size()) - 1));
    v->addWidget(slider);
    auto* h = new QHBoxLayout;
    auto* play = new QPushButton("Pause");
    auto* count = new QLabel;
    auto* save = new QPushButton("Save as video...");
    auto* close = new QPushButton("Close");
    h->addWidget(play);
    h->addWidget(count, 1);
    h->addWidget(save);
    h->addWidget(close);
    v->addLayout(h);
    auto show = [=, this](int i) {
        if (i < 0 || i >= frames.size()) return;
        view->setPixmap(QPixmap(frames[i]).scaled(view->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
        count->setText(QString("%1 of %2").arg(i + 1).arg(frames.size()));
    };
    auto* timer = new QTimer(this);
    timer->setInterval(100);
    connect(timer, &QTimer::timeout, this, [=] {
        if (slider->value() >= slider->maximum()) { timer->stop(); play->setText("Play"); return; }
        slider->setValue(slider->value() + 1);
    });
    connect(slider, &QSlider::valueChanged, this, show);
    connect(play, &QPushButton::clicked, this, [=] {
        if (timer->isActive()) { timer->stop(); play->setText("Play"); return; }
        if (slider->value() >= slider->maximum()) slider->setValue(0);
        timer->start(); play->setText("Pause");
    });
    connect(save, &QPushButton::clicked, this, [this] { m_export = true; accept(); });
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    show(0);
    timer->start();
}
} // namespace wp
