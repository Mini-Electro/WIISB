#include "ui/VideoImport.h"
#include <QApplication>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QImage>
#include <QPixmap>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <windows.h>

namespace wp {
qint64 videoMemoryBudget() {
    MEMORYSTATUSEX m{};
    m.dwLength = sizeof m;
    const qint64 most = qint64(2) << 30;
    return GlobalMemoryStatusEx(&m) ? std::min(most, qint64(m.ullTotalPhys / 4)) : most;
}

VideoImportPlan planVideoImport(const MediaInfo& info, const VideoImportParams& p, const Document* into) {
    VideoImportPlan plan;
    if (!info.video || info.width < 1 || info.height < 1) { plan.problem = "This file has no pictures."; return plan; }
    const bool keepsRate = into && into->animated() && !into->untouched();
    plan.fps = keepsRate ? into->fps() : std::clamp(p.fps, kMinFps, kMaxFps);

    const QSize video(info.width, info.height);
    if (into) {
        plan.canvas = QSize(into->width(), into->height());
        plan.picture = video.scaled(plan.canvas, Qt::KeepAspectRatio).expandedTo(QSize(1, 1));
    } else {
        plan.canvas = video;
        const int side = std::clamp(p.longSide, 16, 4096);
        if (std::max(video.width(), video.height()) > side) plan.canvas.scale(side, side, Qt::KeepAspectRatio);
        plan.canvas = plan.canvas.expandedTo(QSize(1, 1));
        plan.picture = plan.canvas;
    }

    const double end = p.end > 0 ? (info.seconds > 0 ? std::min(p.end, info.seconds) : p.end) : info.seconds;
    if (end - p.start <= 0) { plan.problem = "The end has to be after the start."; return plan; }
    plan.frames = int(std::clamp<long long>(std::llround((end - p.start) * plan.fps), 1, 10'000'000));

    const int x = (plan.canvas.width() - plan.picture.width()) / 2, y = (plan.canvas.height() - plan.picture.height()) / 2;
    const int across = ((x + plan.picture.width() - 1) >> kTileShift) - (x >> kTileShift) + 1;
    const int down = ((y + plan.picture.height() - 1) >> kTileShift) - (y >> kTileShift) + 1;
    plan.bytes = qint64(plan.frames) * across * down * qint64(kTileBytes);

    const int already = !into ? 0 : (into->animated() ? (into->untouched() ? 0 : into->frameCount()) : 1);
    if (already + plan.frames > kMaxFrames)
        plan.problem = QString("That is %1 frames and a project holds %2. Take a shorter part, or fewer frames per second.").arg(plan.frames).arg(kMaxFrames);
    else if (plan.bytes > videoMemoryBudget())
        plan.problem = QString("That needs about %1 GB of memory; the limit on this PC is %2 GB. Take a shorter part, fewer frames per second or a smaller size.")
                           .arg(plan.bytes / double(1 << 30), 0, 'f', 1).arg(videoMemoryBudget() / double(1 << 30), 0, 'f', 1);
    return plan;
}

VideoImportDialog::VideoImportDialog(const QString& path, const MediaInfo& info, const Document* current, QWidget* parent)
    : QDialog(parent), m_path(path), m_info(info), m_current(current) {
    setWindowTitle("Import video");
    auto* lay = new QVBoxLayout(this);
    m_preview = new QLabel;
    m_preview->setFixedSize(400, 225);
    m_preview->setAlignment(Qt::AlignCenter);
    lay->addWidget(m_preview, 0, Qt::AlignHCenter);
    m_about = new QLabel;
    m_about->setObjectName("dim");
    m_about->setWordWrap(true);
    QString about = QString("%1: %2 x %3").arg(QFileInfo(path).fileName()).arg(info.width).arg(info.height);
    if (info.seconds > 0) about += QString(", %1 s").arg(info.seconds, 0, 'f', 1);
    if (info.fps > 0) about += QString(", %1 fps").arg(info.fps, 0, 'f', info.fps == std::floor(info.fps) ? 0 : 2);
    about += info.audio ? ", with sound" : ", no sound";
    m_about->setText(about);
    lay->addWidget(m_about);

    auto* form = new QFormLayout;
    const double length = info.seconds > 0 ? info.seconds : 10.0;
    m_from = new QDoubleSpinBox;
    m_to = new QDoubleSpinBox;
    for (QDoubleSpinBox* s : {m_from, m_to}) { s->setDecimals(2); s->setRange(0, length); s->setSingleStep(0.5); s->setSuffix(" s"); }
    m_to->setValue(length);
    m_target = new QComboBox;
    m_target->addItem("A new animation");
    if (current) m_target->addItem("This project, after the current frame");
    if (current && current->animated() && !current->untouched()) m_target->setCurrentIndex(1);
    m_fps = new QSpinBox;
    m_fps->setRange(kMinFps, kMaxFps);
    m_fps->setSuffix(" fps");
    m_ownFps = info.fps > 0 ? std::clamp(int(std::lround(info.fps)), kMinFps, 12) : 12;
    m_fps->setValue(m_ownFps);
    m_size = new QComboBox;
    for (int side : {1920, 1280, 960, 640, 480}) m_size->addItem(QString("Longest side up to %1 px").arg(side), side);
    m_size->setCurrentIndex(1);
    m_sound = new QCheckBox("Bring its sound too");
    m_sound->setChecked(info.audio);
    m_sound->setEnabled(info.audio);
    form->addRow("From", m_from);
    form->addRow("To", m_to);
    form->addRow("Add to", m_target);
    form->addRow("Frames per second", m_fps);
    form->addRow("Size", m_size);
    form->addRow(m_sound);
    lay->addLayout(form);
    m_summary = new QLabel;
    m_summary->setWordWrap(true);
    m_summary->setMinimumHeight(48);
    lay->addWidget(m_summary);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    m_ok = bb->button(QDialogButtonBox::Ok);
    m_ok->setText("Import");
    lay->addWidget(bb);
    connect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);

    // a long video starts out trimmed to what fits
    if (info.seconds > 0) {
        const VideoImportPlan all = planVideoImport(m_info, params(), params().newProject ? nullptr : m_current);
        if (!all.problem.isEmpty() && all.frames > 0) {
            const qint64 perFrame = std::max<qint64>(1, all.bytes / all.frames);
            const int already = params().newProject || !m_current ? 0 : m_current->frameCount();
            const qint64 most = std::min<qint64>(kMaxFrames - already, videoMemoryBudget() / perFrame);
            m_to->setValue(std::max(1.0, std::floor(double(most) / all.fps * 10.0) / 10.0));
        }
    }

    m_previewTimer.setSingleShot(true);
    m_previewTimer.setInterval(250);
    connect(&m_previewTimer, &QTimer::timeout, this, [this] { showPreview(); });
    connect(m_from, &QDoubleSpinBox::valueChanged, this, [this] { m_previewTimer.start(); refresh(); });
    connect(m_to, &QDoubleSpinBox::valueChanged, this, [this] { refresh(); });
    connect(m_fps, &QSpinBox::valueChanged, this, [this](int v) { m_ownFps = v; refresh(); });
    connect(m_target, &QComboBox::currentIndexChanged, this, [this] { refresh(); });
    connect(m_size, &QComboBox::currentIndexChanged, this, [this] { refresh(); });
    refresh();
    showPreview();
}

VideoImportParams VideoImportDialog::params() const {
    VideoImportParams p;
    p.path = m_path;
    p.start = m_from->value();
    p.end = m_to->value();
    p.fps = m_fps->value();
    p.longSide = m_size->currentData().toInt();
    p.newProject = m_target->currentIndex() == 0;
    p.sound = m_sound->isChecked();
    return p;
}

void VideoImportDialog::refresh() {
    const bool fresh = m_target->currentIndex() == 0;
    const bool keepsRate = !fresh && m_current && m_current->animated() && !m_current->untouched();
    {
        const QSignalBlocker quiet(m_fps);
        m_fps->setValue(keepsRate ? m_current->fps() : m_ownFps);
    }
    m_fps->setEnabled(!keepsRate);
    m_fps->setToolTip(keepsRate ? "This project already plays at this speed, so the video is sampled to match." : "How many pictures to take from each second of video");
    m_size->setEnabled(fresh);
    const VideoImportPlan plan = planVideoImport(m_info, params(), fresh ? nullptr : m_current);
    if (!plan.problem.isEmpty()) m_summary->setText("<span style='color:#ff5d6c'>" + plan.problem + "</span>");
    else {
        QString t = QString("%1 frame%2 at %3 fps").arg(plan.frames).arg(plan.frames == 1 ? "" : "s").arg(plan.fps);
        t += fresh ? QString(", %1 x %2 px").arg(plan.canvas.width()).arg(plan.canvas.height())
                   : QString(", fitted to your %1 x %2 canvas").arg(plan.canvas.width()).arg(plan.canvas.height());
        t += QString(". About %1 MB of memory. The video goes on its own layer, with a layer above it to draw on.")
                 .arg(std::max<qint64>(1, plan.bytes >> 20));
        m_summary->setText(t);
    }
    m_ok->setEnabled(plan.problem.isEmpty());
}

void VideoImportDialog::showPreview() {
    QImage shot;
    QString problem;
    const double at = std::min(m_from->value(), std::max(0.0, m_info.seconds - 0.05));
    QApplication::setOverrideCursor(Qt::WaitCursor);
    readVideoFrames(m_path, at, 1, 1, [&](int, const QImage& img) { shot = img; return true; }, &problem);
    QApplication::restoreOverrideCursor();
    if (shot.isNull()) m_preview->setText(problem);
    else m_preview->setPixmap(QPixmap::fromImage(shot.scaled(m_preview->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation)));
}
} // namespace wp
