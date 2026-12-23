#include "ReferencePanel.h"
#include "ui/Dialogs.h"
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImageReader>
#include <QLabel>
#include <QListWidget>
#include <QMimeData>
#include <QPainter>
#include <QSlider>
#include <QStandardPaths>
#include <QToolButton>
#include <QVBoxLayout>

namespace wp {
namespace {
constexpr int kThumb = 52;
constexpr int kMaxSide = 4096;      // plenty to look at or trace; keeps a phone photo from taking 200 MB

QImage readImage(const QString& path, int maxSide) {
    QImageReader r(path);
    r.setAutoTransform(true);
    const QSize full = r.size();
    if (full.isValid() && std::max(full.width(), full.height()) > maxSide) r.setScaledSize(full.scaled(maxSide, maxSide, Qt::KeepAspectRatio).expandedTo(QSize(1, 1)));
    QImage img = r.read();
    if (img.isNull()) return img;
    if (std::max(img.width(), img.height()) > maxSide) img = img.scaled(maxSide, maxSide, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}
QString pastedDir() { return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/references"; }
QString projectKey(const QString& projectPath) {
    const QByteArray id = QDir::cleanPath(projectPath).toLower().toUtf8();
    return "refs/project/" + QString::fromLatin1(QCryptographicHash::hash(id, QCryptographicHash::Sha1).toHex());
}
QStringList imagePatterns() {
    QStringList out;
    for (const QByteArray& f : QImageReader::supportedImageFormats()) out << "*." + QString::fromLatin1(f);
    return out;
}
} // namespace

ReferencePanel::ReferencePanel(QWidget* parent) : QWidget(parent) {
    setAcceptDrops(true);
    auto* l = new QVBoxLayout(this);
    l->setContentsMargins(6, 6, 6, 6);
    l->setSpacing(6);

    auto* bar = new QHBoxLayout;
    bar->setSpacing(4);
    auto button = [&](const QString& text, const QString& tip) {
        auto* b = new QToolButton;
        b->setObjectName("chip");
        b->setText(text);
        b->setToolTip(tip);
        b->setFocusPolicy(Qt::NoFocus);
        bar->addWidget(b);
        return b;
    };
    connect(button("Add...", "Add pictures from your PC. You can also drop them here."), &QToolButton::clicked, this, [this] { chooseImages(); });
    connect(button("Paste", "Add the picture that is on the clipboard"), &QToolButton::clicked, this, [this] {
        if (!pasteImage()) m_note->setText("There is no picture on the clipboard.");
    });
    bar->addStretch(1);
    m_popOut = button("Pop out", "Open this picture in its own floating window");
    m_remove = button("Remove", "Take this picture out of the list. The file itself is not deleted.");
    l->addLayout(bar);

    m_empty = new QLabel("Add pictures to look at while you draw.\n\nPress Add, paste one, or drop files here.");
    m_empty->setObjectName("dim");
    m_empty->setAlignment(Qt::AlignCenter);
    m_empty->setWordWrap(true);
    l->addWidget(m_empty, 1);

    m_view = new ReferenceWindow;
    m_view->setFocusPolicy(Qt::NoFocus);
    m_view->setMinimumHeight(110);
    m_view->setToolTip("Drag to move, wheel to zoom, double-click to fit, Alt+click to pick a colour");
    l->addWidget(m_view, 1);

    m_list = new QListWidget;
    m_list->setViewMode(QListView::IconMode);
    m_list->setFlow(QListView::LeftToRight);
    m_list->setWrapping(false);
    m_list->setMovement(QListView::Static);
    m_list->setIconSize(QSize(kThumb, kThumb));
    m_list->setGridSize(QSize(kThumb + 10, kThumb + 10));
    m_list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_list->setFocusPolicy(Qt::NoFocus);
    m_list->setFixedHeight(kThumb + 28);
    l->addWidget(m_list);

    m_behind = new QCheckBox("Show behind the drawing");
    m_behind->setToolTip("Puts this picture in the background of the canvas, for tracing. It is never saved into your picture or exported.");
    m_behind->setFocusPolicy(Qt::NoFocus);
    l->addWidget(m_behind);
    auto* row = new QHBoxLayout;
    auto* strength = new QLabel("Strength");
    m_opacity = new QSlider(Qt::Horizontal);
    m_opacity->setRange(5, 100);
    m_opacity->setValue(50);
    m_opacity->setFocusPolicy(Qt::NoFocus);
    row->addWidget(strength);
    row->addWidget(m_opacity, 1);
    l->addLayout(row);
    m_note = new QLabel;
    m_note->setObjectName("dim");
    m_note->setWordWrap(true);
    l->addWidget(m_note);

    connect(m_list, &QListWidget::currentRowChanged, this, [this] { if (!m_sync) showSelected(); });
    connect(m_remove, &QToolButton::clicked, this, [this] { removeSelected(); });
    connect(m_popOut, &QToolButton::clicked, this, [this] { if (!m_img.isNull()) emit previewRequested(m_img, QFileInfo(selectedPath()).fileName()); });
    connect(m_view, &ReferenceWindow::colourSampled, this, &ReferencePanel::colourSampled);
    connect(m_behind, &QCheckBox::toggled, this, [this](bool on) {
        if (m_sync || !m_s) return;
        if (on) setBackground(selectedPath(), m_img);
        else setBackground({}, {});
    });
    connect(m_opacity, &QSlider::valueChanged, this, [this](int v) {
        if (m_sync || !m_s) return;
        m_s->bgReferenceOpacity = v / 100.f;
        rememberFor(m_s);
        emit backgroundChanged();
    });
    sync();
}

// ------------------------------------------------------------------------------ gallery
void ReferencePanel::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    loadGallery();
}
void ReferencePanel::loadGallery() {
    if (m_loaded) return;
    m_loaded = true;
    m_sync = true;
    for (const QString& p : AppState::I().settings().value("refs/gallery").toStringList()) addThumb(p);
    m_sync = false;
    const int bg = m_s ? rowOf(m_s->bgReferencePath) : -1;
    if (count()) select(bg >= 0 ? bg : 0);
    else sync();
}
QStringList ReferencePanel::paths() const {
    QStringList out;
    for (int i = 0; i < m_list->count(); ++i) out << m_list->item(i)->data(Qt::UserRole).toString();
    return out;
}

void ReferencePanel::saveGallery() const {
    QStringList paths;
    for (int i = 0; i < m_list->count(); ++i) paths << m_list->item(i)->data(Qt::UserRole).toString();
    AppState::I().settings().setValue("refs/gallery", paths);
}
void ReferencePanel::addThumb(const QString& path) {
    const QImage t = readImage(path, kThumb * 2);
    if (t.isNull()) return;
    // Centred on a square, so every tile and its selection frame have the same size.
    QPixmap tile(kThumb * 2, kThumb * 2);
    tile.fill(Qt::transparent);
    { QPainter p(&tile); p.drawImage((tile.width() - t.width()) / 2, (tile.height() - t.height()) / 2, t); }
    QIcon icon(tile);
    icon.addPixmap(tile, QIcon::Selected);      // no colour wash over the picture when it is selected
    auto* item = new QListWidgetItem(icon, QString());
    item->setData(Qt::UserRole, path);
    item->setToolTip(QDir::toNativeSeparators(path));
    m_list->addItem(item);
}
int ReferencePanel::rowOf(const QString& path) const {
    if (path.isEmpty()) return -1;
    for (int i = 0; i < m_list->count(); ++i)
        if (m_list->item(i)->data(Qt::UserRole).toString().compare(path, Qt::CaseInsensitive) == 0) return i;
    return -1;
}
int ReferencePanel::count() const { return m_list->count(); }
QString ReferencePanel::selectedPath() const {
    const QListWidgetItem* it = m_list->currentItem();
    return it ? it->data(Qt::UserRole).toString() : QString();
}
void ReferencePanel::select(int row) {
    if (row < 0 || row >= count()) return;
    if (m_list->currentRow() == row) showSelected();
    else m_list->setCurrentRow(row);
}

int ReferencePanel::addImages(const QStringList& paths) {
    loadGallery();
    int added = 0, last = -1;
    QStringList bad;
    for (const QString& raw : paths) {
        const QString p = QDir::cleanPath(QFileInfo(raw).absoluteFilePath());
        if (const int have = rowOf(p); have >= 0) { last = have; continue; }
        const int before = count();
        m_sync = true;
        addThumb(p);
        m_sync = false;
        if (count() == before) { bad << QFileInfo(p).fileName(); continue; }
        ++added;
        last = before;
    }
    if (added) saveGallery();
    if (last >= 0) select(last);
    if (!bad.isEmpty()) m_note->setText("Could not open: " + bad.join(", "));
    return added;
}
void ReferencePanel::chooseImages() {
    const QString dir = AppState::I().settings().value("refs/dir", QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)).toString();
    const QStringList files = QFileDialog::getOpenFileNames(window(), "Add reference pictures", dir, "Pictures (" + imagePatterns().join(' ') + ")");
    if (files.isEmpty()) return;
    AppState::I().settings().setValue("refs/dir", QFileInfo(files.first()).absolutePath());
    addImages(files);
}
bool ReferencePanel::pasteImage() {
    const QMimeData* md = QApplication::clipboard()->mimeData();
    if (md && md->hasUrls()) {
        QStringList files;
        for (const QUrl& u : md->urls()) if (u.isLocalFile()) files << u.toLocalFile();
        if (!files.isEmpty()) { addImages(files); return true; }
    }
    const QImage img = QApplication::clipboard()->image();
    if (img.isNull()) return false;
    // A pasted picture has no file, so it gets one: the list survives a restart that way.
    QDir().mkpath(pastedDir());
    const QString path = pastedDir() + "/pasted-" + QDateTime::currentDateTime().toString("yyyyMMdd-hhmmss-zzz") + ".png";
    return img.save(path) && addImages({path}) > 0;
}
void ReferencePanel::removeSelected() {
    const int row = m_list->currentRow();
    if (row < 0) return;
    const QString path = selectedPath();
    if (m_s && m_s->bgReferencePath.compare(path, Qt::CaseInsensitive) == 0) setBackground({}, {});
    m_sync = true;
    delete m_list->takeItem(row);
    m_sync = false;
    saveGallery();
    showSelected();
}
void ReferencePanel::showSelected() {
    const QString path = selectedPath();
    m_img = path.isEmpty() ? QImage() : readImage(path, kMaxSide);
    m_view->setImage(m_img, QFileInfo(path).fileName());
    sync();
}

// ------------------------------------------------------------------------------ background of the current project
void ReferencePanel::setSession(DocSession* s) {
    m_s = s;
    if (s && !s->bgReferenceLoaded) {
        s->bgReferenceLoaded = true;
        if (!s->path.isEmpty()) {
            const QStringList v = AppState::I().settings().value(projectKey(s->path)).toStringList();
            if (v.size() == 2) {
                s->bgReferenceOpacity = std::clamp(v[1].toFloat(), 0.05f, 1.f);
                const QImage img = readImage(v[0], kMaxSide);
                if (!img.isNull()) { s->bgReferencePath = v[0]; s->bgReferenceImg = img; }
            }
        }
    }
    sync();
}
void ReferencePanel::setBackground(const QString& path, const QImage& img) {
    if (!m_s) return;
    m_s->bgReferencePath = img.isNull() ? QString() : path;
    m_s->bgReferenceImg = img;
    // Bigger than the canvas is wasted work on every repaint.
    if (!img.isNull() && m_s->doc) {
        const QSize fit = img.size().scaled(m_s->doc->width(), m_s->doc->height(), Qt::KeepAspectRatio);
        if (fit.width() < img.width() && !fit.isEmpty()) m_s->bgReferenceImg = img.scaled(fit, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
    rememberFor(m_s);
    sync();
    emit backgroundChanged();
}
void ReferencePanel::rememberFor(const DocSession* s) const {
    if (!s || s->path.isEmpty()) return;
    QSettings& cfg = AppState::I().settings();
    if (s->bgReferencePath.isEmpty()) cfg.remove(projectKey(s->path));
    else cfg.setValue(projectKey(s->path), QStringList{s->bgReferencePath, QString::number(s->bgReferenceOpacity, 'f', 2)});
}

void ReferencePanel::sync() {
    const bool was = m_sync;
    m_sync = true;
    const bool any = count() > 0, picked = !m_img.isNull();
    const bool active = m_s && !m_s->bgReferenceImg.isNull();
    const bool thisOne = active && picked && m_s->bgReferencePath.compare(selectedPath(), Qt::CaseInsensitive) == 0;
    m_empty->setVisible(!any);
    m_view->setVisible(any);
    m_list->setVisible(any);
    m_remove->setEnabled(any);
    m_popOut->setEnabled(picked);
    m_behind->setEnabled(m_s && picked);
    m_behind->setChecked(thisOne);
    m_opacity->setEnabled(active);
    if (m_s) m_opacity->setValue(int(m_s->bgReferenceOpacity * 100 + 0.5f));
    if (any && !picked) m_note->setText("That picture can't be opened any more. Was it moved or deleted?");
    else if (active && !thisOne) m_note->setText("Behind the drawing now: " + QFileInfo(m_s->bgReferencePath).fileName());
    else m_note->clear();
    m_note->setVisible(true);
    m_sync = was;
}

// ------------------------------------------------------------------------------ drag and drop
void ReferencePanel::dragEnterEvent(QDragEnterEvent* e) {
    if (e->mimeData()->hasUrls()) e->acceptProposedAction();
}
void ReferencePanel::dropEvent(QDropEvent* e) {
    QStringList files;
    for (const QUrl& u : e->mimeData()->urls()) if (u.isLocalFile()) files << u.toLocalFile();
    if (files.isEmpty()) return;
    e->acceptProposedAction();
    addImages(files);
}
} // namespace wp
