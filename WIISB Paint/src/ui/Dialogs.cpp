#include "Dialogs.h"
#include "core/AnimExport.h"
#include "core/ProjectIO.h"
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QImageReader>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <cmath>

namespace wp {
// =================================================================== New document
namespace {
struct Preset { const char* name; int w, h, dpi; };
const Preset kPresets[] = {
    {"Square sticker (2000 x 2000, 300 dpi)", 2000, 2000, 300},
    {"HD landscape (1920 x 1080, 72 dpi)", 1920, 1080, 72},
    {"Portrait (1600 x 2400, 300 dpi)", 1600, 2400, 300},
    {"A4 at 300 dpi (2480 x 3508)", 2480, 3508, 300},
    {"Large square (3000 x 3000, 300 dpi)", 3000, 3000, 300},
    {"Custom", 0, 0, 0},
};
}
NewDocumentDialog::NewDocumentDialog(QWidget* parent) : QDialog(parent) {
    setWindowTitle("New document");
    auto* lay = new QVBoxLayout(this);
    auto* form = new QFormLayout;
    m_preset = new QComboBox;
    for (const Preset& p : kPresets) m_preset->addItem(p.name);
    m_w = new QSpinBox; m_w->setRange(16, 16384); m_w->setSuffix(" px");
    m_h = new QSpinBox; m_h->setRange(16, 16384); m_h->setSuffix(" px");
    m_dpi = new QSpinBox; m_dpi->setRange(30, 1200);
    m_name = new QLineEdit;
    m_name->setPlaceholderText("Untitled");
    m_name->setToolTip("Shown on the tab. You choose the file name when you save.");
    m_animation = new QCheckBox("Animation (timeline with frames)");
    m_fps = new QSpinBox; m_fps->setRange(kMinFps, kMaxFps); m_fps->setValue(12); m_fps->setSuffix(" fps"); m_fps->setEnabled(false);
    m_fps->setToolTip("Frames per second. You can change it at any time in the timeline.");
    connect(m_animation, &QCheckBox::toggled, m_fps, &QWidget::setEnabled);
    m_transparent = new QCheckBox("Transparent background (no paper layer)");
    m_info = new QLabel;
    m_info->setObjectName("dim");
    m_info->setWordWrap(true);
    form->addRow("Project name", m_name);
    form->addRow("Preset", m_preset);
    form->addRow("Width", m_w);
    form->addRow("Height", m_h);
    form->addRow("Resolution (dpi)", m_dpi);
    form->addRow(m_transparent);
    form->addRow(m_animation, m_fps);
    form->addRow(m_info);
    lay->addLayout(form);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    lay->addWidget(bb);
    connect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto info = [this] {
        const double mp = double(m_w->value()) * m_h->value() / 1e6;
        const double in_w = m_w->value() / double(m_dpi->value()), in_h = m_h->value() / double(m_dpi->value());
        QString t = QString("%1 megapixels, %2 x %3 in at %4 dpi. ").arg(mp, 0, 'f', 1).arg(in_w, 0, 'f', 1).arg(in_h, 0, 'f', 1).arg(m_dpi->value());
        if (double(m_w->value()) * m_h->value() > double(kMaxPixels)) t += "Too large: the limit is 100 megapixels.";
        else if (mp > 30) t += "Large canvases use a lot of memory per layer and per undo step.";
        m_info->setText(t);
        QPushButton* ok = nullptr;
        for (auto* b : findChildren<QPushButton*>()) if (b->text().contains("OK")) ok = b;
        if (ok) ok->setEnabled(double(m_w->value()) * m_h->value() <= double(kMaxPixels));
    };
    connect(m_preset, QOverload<int>::of(&QComboBox::activated), this, [this, info](int i) { applyPreset(i); info(); });
    auto custom = [this, info] { if (!m_loading) m_preset->setCurrentIndex(int(std::size(kPresets)) - 1); info(); };
    connect(m_w, QOverload<int>::of(&QSpinBox::valueChanged), this, custom);
    connect(m_h, QOverload<int>::of(&QSpinBox::valueChanged), this, custom);
    connect(m_dpi, QOverload<int>::of(&QSpinBox::valueChanged), this, custom);
    applyPreset(0);
    info();
    m_transparent->setChecked(true);
}
void NewDocumentDialog::applyPreset(int i) {
    if (i < 0 || i >= int(std::size(kPresets)) || kPresets[i].w == 0) return;
    m_loading = true;
    m_w->setValue(kPresets[i].w);
    m_h->setValue(kPresets[i].h);
    m_dpi->setValue(kPresets[i].dpi);
    m_loading = false;
}
NewDocParams NewDocumentDialog::params() const {
    NewDocParams p;
    p.width = m_w->value(); p.height = m_h->value(); p.dpi = m_dpi->value();
    p.transparent = m_transparent->isChecked();
    p.name = m_name->text().trimmed();
    p.animation = m_animation->isChecked();
    p.fps = m_fps->value();
    return p;
}

// =================================================================== Animation export
AnimExportDialog::AnimExportDialog(const Document& doc, QWidget* parent) : QDialog(parent), m_doc(doc) {
    setWindowTitle("Export animation");
    auto* lay = new QVBoxLayout(this);
    auto* form = new QFormLayout;
    m_kind = new QComboBox;
    m_kind->addItem("Animated GIF");
    m_kind->addItem("PNG pictures (one file per frame)");
    m_kind->addItem("Video (MP4, keeps the sound)");
    m_matte = new QComboBox;
    m_matte->addItems({"Transparent", "White", "Black", "Mid grey"});
    m_matte->setToolTip("A GIF can only be fully transparent or fully solid at each pixel, so soft edges look jagged on transparent. "
                        "Pick a colour to get smooth edges against it.");
    m_loop = new QCheckBox("Play over and over");
    m_loop->setChecked(doc.loopPlayback());
    m_info = new QLabel;
    m_info->setWordWrap(true);
    m_info->setObjectName("dim");
    form->addRow("Format", m_kind);
    form->addRow("Background", m_matte);
    form->addRow(m_loop);
    form->addRow(m_info);
    lay->addLayout(form);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    lay->addWidget(bb);
    connect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_kind, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] { refresh(); });
    if (!doc.sounds().empty()) m_kind->setCurrentIndex(2);
    refresh();
}
void AnimExportDialog::refresh() {
    const bool gif = m_kind->currentIndex() == 0, video = m_kind->currentIndex() == 2;
    if (video && m_matte->currentIndex() == 0) m_matte->setCurrentIndex(1);   // a video can't be see-through
    m_matte->setEnabled(gif || video);
    m_loop->setEnabled(gif);
    QString t = QString("%1 frames at %2 fps (%3 s), %4 x %5 px. ").arg(m_doc.frameCount()).arg(m_doc.fps()).arg(m_doc.durationSeconds(), 0, 'f', 2).arg(m_doc.width()).arg(m_doc.height());
    if (gif) {
        t += "GIF uses 256 colours for the whole animation. ";
        if (m_doc.fps() > kGifMaxFps) t += QString("A GIF can't play faster than %1 fps, so it will play slower than you see in the editor. ").arg(kGifMaxFps);
        if (qint64(m_doc.width()) * m_doc.height() * m_doc.frameCount() > 300'000'000LL) t += "This is a lot of pixels; it may take a while and make a large file. ";
    } else if (video) t += "The background colour shows wherever nothing is drawn.";
    else t += "Files are named name_0001.png, name_0002.png ... and keep transparency.";
    if (!video && !m_doc.sounds().empty()) t += " The sound is only kept by Video.";
    m_info->setText(t);
}
AnimExportParams AnimExportDialog::params() const {
    AnimExportParams p;
    p.kind = m_kind->currentIndex() == 0 ? AnimKind::Gif : m_kind->currentIndex() == 2 ? AnimKind::Mp4 : AnimKind::PngSequence;
    switch (m_matte->currentIndex()) {
    case 1: p.matte = Qt::white; break;
    case 2: p.matte = Qt::black; break;
    case 3: p.matte = QColor(128, 128, 128); break;
    default: break;
    }
    p.loop = m_loop->isChecked();
    return p;
}

// =================================================================== Export
ExportDialog::ExportDialog(const Document& doc, QWidget* parent) : QDialog(parent), m_doc(doc) {
    setWindowTitle("Export image");
    auto* lay = new QVBoxLayout(this);
    auto* form = new QFormLayout;
    m_kind = new QComboBox;
    m_kind->addItem("PNG (keeps transparency)");
    m_kind->addItem("JPEG (flattened)");
    m_matte = new QComboBox;
    m_matte->addItems({"White", "Black", "Mid grey"});
    m_q = new QSpinBox;
    m_q->setRange(40, 100);
    m_q->setValue(92);
    m_prev = new QLabel;
    m_prev->setMinimumSize(280, 200);
    m_prev->setAlignment(Qt::AlignCenter);
    m_note = new QLabel;
    m_note->setObjectName("dim");
    m_note->setWordWrap(true);
    form->addRow("Format", m_kind);
    form->addRow("Matte (JPEG)", m_matte);
    form->addRow("JPEG quality", m_q);
    lay->addLayout(form);
    lay->addWidget(m_prev, 1);
    lay->addWidget(m_note);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    lay->addWidget(bb);
    connect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_kind, QOverload<int>::of(&QComboBox::activated), this, [this](int) { refreshPreview(); });
    connect(m_matte, QOverload<int>::of(&QComboBox::activated), this, [this](int) { refreshPreview(); });
    connect(m_q, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) { refreshPreview(); });
    refreshPreview();
}
ExportParams ExportDialog::params() const {
    ExportParams p;
    p.kind = m_kind->currentIndex() == 0 ? ExportKind::Png : ExportKind::Jpeg;
    p.matte = m_matte->currentIndex() == 0 ? QColor(Qt::white) : m_matte->currentIndex() == 1 ? QColor(Qt::black) : QColor(128, 128, 128);
    p.quality = m_q->value();
    return p;
}
void ExportDialog::refreshPreview() {
    const bool png = m_kind->currentIndex() == 0;
    m_matte->setEnabled(!png);
    m_q->setEnabled(!png);
    const ExportParams p = params();
    QImage preview;
    if (png) preview = compositeStraight(m_doc);
    else preview = previewJpeg(m_doc, p.matte, p.quality);
    QImage shown(280, 200, QImage::Format_ARGB32_Premultiplied);
    shown.fill(QColor(0x808080));
    QPainter qp(&shown);
    // checkerboard so transparency is visible in the PNG preview
    for (int y = 0; y < shown.height(); y += 10)
        for (int x = 0; x < shown.width(); x += 10) qp.fillRect(x, y, 10, 10, ((x / 10 + y / 10) & 1) ? QColor(0xcccccc) : QColor(0xeeeeee));
    const QImage sc = preview.scaled(shown.size(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
    qp.drawImage((shown.width() - sc.width()) / 2, (shown.height() - sc.height()) / 2, sc);
    m_prev->setPixmap(QPixmap::fromImage(shown));
    m_note->setText(png ? "PNG keeps the transparent background. The preview shows transparency as a checkerboard."
                        : "JPEG cannot store transparency: transparent areas are flattened onto the chosen matte.");
}

// =================================================================== Reference window
ReferenceWindow::ReferenceWindow(QWidget* parent) : QWidget(parent, Qt::Tool | Qt::WindowCloseButtonHint | Qt::WindowTitleHint) {
    setWindowTitle("Reference");
    resize(420, 340);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
}
bool ReferenceWindow::loadFile(const QString& path) {
    QImageReader r(path);
    r.setAutoTransform(true);
    const QImage img = r.read();
    if (img.isNull()) return false;
    setImage(img.convertToFormat(QImage::Format_ARGB32), QFileInfo(path).fileName());
    return true;
}
void ReferenceWindow::setImage(const QImage& img, const QString& title) {
    m_img = img;
    setWindowTitle("Reference - " + title);
    m_fitted = m_touched = false;
    update();
}
void ReferenceWindow::mouseDoubleClickEvent(QMouseEvent*) { m_fitted = m_touched = false; update(); }
void ReferenceWindow::resizeEvent(QResizeEvent*) { if (!m_touched) m_fitted = false; }
QTransform ReferenceWindow::xf() const {
    QTransform t;
    t.translate(width() / 2.0, height() / 2.0);
    t.scale(m_zoom, m_zoom);
    t.translate(-m_centre.x(), -m_centre.y());
    return t;
}
void ReferenceWindow::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), AppState::I().theme().canvasSurround);
    if (m_img.isNull()) {
        p.setPen(AppState::I().theme().textDim);
        p.drawText(rect(), Qt::AlignCenter, "No reference image");
        return;
    }
    if (!m_fitted) {
        m_zoom = std::min(width() / double(m_img.width()), height() / double(m_img.height())) * 0.95;
        m_centre = QPointF(m_img.width() / 2.0, m_img.height() / 2.0);
        m_fitted = true;
    }
    p.setRenderHint(QPainter::SmoothPixmapTransform, m_zoom < 1.5);
    p.setTransform(xf());
    p.drawImage(0, 0, m_img);
    p.resetTransform();
    p.setPen(AppState::I().theme().textDim);
    p.drawText(QRect(6, height() - 20, width() - 12, 16), Qt::AlignLeft | Qt::AlignVCenter,
               QString(isWindow() ? "%1%   |   drag: pan   wheel: zoom   Alt+click or I+click: sample colour   0: fit" : "%1%   Alt+click: pick colour").arg(int(m_zoom * 100)));
}
void ReferenceWindow::mousePressEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton && (e->modifiers() & Qt::AltModifier || m_eyedrop)) {
        const QPointF d = xf().inverted().map(e->position());
        if (d.x() >= 0 && d.y() >= 0 && d.x() < m_img.width() && d.y() < m_img.height()) {
            const QColor c = m_img.pixelColor(int(d.x()), int(d.y()));
            emit colourSampled(QColor(c.red(), c.green(), c.blue()));
        }
        return;
    }
    m_panning = true;
    m_last = e->position();
    setCursor(Qt::ClosedHandCursor);
}
void ReferenceWindow::mouseMoveEvent(QMouseEvent* e) {
    if (!m_panning) return;
    m_touched = true;
    m_centre -= (e->position() - m_last) / m_zoom;
    m_last = e->position();
    update();
}
void ReferenceWindow::mouseReleaseEvent(QMouseEvent*) { m_panning = false; setCursor(Qt::ArrowCursor); }
void ReferenceWindow::wheelEvent(QWheelEvent* e) {
    const QPointF before = xf().inverted().map(e->position());
    const double f = std::pow(1.0015, e->angleDelta().y());
    m_zoom = std::clamp(m_zoom * f, 0.02, 32.0);
    const QPointF after = xf().inverted().map(e->position());
    m_centre += before - after;
    m_touched = true;
    update();
    e->accept();
}
void ReferenceWindow::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_0) { m_fitted = m_touched = false; update(); }
    else if (e->key() == Qt::Key_I) m_eyedrop = !m_eyedrop;
    else QWidget::keyPressEvent(e);
}
} // namespace wp
