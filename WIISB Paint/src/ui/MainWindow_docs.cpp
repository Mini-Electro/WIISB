// MainWindow: documents, saving, export, recovery snapshots, edit operations on layers and selections.
#include "MainWindow.h"
#include "core/ProjectIO.h"
#include "input/InputRouter.h"
#include <QMenuBar>
#include "ui/AppInfo.h"
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMenu>
#include <QMessageBox>
#include <QStandardPaths>
#include <QStatusBar>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QVBoxLayout>
#include <QDoubleSpinBox>
#include <QPushButton>
#include <QPainter>
#include <QProgressDialog>
#include "ui/VideoWriter.h"
#include <thread>

namespace wp {
QString MainWindow::recoveryDir() const {
    const QString d = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/recovery";
    QDir().mkpath(d);
    return d;
}

// ------------------------------------------------------------------------------ sessions
DocSession* MainWindow::addSession(std::unique_ptr<Document> doc, const QString& title, const QString& path, bool dirty) {
    auto s = std::make_unique<DocSession>();
    s->doc = std::move(doc);
    s->hist = std::make_unique<History>(s->doc.get());
    s->title = title;
    s->path = path;
    s->uid = uniqueId();
    s->dirty = dirty;
    if (dirty) s->markDirty();
    s->savedRevision = dirty ? 0 : s->dirtyRevision;
    DocSession* raw = s.get();
    m_docs.push_back(std::move(s));
    m_loadingState = true;
    const int idx = m_tabs->addTab(title);
    m_loadingState = false;
    setCurrentIndex(idx);
    m_tabs->setCurrentIndex(idx);
    updateTabs();
    leaveStartScreen();
    // a project that was being recorded before carries on where it left off
    if (const QString rec = path.isEmpty() ? QString() : Recorder::rememberedFor(path); !rec.isEmpty()) m_recorder.resume(raw, rec);
    updateRecordLabel();
    return raw;
}

DocSession* MainWindow::newDocument(const NewDocParams& p) {
    auto doc = std::make_unique<Document>(p.width, p.height, p.dpi);
    if (!p.transparent) {
        const int paper = doc->addPaintLayer("Paper", -1, 0xFFFFFFFFu);
        Q_UNUSED(paper);
    }
    const int id = doc->addPaintLayer("Layer 1", doc->activeId() >= 0 ? doc->activeId() : -1);
    doc->setActive(id);
    if (p.animation) {
        doc->enableAnimation(p.fps);
        for (Layer& l : doc->root()) if (l.name == "Paper") l.carry = true;   // the paper appears in every new frame
    }
    QString title = p.name.trimmed();
    if (title.isEmpty() || title == "Untitled") {
        int n = 1;
        title = "Untitled";
        for (auto& d : m_docs) if (d->title.startsWith("Untitled")) ++n;
        if (n > 1) title += QString(" %1").arg(n);
    }
    DocSession* s = addSession(std::move(doc), title, QString(), false);
    if (AppState::I().settings().value("rec/auto", true).toBool()) {
        m_recorder.start(s);
        recordNow();   // the blank canvas is the first picture
    }
    return s;
}

void MainWindow::setCurrentIndex(int i) {
    if (i < 0 || i >= int(m_docs.size())) { m_cur = -1; bindSession(nullptr); return; }
    if (i == m_cur && current() && m_canvas->session() == current()) return;
    if (m_radial && m_radial->isOpen()) m_radial->dismiss();
    recordNow();   // the last change of the project being left
    m_cur = i;
    bindSession(current());
    if (m_tabs->currentIndex() != i) { m_loadingState = true; m_tabs->setCurrentIndex(i); m_loadingState = false; }
}

void MainWindow::bindSession(DocSession* s) {
    m_anim->setSession(s);      // stops playback of the previous project first
    m_canvas->setPlaybackLock(false);
    m_canvas->setSession(s);
    m_layers->setSession(s);
    m_refs->setSession(s);
    if (s && s->doc && s->doc->animated()) m_dockAnim->show();
    updateTitle();
    updateTabs();
    updateStatus();
    updateRecordLabel();
}

void MainWindow::updateTitle() {
    DocSession* s = current();
    setWindowTitle(s ? QString("%1%2 - %3").arg(s->title, s->dirty ? " *" : "", WP_APP_NAME) : QString(WP_APP_NAME));
}
void MainWindow::updateTabs() {
    m_loadingState = true;
    for (int i = 0; i < int(m_docs.size()) && i < m_tabs->count(); ++i) {
        m_tabs->setTabText(i, (m_docs[i]->dirty ? QString::fromUtf8("\u25CF ") : QString()) + m_docs[i]->title);
        m_tabs->setTabToolTip(i, m_docs[i]->path.isEmpty() ? "Not saved yet" : QDir::toNativeSeparators(m_docs[i]->path));
    }
    m_loadingState = false;
}

void MainWindow::onEdited(const QString& what) {
    Q_UNUSED(what);
    DocSession* s = current();
    if (s) { s->markDirty(); }
    m_layers->refresh();
    m_anim->currentFrameEdited();
    updateTitle();
    updateTabs();
    updateStatus();
}

void MainWindow::openFirstDocumentIfNone() {
    if (!m_docs.empty()) return;
    NewDocParams p;
    p.width = 2000; p.height = 2000; p.dpi = 300; p.transparent = true;
    newDocument(p);
}

// ------------------------------------------------------------------------------ open / save
bool MainWindow::openFile(const QString& path) {
    for (int i = 0; i < int(m_docs.size()); ++i)
        if (!m_docs[i]->path.isEmpty() && QFileInfo(m_docs[i]->path) == QFileInfo(path)) { setCurrentIndex(i); return true; }
    QString err;
    const QString ext = QFileInfo(path).suffix().toLower();
    std::unique_ptr<Document> doc;
    QString title = QFileInfo(path).completeBaseName();
    QString keepPath = path;
    if (ext == WP_PROJECT_EXT) doc = loadProject(path, &err);
    else {
        doc = importImage(path, &err);
        keepPath.clear();   // an imported picture is a new project; never save over the original image
    }
    if (!doc) {
        if (!m_suppressPrompts) QMessageBox::warning(this, "Open", QString("Could not open %1\n\n%2").arg(QDir::toNativeSeparators(path), err));
        return false;
    }
    if (doc->activeId() < 0 && !doc->root().empty()) doc->setActive(doc->root().back().id);
    DocSession* s = addSession(std::move(doc), title, keepPath, false);
    s->lastSaved = QFileInfo(path).lastModified();
    if (ext == WP_PROJECT_EXT) addRecent(path);
    updateStatus();
    return true;
}

bool MainWindow::saveSession(DocSession* s, bool forceDialog) {
    if (!s || !s->doc) return false;
    QString path = s->path;
    if (path.isEmpty() || forceDialog) {
        QString start = path.isEmpty() ? QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).filePath(s->title + "." + WP_PROJECT_EXT) : path;
        path = QFileDialog::getSaveFileName(this, "Save project", start, "WIISB Paint project (*." WP_PROJECT_EXT ")");
        if (path.isEmpty()) return false;
        if (!path.endsWith("." WP_PROJECT_EXT, Qt::CaseInsensitive)) path += "." WP_PROJECT_EXT;
    }
    const qint64 rev = s->dirtyRevision;
    const IOResult r = saveProject(*s->doc, path);
    if (!r.ok) {
        // The previous good file is untouched (atomic save). Say so, and keep the document dirty.
        QMessageBox::critical(this, "Save failed", QString("The project was NOT saved:\n%1\n\nYour previous saved file (if any) is unchanged and your work is still open.").arg(r.error));
        return false;
    }
    s->path = path;
    s->title = QFileInfo(path).completeBaseName();
    m_refs->rememberFor(s);
    if (s == current()) recordNow();
    Recorder::remember(path, s->recDir);
    s->savedRevision = rev;
    s->dirty = s->dirtyRevision != rev;
    s->lastSaved = QDateTime::currentDateTime();
    removeRecovery(s);
    addRecent(path);
    updateTitle();
    updateTabs();
    updateStatus();
    statusBar()->showMessage("Saved " + QDir::toNativeSeparators(path), 4000);
    return true;
}

bool MainWindow::exportSession(DocSession* s) {
    if (!s || !s->doc) return false;
    ExportDialog dlg(*s->doc, this);
    if (dlg.exec() != QDialog::Accepted) return false;
    const ExportParams p = dlg.params();
    const bool png = p.kind == ExportKind::Png;
    QString start = s->lastExportPath.isEmpty() ? QDir(QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)).filePath(s->title + (png ? ".png" : ".jpg")) : s->lastExportPath;
    QString path = QFileDialog::getSaveFileName(this, png ? "Export PNG" : "Export JPEG", start, png ? "PNG image (*.png)" : "JPEG image (*.jpg *.jpeg)");
    if (path.isEmpty()) return false;
    if (png && !path.endsWith(".png", Qt::CaseInsensitive)) path += ".png";
    if (!png && !path.endsWith(".jpg", Qt::CaseInsensitive) && !path.endsWith(".jpeg", Qt::CaseInsensitive)) path += ".jpg";
    const IOResult r = png ? exportPng(*s->doc, path) : exportJpeg(*s->doc, path, p.matte, p.quality);
    if (!r.ok) { QMessageBox::critical(this, "Export failed", r.error); return false; }
    s->lastExportPath = path;      // remembered for the next export; the project path is never touched
    statusBar()->showMessage("Exported " + QDir::toNativeSeparators(path), 5000);
    return true;
}

bool MainWindow::closeSession(int index, bool askUser) {
    if (index < 0 || index >= int(m_docs.size())) return false;
    DocSession* s = m_docs[index].get();
    if (askUser && s->dirty && !m_suppressPrompts) {
        setCurrentIndex(index);
        QMessageBox box(QMessageBox::Question, "Unsaved changes", QString("Save changes to \"%1\" before closing?").arg(s->title), QMessageBox::NoButton, this);
        auto* save = box.addButton("Save", QMessageBox::AcceptRole);
        auto* discard = box.addButton("Discard", QMessageBox::DestructiveRole);
        box.addButton("Cancel", QMessageBox::RejectRole);
        box.setDefaultButton(save);
        box.exec();
        if (box.clickedButton() == save) { if (!saveSession(s, false)) return false; }
        else if (box.clickedButton() != discard) return false;
    }
    if (m_anim->session() == s) m_anim->setSession(nullptr);   // stops playback before the project goes away
    removeRecovery(s);
    if (s == current()) recordNow();
    m_recorder.release(s);
    if (m_canvas->session() == s) m_canvas->setSession(nullptr);
    m_loadingState = true;
    m_docs.erase(m_docs.begin() + index);
    m_tabs->removeTab(index);
    m_loadingState = false;
    m_cur = -1;
    if (m_docs.empty()) {
        bindSession(nullptr);
        m_layers->setSession(nullptr);
        m_refs->setSession(nullptr);
        if (askUser && !m_closing && !m_suppressPrompts) showStartScreen();
    }
    else setCurrentIndex(std::min(index, int(m_docs.size()) - 1));
    return true;
}

bool MainWindow::maybeSaveAll() {
    for (int i = int(m_docs.size()) - 1; i >= 0; --i)
        if (!closeSession(i, true)) return false;
    return true;
}
void MainWindow::closeEvent(QCloseEvent* e) {
    hardReleaseModes();
    m_closing = true;                 // closing every tab on the way out must not bring the start menu back
    const bool allClosed = maybeSaveAll();
    m_closing = false;
    if (!allClosed) { e->ignore(); return; }
    saveWindowState();
    AppState::I().save();
    e->accept();
}

// ------------------------------------------------------------------------------ recent files
void MainWindow::addRecent(const QString& path) {
    QStringList r = AppState::I().settings().value("recent/files").toStringList();
    r.removeAll(path);
    r.prepend(path);
    while (r.size() > 10) r.removeLast();
    AppState::I().settings().setValue("recent/files", r);
    rebuildRecentMenu();
}
void MainWindow::rebuildRecentMenu() {
    if (!m_recentMenu) return;
    m_recentMenu->clear();
    const QStringList r = AppState::I().settings().value("recent/files").toStringList();
    for (const QString& p : r) {
        if (!QFileInfo::exists(p)) continue;
        m_recentMenu->addAction(QFileInfo(p).fileName() + "   -   " + QDir::toNativeSeparators(QFileInfo(p).absolutePath()), this, [this, p] { openFile(p); });
    }
    if (m_recentMenu->isEmpty()) m_recentMenu->addAction("(none)")->setEnabled(false);
}

// ------------------------------------------------------------------------------ recovery
void MainWindow::removeRecovery(DocSession* s) {
    if (!s) return;
    QFile::remove(recoveryDir() + "/" + s->uid + ".wpaint");
    QFile::remove(recoveryDir() + "/" + s->uid + ".json");
}
void MainWindow::writeRecovery(DocSession* s, bool sync) {
    if (!s || !s->doc) return;
    // Snapshot on the UI thread (copy-on-write: cheap), serialise and write on a worker.
    auto copy = std::make_shared<Document>(s->doc->width(), s->doc->height(), s->doc->dpi());
    copy->restoreState(s->doc->captureState(), nullptr, nullptr);
    copy->setNextId(s->doc->nextId());
    copy->setFps(s->doc->fps());                      // animation settings are not part of the undo state
    copy->setLoopPlayback(s->doc->loopPlayback());
    copy->setOnionSkin(s->doc->onionSkin());
    const QString dir = recoveryDir(), uid = s->uid;
    QJsonObject meta;
    meta["title"] = s->title;
    meta["path"] = s->path;
    meta["time"] = QDateTime::currentDateTime().toString(Qt::ISODate);
    const QByteArray metaBytes = QJsonDocument(meta).toJson();
    auto job = [copy, dir, uid, metaBytes] {
        const QByteArray data = serializeProject(*copy);
        saveBytesAtomic(data, dir + "/" + uid + ".wpaint");
        saveBytesAtomic(metaBytes, dir + "/" + uid + ".json");
    };
    if (sync) job();
    else std::thread(job).detach();
}
void MainWindow::snapshotRecoveryNow() {
    for (auto& d : m_docs) {
        // unchanged since the last snapshot: don't write it again (a project made from a video can be large)
        if (!d->dirty || d->dirtyRevision == d->snapshotRevision || (m_canvas->interacting() && m_canvas->session() == d.get())) continue;
        writeRecovery(d.get(), false);
        d->snapshotRevision = d->dirtyRevision;
    }
}
void MainWindow::checkRecovery() {
    QDir d(recoveryDir());
    const auto files = d.entryInfoList({"*.wpaint"}, QDir::Files);
    QList<QFileInfo> usable;
    for (const auto& fi : files) {
        // skip snapshots of documents that are currently open in this process
        bool open = false;
        for (auto& s : m_docs) if (fi.completeBaseName() == s->uid) open = true;
        if (!open) usable << fi;
    }
    if (usable.isEmpty()) return;
    if (m_suppressPrompts) return;
    const auto a = QMessageBox::question(this, "Recover unsaved work",
        QString("%1 unsaved document(s) from a previous session were found. Open them now?").arg(usable.size()), QMessageBox::Yes | QMessageBox::No | QMessageBox::Discard, QMessageBox::Yes);
    for (const auto& fi : usable) {
        const QString metaPath = fi.absolutePath() + "/" + fi.completeBaseName() + ".json";
        QJsonObject meta;
        QFile mf(metaPath);
        if (mf.open(QIODevice::ReadOnly)) meta = QJsonDocument::fromJson(mf.readAll()).object();
        if (a == QMessageBox::Yes) {
            QString err;
            auto doc = loadProject(fi.absoluteFilePath(), &err);
            if (doc) {
                const QString title = meta.value("title").toString("Recovered");
                DocSession* s = addSession(std::move(doc), title + " (recovered)", meta.value("path").toString(), true);
                Q_UNUSED(s);
            }
        }
        if (a != QMessageBox::No) {   // Yes or Discard: the snapshot is consumed. No keeps it for next time.
            QFile::remove(fi.absoluteFilePath());
            QFile::remove(metaPath);
        }
    }
}

// ------------------------------------------------------------------------------ edit operations
static std::shared_ptr<Surface> selectionOrAll(Document& d) {
    if (d.selection()) return std::make_shared<Surface>(*d.selection());
    return nullptr;
}

void MainWindow::copySelection(bool cut) {
    DocSession* s = current();
    if (!s) return;
    Document& d = *s->doc;
    Layer* L = d.active();
    if (!L || L->isFolder) { m_canvas->toast("Select a paint layer first"); return; }
    const auto sel = d.selection();
    QRect b = sel ? sel::bounds(*sel) : L->pixels.contentBounds();
    b = b.intersected(d.rect());
    if (b.isEmpty()) { m_canvas->toast("Nothing to copy"); return; }
    QImage img = L->pixels.toImage(b).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (sel) {
        for (int y = 0; y < img.height(); ++y) {
            u32* row = reinterpret_cast<u32*>(img.scanLine(y));
            for (int x = 0; x < img.width(); ++x) row[x] = scale(row[x], pA(sel->pixel(b.x() + x, b.y() + y)));
        }
    }
    QApplication::clipboard()->setImage(img.convertToFormat(QImage::Format_ARGB32));
    if (cut) clearSelectionContents();
    m_canvas->toast(cut ? "Cut" : "Copied");
}

void MainWindow::clearSelectionContents() {
    DocSession* s = current();
    if (!s) return;
    Document& d = *s->doc;
    const QString reason = d.blockReason(d.activeId(), true);
    if (!reason.isEmpty()) { m_canvas->toast(reason); return; }
    Layer* L = d.active();
    if (!L || L->isFolder) return;
    Surface& plane = (d.editMask() && L->hasMask) ? L->mask : L->pixels;
    s->hist->begin();
    const auto sel = d.selection();
    if (!sel) plane.clearAll(plane.fill() ? plane.fill() : 0);
    else {
        const QRect b = sel::bounds(*sel).intersected(d.rect());
        for (int y = b.top(); y <= b.bottom(); ++y)
            for (int x = b.left(); x <= b.right(); ++x) {
                const int a = pA(sel->pixel(x, y));
                if (!a) continue;
                const u32 p = plane.pixel(x, y);
                plane.setPixel(x, y, scale(p, 255 - a));
            }
        plane.trimUniform();
    }
    if (s->hist->commit("Clear")) { s->markDirty(); m_layers->list()->invalidateThumbs(L->id); m_canvas->invalidateAll(); onEdited("Clear"); }
}

void MainWindow::pasteAsLayer() {
    DocSession* s = current();
    if (!s) return;
    const QImage clip = QApplication::clipboard()->image();
    if (clip.isNull()) { m_canvas->toast("The clipboard has no image"); return; }
    Document& d = *s->doc;
    s->hist->begin();
    const int id = d.addPaintLayer("Pasted", d.activeId());
    Layer* L = d.find(id);
    const QPointF c = m_canvas->view().centerDoc;
    int x = int(c.x() - clip.width() / 2.0), y = int(c.y() - clip.height() / 2.0);
    x = std::clamp(x, std::min(0, d.width() - clip.width()), std::max(0, d.width() - clip.width()));
    y = std::clamp(y, std::min(0, d.height() - clip.height()), std::max(0, d.height() - clip.height()));
    L->pixels.blit(clip.convertToFormat(QImage::Format_ARGB32), x, y, true);
    d.setActive(id);
    d.setEditMask(false);
    if (s->hist->commit("Paste as new layer")) {
        m_canvas->invalidateAll();
        onEdited("Paste as new layer");
        m_canvas->toast("Pasted as a new layer");
    }
}

void MainWindow::featherSelection() {
    DocSession* s = current();
    if (!s || !s->doc->selection()) { m_canvas->toast("Nothing selected"); return; }
    bool ok = false;
    const double r = QInputDialog::getDouble(this, "Feather selection", "Radius (px):", AppState::I().selFeather > 0 ? AppState::I().selFeather : 4.0, 0.5, 200, 1, &ok);
    if (!ok) return;
    s->hist->begin();
    s->doc->setSelection(std::shared_ptr<const Surface>(sel::feather(*s->doc->selection(), r)));
    if (s->hist->commit("Feather selection")) { m_canvas->selectionChanged(); onEdited("Feather selection"); }
}

// A numeric transform with live preview on the canvas. Cancel restores the layer exactly.
void MainWindow::runTransform() {
    DocSession* s = current();
    if (!s) return;
    Document& d = *s->doc;
    const QString reason = d.blockReason(d.activeId(), false);
    if (!reason.isEmpty()) { m_canvas->toast(reason); return; }
    Layer* L = d.active();
    if (!L || L->isFolder || (d.editMask() && L->hasMask)) { m_canvas->toast("Transform works on a paint layer (not a mask or folder)"); return; }
    const auto sel = d.selection();
    QRect bounds = sel ? sel::bounds(*sel) : L->pixels.contentBounds();
    bounds = bounds.intersected(d.rect());
    if (bounds.isEmpty()) { m_canvas->toast("Nothing to transform"); return; }
    const int layerId = L->id;
    const QImage full = L->pixels.toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
    QImage moving = full, staying = full;
    if (sel) {
        for (int y = bounds.top(); y <= bounds.bottom(); ++y) {
            u32* mrow = reinterpret_cast<u32*>(moving.scanLine(y));
            u32* srow = reinterpret_cast<u32*>(staying.scanLine(y));
            for (int x = bounds.left(); x <= bounds.right(); ++x) {
                const int a = pA(sel->pixel(x, y));
                mrow[x] = scale(mrow[x], a);
                srow[x] = scale(srow[x], 255 - a);
            }
        }
        // everything outside the selection bounds stays, nothing outside moves
        for (int y = 0; y < moving.height(); ++y) {
            if (y >= bounds.top() && y <= bounds.bottom()) continue;
            std::fill_n(reinterpret_cast<u32*>(moving.scanLine(y)), moving.width(), 0u);
        }
        for (int y = bounds.top(); y <= bounds.bottom(); ++y) {
            u32* mrow = reinterpret_cast<u32*>(moving.scanLine(y));
            for (int x = 0; x < moving.width(); ++x) if (x < bounds.left() || x > bounds.right()) mrow[x] = 0;
        }
    } else staying.fill(0);

    s->hist->begin();
    QDialog dlg(this);
    dlg.setWindowTitle("Transform");
    auto* lay = new QVBoxLayout(&dlg);
    auto* form = new QFormLayout;
    auto spin = [&](double lo, double hi, double val, double step, const char* suffix) {
        auto* sp = new QDoubleSpinBox;
        sp->setRange(lo, hi); sp->setValue(val); sp->setSingleStep(step); sp->setSuffix(suffix); sp->setDecimals(1);
        return sp;
    };
    auto* dx = spin(-20000, 20000, 0, 1, " px");
    auto* dy = spin(-20000, 20000, 0, 1, " px");
    auto* sx = spin(1, 1000, 100, 1, " %");
    auto* sy = spin(1, 1000, 100, 1, " %");
    auto* rot = spin(-360, 360, 0, 1, QString(QChar(0x00B0)).toUtf8().constData());
    auto* uni = new QCheckBox("Keep proportions");
    uni->setChecked(true);
    auto* fh = new QCheckBox("Flip horizontally");
    auto* fv = new QCheckBox("Flip vertically");
    form->addRow("Move X", dx);
    form->addRow("Move Y", dy);
    form->addRow("Scale width", sx);
    form->addRow("Scale height", sy);
    form->addRow("Rotate", rot);
    form->addRow(uni);
    form->addRow(fh);
    form->addRow(fv);
    lay->addLayout(form);
    auto* note = new QLabel(sel ? "Only the selected pixels move. The preview is live on the canvas." : "The whole layer content moves. The preview is live on the canvas.");
    note->setObjectName("dim");
    note->setWordWrap(true);
    lay->addWidget(note);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    lay->addWidget(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    const QPointF pivot = QRectF(bounds).center();
    bool guard = false;
    auto apply = [&] {
        if (guard) return;
        Layer* T = d.find(layerId);
        if (!T) return;
        QImage out = staying;
        QPainter p(&out);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.setRenderHint(QPainter::Antialiasing, true);
        QTransform t;
        t.translate(pivot.x() + dx->value(), pivot.y() + dy->value());
        t.rotate(rot->value());
        t.scale((fh->isChecked() ? -1 : 1) * sx->value() / 100.0, (fv->isChecked() ? -1 : 1) * sy->value() / 100.0);
        t.translate(-pivot.x(), -pivot.y());
        p.setTransform(t);
        p.drawImage(0, 0, moving);
        p.end();
        T->pixels.clearAll();
        T->pixels.blit(out, 0, 0, true);
        T->pixels.trimUniform();
        m_canvas->invalidateAll();
    };
    for (auto* w : {dx, dy, rot, sx, sy}) connect(w, QOverload<double>::of(&QDoubleSpinBox::valueChanged), &dlg, [&, w](double v) {
        if (uni->isChecked() && (w == sx || w == sy)) { guard = true; (w == sx ? sy : sx)->setValue(v); guard = false; }
        apply();
    });
    connect(fh, &QCheckBox::toggled, &dlg, [&](bool) { apply(); });
    connect(fv, &QCheckBox::toggled, &dlg, [&](bool) { apply(); });
    if (dlg.exec() == QDialog::Accepted) {
        apply();
        if (s->hist->commit("Transform")) { m_layers->list()->invalidateThumbs(layerId); onEdited("Transform"); }
    } else {
        s->hist->cancel();
    }
    m_canvas->invalidateAll();
    m_layers->refresh();
    m_canvas->setFocus();
}

void MainWindow::showReferencePreview(const QImage& img, const QString& title) {
    if (!m_ref) {
        m_ref = new ReferenceWindow(this);
        connect(m_ref, &ReferenceWindow::colourSampled, this, [](const QColor& c) { AppState::I().setFg(c, true); });
    }
    m_ref->setImage(img, title);
    m_ref->show();
    m_ref->raise();
}

// ------------------------------------------------------------------------------ animation export, save and new
IOResult MainWindow::exportAnimationFile(DocSession* s, const AnimExportParams& p, const QString& target) {
    if (!s || !s->doc || !s->doc->animated()) return IOResult::fail("This project is not an animation.");
    m_anim->pause();
    if (p.kind == AnimKind::Mp4) {
        QProgressDialog progress("Making the video...", "Cancel", 0, s->doc->frameCount(), this);
        progress.setWindowModality(Qt::WindowModal);
        progress.setMinimumDuration(800);
        QString error;
        const bool ok = writeAnimationMp4(*s->doc, target, p.matte.isValid() ? p.matte : QColor(Qt::white), &error, [&](int done, int) {
            progress.setValue(done);
            return !progress.wasCanceled();
        });
        return ok ? IOResult::success() : IOResult::fail(error);   // cancelled: no message
    }
    QApplication::setOverrideCursor(Qt::BusyCursor);
    IOResult r;
    if (p.kind == AnimKind::Gif) {
        GifOptions o;
        o.loop = p.loop;
        o.matte = p.matte;
        r = exportGif(*s->doc, target, o);
    } else {
        r = exportPngSequence(*s->doc, target, s->title.isEmpty() ? QString("frame") : s->title);
    }
    QApplication::restoreOverrideCursor();
    return r;
}

bool MainWindow::exportAnimation(DocSession* s) {
    if (!s || !s->doc) return false;
    if (!s->doc->animated()) {
        if (!m_suppressPrompts) QMessageBox::information(this, "Export animation", "This project is a still picture. Turn on animation in the Animation menu first.");
        return false;
    }
    m_anim->pause();
    AnimExportDialog dlg(*s->doc, this);
    if (dlg.exec() != QDialog::Accepted) return false;
    const AnimExportParams p = dlg.params();
    QString target;
    const QString pictures = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    if (p.kind == AnimKind::Gif) {
        const QString start = s->lastExportPath.endsWith(".gif", Qt::CaseInsensitive) ? s->lastExportPath : QDir(pictures).filePath(s->title + ".gif");
        target = QFileDialog::getSaveFileName(this, "Export animated GIF", start, "Animated GIF (*.gif)");
        if (target.isEmpty()) return false;
        if (!target.endsWith(".gif", Qt::CaseInsensitive)) target += ".gif";
    } else if (p.kind == AnimKind::Mp4) {
        const QString start = s->lastExportPath.endsWith(".mp4", Qt::CaseInsensitive)
            ? s->lastExportPath : QDir(QStandardPaths::writableLocation(QStandardPaths::MoviesLocation)).filePath(s->title + ".mp4");
        target = QFileDialog::getSaveFileName(this, "Export video", start, "Video (*.mp4)");
        if (target.isEmpty()) return false;
        if (!target.endsWith(".mp4", Qt::CaseInsensitive)) target += ".mp4";
    } else {
        target = QFileDialog::getExistingDirectory(this, "Choose a folder for the PNG pictures", pictures);
        if (target.isEmpty()) return false;
    }
    const IOResult r = exportAnimationFile(s, p, target);
    if (!r.ok) { if (!r.error.isEmpty()) QMessageBox::critical(this, "Export failed", r.error); return false; }
    if (p.kind != AnimKind::PngSequence) s->lastExportPath = target;      // the project path is never touched
    statusBar()->showMessage(QString("Exported %1 frames to %2").arg(s->doc->frameCount()).arg(QDir::toNativeSeparators(target)), 6000);
    return true;
}

// ------------------------------------------------------------------------------ video and sound
namespace {
QString rememberedFolder(const char* key, QStandardPaths::StandardLocation fallback) {
    const QString dir = AppState::I().settings().value(key).toString();
    return dir.isEmpty() || !QDir(dir).exists() ? QStandardPaths::writableLocation(fallback) : dir;
}
} // namespace

void MainWindow::importVideoDialog() {
    m_anim->pause();
    const QString path = QFileDialog::getOpenFileName(this, "Import video", rememberedFolder("video/folder", QStandardPaths::MoviesLocation),
                                                      "Videos (" + videoFilePatterns().join(' ') + ");;All files (*.*)");
    if (path.isEmpty()) { m_canvas->setFocus(); return; }
    AppState::I().settings().setValue("video/folder", QFileInfo(path).absolutePath());
    MediaInfo info;
    QString error;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool readable = probeMedia(path, info, &error);
    QApplication::restoreOverrideCursor();
    if (!readable || !info.video) {
        QMessageBox::warning(this, "Import video", readable ? QString("This file has no pictures. Use Add sound for audio files.") : error);
        return;
    }
    DocSession* s = current();
    VideoImportDialog dlg(path, info, s ? s->doc.get() : nullptr, this);
    if (dlg.exec() == QDialog::Accepted && !importVideo(dlg.params(), &error) && !error.isEmpty())
        QMessageBox::warning(this, "Import video", error);
    m_canvas->setFocus();
}

bool MainWindow::importVideo(const VideoImportParams& p, QString* error) {
    if (error) error->clear();
    auto fail = [&](const QString& why) { if (error) *error = why; return false; };
    m_anim->pause();
    MediaInfo info;
    QString problem;
    if (!probeMedia(p.path, info, &problem)) return fail(problem);
    DocSession* into = p.newProject ? nullptr : current();
    const VideoImportPlan plan = planVideoImport(info, p, into ? into->doc.get() : nullptr);
    if (!plan.problem.isEmpty()) return fail(plan.problem);

    // Read everything first: if it fails or is cancelled, nothing has been touched.
    std::vector<Surface> pictures;
    pictures.reserve(size_t(plan.frames));
    {
        QProgressDialog progress("Reading the video...", "Cancel", 0, plan.frames, this);
        progress.setWindowModality(Qt::WindowModal);
        progress.setMinimumDuration(600);
        const QPoint at((plan.canvas.width() - plan.picture.width()) / 2, (plan.canvas.height() - plan.picture.height()) / 2);
        qint64 last = 0;
        const bool read = readVideoFrames(p.path, p.start, plan.fps, plan.frames, [&](int i, const QImage& img) {
            if (!pictures.empty() && img.cacheKey() == last) pictures.push_back(pictures.back());   // the same picture: shared, not copied
            else {
                Surface s(plan.canvas.width(), plan.canvas.height(), 0);
                s.place(img.size() == plan.picture ? img : img.scaled(plan.picture, Qt::IgnoreAspectRatio, Qt::SmoothTransformation), at.x(), at.y());
                pictures.push_back(std::move(s));
            }
            last = img.cacheKey();
            progress.setValue(i + 1);
            return !progress.wasCanceled();
        }, &problem);
        if (!read) return fail(problem);
    }
    const QString name = QFileInfo(p.path).completeBaseName();
    SoundClip clip;
    clip.name = name;
    QString soundProblem;
    if (p.sound && info.audio) {
        std::vector<int16_t> samples;
        QApplication::setOverrideCursor(Qt::WaitCursor);
        if (readAudio(p.path, p.start, double(plan.frames) / plan.fps, samples, &soundProblem))
            clip.pcm = std::make_shared<const std::vector<int16_t>>(std::move(samples));
        QApplication::restoreOverrideCursor();
    }

    bool heard = false;
    if (!into) {
        auto doc = std::make_unique<Document>(plan.canvas.width(), plan.canvas.height(), 72);
        doc->addPaintLayer("Video");
        doc->setActive(doc->addPaintLayer("Drawing"));
        doc->enableAnimation(plan.fps);
        if (doc->addPictureFrames(std::move(pictures), "Video") < 0) return fail("There is no room for that many frames.");
        doc->gotoFrame(0);
        heard = clip.pcm && doc->addSound(clip) >= 0;
        DocSession* s = addSession(std::move(doc), name, QString(), true);
        if (AppState::I().settings().value("rec/auto", true).toBool()) {
            m_recorder.start(s);
            recordNow();
            updateRecordLabel();
        }
        m_dockAnim->show();
    } else {
        Document& d = *into->doc;
        into->hist->begin();
        if (!d.animated()) {
            d.enableAnimation(plan.fps);
            carryPaperLayers(d.root());
        } else if (d.untouched()) d.setFps(plan.fps);
        const int first = d.addPictureFrames(std::move(pictures), "Video");
        if (first < 0) { into->hist->cancel(); return fail("There is no room for that many frames."); }
        if (clip.pcm) {
            clip.startFrame = first;
            heard = d.addSound(clip) >= 0;
        }
        into->hist->commit("Import video");
        m_dockAnim->show();
        m_canvas->invalidateAll();
        m_layers->refresh();
        m_anim->reload();
        onEdited("Import video");
    }
    statusBar()->showMessage(QString("Imported %1 frames%2. Draw on the layer above the video.")
                                 .arg(plan.frames).arg(heard ? " and the sound" : ""), 8000);
    if (p.sound && info.audio && !heard && !m_suppressPrompts)
        QMessageBox::information(this, "Import video", "The pictures were imported, but not the sound. " +
                                 (soundProblem.isEmpty() ? QString("The project has no room for more sound.") : soundProblem));
    return true;
}

void MainWindow::addSoundDialog(int startFrame) {
    DocSession* s = current();
    if (!s) return;
    m_anim->pause();
    const QString path = QFileDialog::getOpenFileName(this, "Add sound", rememberedFolder("sound/folder", QStandardPaths::MusicLocation),
                                                      "Sounds and videos (" + soundFilePatterns().join(' ') + ");;All files (*.*)");
    if (!path.isEmpty()) {
        AppState::I().settings().setValue("sound/folder", QFileInfo(path).absolutePath());
        QString error;
        if (!addSoundFile(path, startFrame, &error)) QMessageBox::warning(this, "Add sound", error);
    }
    m_canvas->setFocus();
}

bool MainWindow::addSoundFile(const QString& path, int startFrame, QString* error) {
    auto fail = [&](const QString& why) { if (error) *error = why; return false; };
    DocSession* s = current();
    if (!s) return fail("Open or start a project first.");
    m_anim->pause();
    std::vector<int16_t> samples;
    QString problem;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool read = readAudio(path, 0, 0, samples, &problem);
    QApplication::restoreOverrideCursor();
    if (!read) return fail(problem);
    if (!s->doc->animated()) {
        m_anim->turnOn(12);      // sound belongs to animations
        m_dockAnim->show();
    }
    const bool cut = samples.size() / 2 >= kMaxSoundSamples;
    SoundClip clip;
    clip.name = QFileInfo(path).completeBaseName();
    clip.startFrame = startFrame < 0 ? s->doc->currentFrame() : startFrame;
    clip.pcm = std::make_shared<const std::vector<int16_t>>(std::move(samples));
    if (!m_anim->addSound(clip))
        return fail(QString("There is no room for this sound: a project takes %1 sounds and %2 minutes of sound in all.")
                        .arg(kMaxSounds).arg(kMaxTotalSoundSamples / (size_t(kSoundRate) * 60)));
    const SoundClip& added = s->doc->sounds().back();
    const bool longer = added.startFrame + added.lengthInFrames(s->doc->fps()) > s->doc->frameCount();
    QString message = QString("Added \"%1\" from frame %2. ").arg(clip.name).arg(added.startFrame + 1);
    message += longer ? "It runs past the last frame: right-click its bar to add frames for it." : "Drag its bar in the timeline to move it.";
    if (cut) message += " Only the first 10 minutes were taken.";
    statusBar()->showMessage(message, 10000);
    return true;
}

bool MainWindow::saveAndNew(const NewDocParams* preset) {
    DocSession* s = current();
    // Only a project with unsaved work is saved (an untouched blank one has nothing to keep). If you cancel the save,
    // or it fails, no new project is started and nothing is lost.
    QString savedPath;
    if (s && s->doc && s->dirty) {
        if (!saveSession(s, false)) return false;
        savedPath = s->path;
    }
    NewDocParams p;
    if (preset) p = *preset;
    else {
        NewDocumentDialog dlg(this);
        if (dlg.exec() != QDialog::Accepted) { m_canvas->setFocus(); return false; }
        p = dlg.params();
    }
    newDocument(p);
    m_canvas->setFocus();
    statusBar()->showMessage(savedPath.isEmpty() ? QString("Started a new project") : "Saved " + QDir::toNativeSeparators(savedPath) + ", then started a new project", 5000);
    return true;
}

// ------------------------------------------------------------------------------ start menu
void MainWindow::buildStartScreen() {
    m_start = new StartScreen(this);
    connect(m_start, &StartScreen::newPictureRequested, this, [this] { startScreenNew(false); });
    connect(m_start, &StartScreen::newAnimationRequested, this, [this] { startScreenNew(true); });
    connect(m_start, &StartScreen::openRequested, this, [this] { startScreenOpen(); });
    connect(m_start, &StartScreen::drawRequested, this, [this] {
        if (m_docs.empty()) openFirstDocumentIfNone();       // adding it closes the menu
        else leaveStartScreen();
    });
    connect(m_start, &StartScreen::presetRequested, this, [this](const NewDocParams& p) { newDocument(p); });
    connect(m_start, &StartScreen::recentRequested, this, [this](const QString& path) { if (openFile(path)) leaveStartScreen(); });
    connect(m_start, &StartScreen::showAtStartupChanged, this, [](bool on) {
        AppState::I().settings().setValue("ui/startScreen", on);
        AppState::I().settings().sync();
    });
    connect(m_start, &StartScreen::closed, this, [this] {
        m_canvas->setFocus();
    });
}

void MainWindow::showStartScreen() {
    if (m_start->isActive()) return;
    hardReleaseModes();
    if (m_radial->isOpen()) m_radial->dismiss();
    m_anim->pause();
    if (InputRouter* r = InputRouter::instance()) {
        r->cancelActive("start menu");
        r->setBlocked(true);
    }
    menuBar()->setEnabled(false);
    m_start->showMenu(AppState::I().settings().value("recent/files").toStringList(), !m_docs.empty(),
                      AppState::I().settings().value("ui/startScreen", true).toBool());
}

void MainWindow::leaveStartScreen() {
    if (!m_start || !m_start->isActive()) return;
    if (InputRouter* r = InputRouter::instance()) r->setBlocked(false);
    menuBar()->setEnabled(true);
    m_start->leave();
}

void MainWindow::startScreenNew(bool animation) {
    NewDocumentDialog dlg(this);
    dlg.setAnimation(animation);
    if (dlg.exec() == QDialog::Accepted) newDocument(dlg.params());
    else m_start->setFocus();
}

void MainWindow::startScreenOpen() {
    const QString p = QFileDialog::getOpenFileName(this, "Open", QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
                                                   "Projects and images (*." WP_PROJECT_EXT " *.png *.jpg *.jpeg *.bmp);;All files (*.*)");
    if (!p.isEmpty() && openFile(p)) leaveStartScreen();
    else m_start->setFocus();
}
} // namespace wp

// ------------------------------------------------------------------------------ writing
namespace wp {
bool MainWindow::addText(const TextSpec& spec, const QPointF& docPos) {
    DocSession* s = current();
    if (!s) return false;
    const QImage img = renderText(spec);
    if (img.isNull()) return false;
    Document& d = *s->doc;
    const int pad = textPadding(spec);
    QString label = spec.text.trimmed().section('\n', 0, 0);
    if (label.size() > 24) label = label.left(24) + "...";
    s->hist->begin();
    const int id = d.addPaintLayer("Text: " + label, d.activeId());
    Layer* L = d.find(id);
    L->pixels.blit(img, int(docPos.x()) - pad, int(docPos.y()) - pad, true);
    d.setActive(id);
    d.setEditMask(false);
    if (!s->hist->commit("Insert text")) return false;
    m_canvas->invalidateAll();
    onEdited("Insert text");
    return true;
}

void MainWindow::insertTextAt(const QPointF& docPos) {
    DocSession* s = current();
    if (!s) return;
    m_anim->pause();
    TextDialog dlg(AppState::I().fg(), std::max(12, s->doc->height() / 20), this);
    if (dlg.exec() == QDialog::Accepted && !addText(dlg.spec(), docPos) && !dlg.spec().text.trimmed().isEmpty())
        m_canvas->toast("That text is too large for the picture");
    m_canvas->setFocus();
}

// ------------------------------------------------------------------------------ recording
void MainWindow::recordNow() {
    DocSession* s = current();
    if (!s || !s->recOn || m_canvas->session() != s || m_canvas->interacting() || m_canvas->playbackLock()) return;
    if (m_recorder.capture(s, m_canvas->renderedComposite(), m_refs->paths())) updateRecordLabel();
}

void MainWindow::setRecording(bool on) {
    DocSession* s = current();
    if (!s) return;
    if (on && s->recDir.isEmpty()) m_recorder.start(s);
    s->recOn = on && !s->recDir.isEmpty();
    if (s->recOn) { s->recSignature.clear(); Recorder::remember(s->path, s->recDir); recordNow(); }
    updateRecordLabel();
}

void MainWindow::updateRecordLabel() {
    if (!m_stRec) return;
    const DocSession* s = current();
    const bool on = s && s->recOn;
    m_stRec->setVisible(s != nullptr);
    m_stRec->setText(on ? QString("%1 Recording  %2").arg(QChar(0x25CF)).arg(s->recCount) : QString("Not recording"));
    m_stRec->setStyleSheet(on ? "color: #ff5d6c;" : "");
}

bool MainWindow::exportRecording(const QString& target, QString* error) {
    DocSession* s = current();
    if (!s) return false;
    recordNow();
    QProgressDialog progress("Making the video...", "Cancel", 0, 1, this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(800);
    return writeMp4(Recorder::frames(s->recDir), target, error, [&](int done, int total) {
        progress.setMaximum(total);
        progress.setValue(done);
        return !progress.wasCanceled();
    });
}

void MainWindow::watchRecording() {
    DocSession* s = current();
    if (!s) return;
    recordNow();
    const QStringList pictures = Recorder::frames(s->recDir);
    if (pictures.isEmpty()) { statusBar()->showMessage("Nothing has been recorded for this picture yet", 4000); return; }
    RecordingDialog dlg(pictures, this);
    dlg.exec();
    if (dlg.exportWanted()) saveRecordingAsVideo();
    m_canvas->setFocus();
}

void MainWindow::saveRecordingAsVideo() {
    DocSession* s = current();
    if (!s) return;
    if (Recorder::frames(s->recDir).isEmpty()) { statusBar()->showMessage("Nothing has been recorded for this picture yet", 4000); return; }
    QString path = QFileDialog::getSaveFileName(this, "Save the recording",
        QDir(QStandardPaths::writableLocation(QStandardPaths::MoviesLocation)).filePath(s->title + " - recording.mp4"), "Video (*.mp4)");
    if (path.isEmpty()) return;
    if (!path.endsWith(".mp4", Qt::CaseInsensitive)) path += ".mp4";
    QString error;
    if (exportRecording(path, &error)) statusBar()->showMessage("Saved " + QDir::toNativeSeparators(path), 6000);
    else if (!error.isEmpty()) QMessageBox::warning(this, "Video not saved", error);
}
} // namespace wp
