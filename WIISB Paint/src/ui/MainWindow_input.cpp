// MainWindow: command registry, key router (hold modes, tap alternatives, ring), radial palette, tool switching.
#include "MainWindow.h"
#include "core/ProjectIO.h"
#include "ui/AppInfo.h"
#include <QAbstractSpinBox>
#include <QApplication>
#include <QComboBox>
#include <QCursor>
#include <QDateTime>
#include <QDockWidget>
#include <QFileDialog>
#include <QMessageBox>
#include <QInputDialog>
#include <QStatusBar>
#include <QKeyEvent>
#include <QKeySequenceEdit>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QStandardPaths>
#include <QTextEdit>
#include <QWheelEvent>
#include <cmath>

namespace wp {
bool MainWindow::runCommand(const QString& id) {
    auto it = m_cmd.find(id);
    if (it == m_cmd.end()) return false;
    it->second();
    return true;
}

void MainWindow::registerCommands() {
    AppState& st = AppState::I();
    auto& c = m_cmd;
    c["file.new"] = [this] {
        NewDocumentDialog dlg(this);
        if (dlg.exec() == QDialog::Accepted) newDocument(dlg.params());
        m_canvas->setFocus();
    };
    c["file.open"] = [this] {
        const QString p = QFileDialog::getOpenFileName(this, "Open", QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
                                                       "Projects and images (*." WP_PROJECT_EXT " *.png *.jpg *.jpeg *.bmp);;WIISB Paint project (*." WP_PROJECT_EXT ");;Images (*.png *.jpg *.jpeg *.bmp)");
        if (!p.isEmpty()) openFile(p);
        m_canvas->setFocus();
    };
    c["file.save"] = [this] { saveSession(current(), false); };
    c["file.savenew"] = [this] { saveAndNew(); };
    c["anim.on"] = [this] {
        if (!current()) return;
        m_dockAnim->show();
        if (current()->doc->animated()) { statusBar()->showMessage("This project is already an animation", 3000); return; }
        m_anim->turnOn(12);
    };
    c["anim.off"] = [this] {
        DocSession* s = current();
        if (!s || !s->doc->animated()) return;
        if (s->doc->frameCount() > 1 && !m_suppressPrompts &&
            QMessageBox::question(this, "Turn off animation", QString("Keep only frame %1 and remove the other %2 frames?\n\nYou can undo this.").arg(s->doc->currentFrame() + 1).arg(s->doc->frameCount() - 1)) != QMessageBox::Yes)
            return;
        m_anim->turnOff();
    };
    c["anim.new"] = [this] { if (current() && !current()->doc->animated()) m_anim->turnOn(12); m_dockAnim->show(); m_anim->newFrame(); };
    c["anim.dup"] = [this] { if (current() && current()->doc->animated()) m_anim->duplicateFrame(); };
    c["anim.delete"] = [this] { m_anim->deleteFrame(); };
    c["anim.prev"] = [this] { m_anim->step(-1); };
    c["anim.next"] = [this] { m_anim->step(+1); };
    c["anim.play"] = [this] { m_anim->togglePlay(); };
    c["anim.onion"] = [this] {
        DocSession* s = current();
        if (s && s->doc->animated()) m_anim->setOnion(!s->doc->onionSkin());
        else statusBar()->showMessage("Turn on animation first", 3000);
    };
    c["anim.fps"] = [this] {
        DocSession* s = current();
        if (!s) return;
        if (!s->doc->animated()) { statusBar()->showMessage("Turn on animation first", 3000); return; }
        bool ok = false;
        const int v = QInputDialog::getInt(this, "Frame rate", "Frames per second:", s->doc->fps(), kMinFps, kMaxFps, 1, &ok);
        if (ok) m_anim->setFps(v);
    };
    c["anim.export"] = [this] { exportAnimation(current()); };
    c["anim.video"] = [this] { importVideoDialog(); };
    c["anim.sound"] = [this] { addSoundDialog(-1); };
    c["file.saveas"] = [this] { saveSession(current(), true); };
    c["file.export"] = [this] { exportSession(current()); };
    c["file.close"] = [this] { if (m_cur >= 0) closeSession(m_cur, true); };
    c["edit.undo"] = [this] { m_recorder.forgetThumbnails(); m_anim->pause(); m_canvas->undo(); m_layers->refresh(); m_anim->reload(); updateStatus(); };
    c["edit.redo"] = [this] { m_recorder.forgetThumbnails(); m_anim->pause(); m_canvas->redo(); m_layers->refresh(); m_anim->reload(); updateStatus(); };
    c["edit.cut"] = [this] { copySelection(true); };
    c["edit.copy"] = [this] { copySelection(false); };
    c["edit.paste"] = [this] { pasteAsLayer(); };
    c["edit.clear"] = [this] { clearSelectionContents(); };
    c["edit.transform"] = [this] { runTransform(); };
    c["select.all"] = [this] { m_canvas->selectAll(); };
    c["select.none"] = [this] { m_canvas->deselect(); };
    c["select.invert"] = [this] { m_canvas->invertSelection(); };
    c["tool.brush"] = [&st] { st.setTool(st.lastPaintTool()); };
    c["tool.eraser"] = [this] { toggleEraser(); };
    c["tool.smudge"] = [&st] { st.setTool(Tool::Smudge); };
    c["tool.fill"] = [&st] { st.setTool(Tool::Fill); };
    c["tool.eyedrop"] = [this] { pickOnce(); };
    c["tool.lasso"] = [&st] { st.setTool(Tool::Lasso); };
    c["tool.lassofill"] = [&st] { st.setTool(Tool::LassoFill); };
    c["tool.selrect"] = [&st] { st.setTool(Tool::SelRect); };
    c["tool.selellipse"] = [&st] { st.setTool(Tool::SelEllipse); };
    c["tool.selcolour"] = [&st] { st.setTool(Tool::ColourSelect); };
    c["tool.text"] = [&st] { st.setTool(Tool::Text); };
    c["text.insert"] = [this] { insertTextAt(m_canvas->view().centerDoc); };
    c["view.mirror"] = [this] { m_canvas->toggleMirror(); };
    c["view.fit"] = [this] { m_canvas->fit(); };
    c["view.actual"] = [this] { m_canvas->actualPixels(); };
    c["view.rotreset"] = [this] { m_canvas->resetRotation(); };
    c["view.zoomin"] = [this] { m_canvas->zoomAt(m_canvas->cursorOrCentre(), 1.25); };
    c["view.zoomout"] = [this] { m_canvas->zoomAt(m_canvas->cursorOrCentre(), 0.8); };
    c["view.canvasonly"] = [this] { setCanvasOnly(!m_canvasOnly); };
    c["brush.bigger"] = [this] { changeBrushSize(+1); };
    c["brush.smaller"] = [this] { changeBrushSize(-1); };
    c["colour.swap"] = [&st] { st.swapColours(); };
    c["layer.new"] = [this] { m_layers->addLayer(); };
    c["layer.newclip"] = [this] { m_layers->addClipped(); };
    c["layer.duplicate"] = [this] { m_layers->duplicate(); };
    c["layer.mergedown"] = [this] { m_layers->mergeDown(); };
    c["layer.alphalock"] = [this] { m_layers->toggleAlphaLock(); };
    c["ui.escape"] = [this] {
        if (m_radial->isOpen()) { m_radial->dismiss(); return; }
        m_canvas->cancelInteraction();
    };
}

// ------------------------------------------------------------------------------ tools
void MainWindow::toggleEraser() {
    AppState& st = AppState::I();
    if (st.tool() == Tool::Erase) st.setTool(m_toolBeforeTemp == Tool::Erase ? Tool::Paint : m_toolBeforeTemp);
    else { m_toolBeforeTemp = st.tool(); st.setTool(Tool::Erase); }
}
void MainWindow::pickOnce() {
    AppState& st = AppState::I();
    if (st.tool() != Tool::Eyedrop) st.setReturnTool(st.tool());
    st.setTool(Tool::Eyedrop);
}
void MainWindow::restoreToolAfterPick() {
    AppState& st = AppState::I();
    Tool t = st.returnTool();
    if (t == Tool::Eyedrop) t = Tool::Paint;
    st.setTool(t);
}
void MainWindow::changeBrushSize(int steps) {
    AppState& st = AppState::I();
    double s = st.activeSize();
    for (int i = 0; i < std::abs(steps); ++i) {
        const double d = std::max(1.0, std::round(s * 0.08));
        s = steps > 0 ? s + d : s - d;
    }
    s = std::clamp(s, 1.0, 500.0);
    st.setActiveSize(s);
    m_canvas->toast(QString("Brush %1 px").arg(int(std::round(s))));
    m_canvas->showSizeFootprint(true);
    QTimer::singleShot(700, this, [this] { m_canvas->showSizeFootprint(false); });
}
void MainWindow::ringStep(const RingMode& m, int dir) {
    AppState& st = AppState::I();
    if (m.action == "brush_size") changeBrushSize(dir);
    else if (m.action == "zoom") m_canvas->zoomAt(m_canvas->cursorOrCentre(), std::pow(1.12, dir));
    else if (m.action == "rotate") { m_canvas->rotateBy(5.0 * dir); m_canvas->toast(QString("Rotation %1%2").arg(int(std::round(m_canvas->view().rotDeg))).arg(QChar(0x00B0))); }
    else if (m.action == "opacity") {
        const double o = std::clamp(st.opacity() + 0.05 * dir, 0.01, 1.0);
        st.setOpacity(o);
        m_canvas->toast(QString("Opacity %1%").arg(int(std::round(o * 100))));
    }
}

// ------------------------------------------------------------------------------ radial palette
void MainWindow::openRadial(const QPoint& g, bool fromHold) {
    if (!current()) return;
    m_canvas->setRadialOpen(true);
    InputRouter::instance()->cancelActive("radial opened");
    m_radial->openAt(g, fromHold);
}
void MainWindow::radialChosen(const QString& slot) {
    m_canvas->setRadialOpen(false);
    AppState& st = AppState::I();
    if (slot.startsWith("brush:")) {
        const QString id = slot.mid(6);
        const BrushPreset* b = st.brushes().find(id);
        if (!b) return;
        st.selectBrush(id);
        if (b->kind == BrushKind::Smudge) st.setTool(Tool::Smudge);
        else if (b->kind == BrushKind::Paint) st.setTool(Tool::Paint);
        m_canvas->toast(b->name);
    } else if (slot == "tool:erase") {
        if (st.tool() != Tool::Erase) { m_toolBeforeTemp = st.tool(); st.setTool(Tool::Erase); }
    } else if (slot.startsWith("tool:")) {
        const QString n = slot.mid(5);
        static const std::map<QString, Tool> map = {{"fill", Tool::Fill}, {"smudge", Tool::Smudge}, {"eyedrop", Tool::Eyedrop}, {"lasso", Tool::Lasso},
                                                    {"selrect", Tool::SelRect}, {"selellipse", Tool::SelEllipse}, {"wand", Tool::ColourSelect}, {"paint", Tool::Paint}};
        auto it = map.find(n);
        if (it != map.end()) {
            if (it->second == Tool::Eyedrop) pickOnce(); else st.setTool(it->second);
        }
    }
    m_canvas->setFocus();
}

// ------------------------------------------------------------------------------ key router
bool MainWindow::typingInTextField() const {
    QWidget* w = QApplication::focusWidget();
    if (!w) return false;
    if (qobject_cast<QLineEdit*>(w) || qobject_cast<QTextEdit*>(w) || qobject_cast<QPlainTextEdit*>(w) || qobject_cast<QAbstractSpinBox*>(w) || qobject_cast<QKeySequenceEdit*>(w))
        return true;
    if (auto* cb = qobject_cast<QComboBox*>(w)) return cb->isEditable();
    return false;
}

QString MainWindow::keyTextFor(QKeyEvent* e) const {
    const int k = e->key();
    switch (k) {
    case Qt::Key_Shift: return "Shift";
    case Qt::Key_Control: return "Ctrl";
    case Qt::Key_Alt: return "Alt";
    case Qt::Key_Meta: return "Meta";
    case 0: case Qt::Key_unknown: return QString();
    default: break;
    }
    const Qt::KeyboardModifiers m = e->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier);
    return QKeySequence(int(m) | k).toString(QKeySequence::PortableText);
}

bool MainWindow::handleHoldKey(QKeyEvent* e, bool press) {
    auto& sm = ShortcutMap::I();
    const QString txt = keyTextFor(e);
    auto matches = [&](const QString& id) {
        const auto ks = sm.keys(id);
        const QString bind = ks.isEmpty() ? QString() : ks[0].toString(QKeySequence::PortableText);
        if (!bind.isEmpty() && bind == txt) return true;
        return id == "hold.eyedrop" && e->key() == Qt::Key_Alt && (bind.isEmpty() || bind == "Alt");
    };
    const bool plain = !(e->modifiers() & (Qt::ControlModifier | Qt::MetaModifier));
    AppState& st = AppState::I();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (matches("hold.eyedrop")) {
        if (e->key() == Qt::Key_Alt) {                      // consumed so Windows does not move focus to the menu bar
            if (e->isAutoRepeat()) return true;
            m_altDown = press;
            m_canvas->setEyedropHeld(press);
            return true;
        }
    }
    if (!plain) return false;
    if (matches("hold.pan")) {
        if (e->isAutoRepeat()) return true;
        if (press) { m_panDown = true; m_panDownAt = now; m_canvas->setPanHeld(true); }
        else {
            m_panDown = false;
            m_canvas->setPanHeld(false);
            if (st.tapToPan && now - m_panDownAt < 250 && !m_canvas->interacting()) { m_panSticky = !m_panSticky; m_canvas->setPanSticky(m_panSticky); m_canvas->toast(m_panSticky ? "Pan mode on (tap Space to leave)" : "Pan mode off"); }
        }
        return true;
    }
    if (matches("hold.rotate")) {
        if (e->isAutoRepeat()) return true;
        m_rotDown = press;
        m_canvas->setRotateHeld(press);
        return true;
    }
    if (matches("hold.radial")) {
        if (e->isAutoRepeat()) return true;
        if (press) {
            if (m_radial->isOpen()) { m_radial->dismiss(); return true; }   // tap Q again closes
            m_radialKeyDown = true;
            m_radialDownAt = now;
            openRadial(QCursor::pos(), true);
        } else if (m_radialKeyDown) {
            m_radialKeyDown = false;
            if (m_radial->isOpen()) {
                if (now - m_radialDownAt < 220 && !st.tapToRadial) m_radial->dismiss();
                else m_radial->releaseHold();
            }
        }
        return true;
    }
    return false;
}

bool MainWindow::handleRing(QKeyEvent* e) {
    AppState& st = AppState::I();
    if (st.ringModes.isEmpty()) return false;
    const RingMode& m = st.ringModes[std::clamp(st.activeRingMode, 0, int(st.ringModes.size()) - 1)];
    const QString txt = keyTextFor(e);
    if (m.cw.kind == RingEvent::Key && !m.cw.key.isEmpty() && QKeySequence(m.cw.key, QKeySequence::PortableText) == QKeySequence(txt, QKeySequence::PortableText)) { ringStep(m, +1); return true; }
    if (m.ccw.kind == RingEvent::Key && !m.ccw.key.isEmpty() && QKeySequence(m.ccw.key, QKeySequence::PortableText) == QKeySequence(txt, QKeySequence::PortableText)) { ringStep(m, -1); return true; }
    return false;
}

bool MainWindow::handleWheel(QWheelEvent* e) {
    AppState& st = AppState::I();
    if (st.ringModes.isEmpty()) return false;
    const RingMode& m = st.ringModes[std::clamp(st.activeRingMode, 0, int(st.ringModes.size()) - 1)];
    const int dy = e->angleDelta().y();
    if (dy == 0) return false;
    const Qt::KeyboardModifiers mods = e->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier);
    const int sign = dy > 0 ? 1 : -1;
    const bool cw = m.cw.kind == RingEvent::Wheel && m.cw.wheelSign == sign && m.cw.mods == mods;
    const bool ccw = m.ccw.kind == RingEvent::Wheel && m.ccw.wheelSign == sign && m.ccw.mods == mods;
    if (!cw && !ccw) return false;
    // accumulate partial steps (smooth wheels send fractions of a notch); direction is relative to the taught sign
    const int steps = m_ringWheel.feed(dy);
    const int n = std::abs(steps);
    for (int i = 0; i < n; ++i) ringStep(m, cw ? +1 : -1);
    return true;
}

bool MainWindow::handleKey(QKeyEvent* e, bool press) {
    if (typingInTextField()) return false;
    if (handleHoldKey(e, press)) return true;
    if (!press) return false;
    const int k = e->key();
    if (k == Qt::Key_Return || k == Qt::Key_Enter) {
        if (m_canvas->fillPending()) { m_canvas->applyFillPending(); return true; }
        return false;
    }
    if (handleRing(e)) return true;
    const QString txt = keyTextFor(e);
    if (txt.isEmpty() || k == Qt::Key_Shift || k == Qt::Key_Control || k == Qt::Key_Meta) return false;
    const QString id = ShortcutMap::I().idForKey(QKeySequence(txt, QKeySequence::PortableText));
    if (id.isEmpty()) return false;
    if (id == "ui.escape") { runCommand(id); return true; }
    if (e->isAutoRepeat()) {
        static const QStringList repeatable = {"brush.bigger", "brush.smaller", "view.zoomin", "view.zoomout", "edit.undo", "edit.redo"};
        if (!repeatable.contains(id)) return true;
    }
    if (m_radial->isOpen() && id != "ui.escape") return true;
    return runCommand(id) || false;
}

bool MainWindow::eventFilter(QObject* o, QEvent* e) {
    switch (e->type()) {
    case QEvent::KeyPress:
    case QEvent::KeyRelease: {
        if (QApplication::activeModalWidget()) return false;
        if (m_start && m_start->isActive()) return false;     // the start menu handles its own keys
        QWidget* aw = QApplication::activeWindow();
        const bool ours = aw == this || aw == m_radial || (aw && qobject_cast<QDockWidget*>(aw)) || (m_radial && m_radial->isOpen());
        if (!ours) return false;
        auto* ke = static_cast<QKeyEvent*>(e);
        if (ke->isAutoRepeat() && e->type() == QEvent::KeyRelease) return QMainWindow::eventFilter(o, e);
        return handleKey(ke, e->type() == QEvent::KeyPress);
    }
    case QEvent::Wheel:
        if (o == m_canvas && !QApplication::activeModalWidget() && !(m_start && m_start->isActive())) return handleWheel(static_cast<QWheelEvent*>(e));
        break;
    default: break;
    }
    return QMainWindow::eventFilter(o, e);
}

void MainWindow::hardReleaseModes() {
    m_panDown = m_rotDown = m_altDown = m_radialKeyDown = false;
    m_canvas->setPanHeld(false);
    m_canvas->setRotateHeld(false);
    m_canvas->setEyedropHeld(false);
    m_ringWheel.reset();
    if (m_radial && m_radial->isOpen()) m_radial->dismiss();
    m_canvas->setRadialOpen(false);
    m_canvas->endInteractionSafely();
    if (InputRouter::instance()) InputRouter::instance()->cancelActive("focus lost");
}
} // namespace wp
