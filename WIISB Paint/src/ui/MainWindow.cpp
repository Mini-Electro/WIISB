#include "MainWindow.h"
#include <QDesktopServices>
#include <QFileInfo>
#include <QProcess>
#include <QUrl>
#include "ui/AppInfo.h"
#include "ui/Icons.h"
#include "ui/TabletDialog.h"
#include <QApplication>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QFileDialog>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeySequenceEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QStatusBar>
#include <QTableWidget>
#include <QHeaderView>
#include <QTextBrowser>
#include <QVBoxLayout>
#include <QWidgetAction>

namespace wp {
// ---------------------------------------------------------------------------------------------
MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    setWindowTitle(WP_APP_NAME);
    setWindowIcon(appIcon());
    setDockNestingEnabled(true);
    setAnimated(false);
    AppState& st = AppState::I();

    auto* central = new QWidget;
    auto* cl = new QVBoxLayout(central);
    cl->setContentsMargins(0, 0, 0, 0);
    cl->setSpacing(0);
    m_tabs = new QTabBar;
    m_tabs->setTabsClosable(true);
    m_tabs->setMovable(true);
    m_tabs->setExpanding(false);
    m_tabs->setDocumentMode(true);
    m_tabs->setDrawBase(false);
    m_tabs->setFocusPolicy(Qt::NoFocus);
    cl->addWidget(m_tabs);
    m_canvas = new CanvasView;
    cl->addWidget(m_canvas, 1);
    setCentralWidget(central);

    m_radial = new RadialPalette(this);

    buildContextStrip();
    buildToolStrip();
    buildDocks();
    buildStatusBar();
    registerCommands();
    buildMenus();
    applyTheme();
    applyHandedness();
    buildStartScreen();

    // --- wiring
    connect(m_tabs, &QTabBar::currentChanged, this, [this](int i) { if (!m_loadingState) setCurrentIndex(i); });
    connect(m_tabs, &QTabBar::tabCloseRequested, this, [this](int i) { closeSession(i, true); });
    connect(m_tabs, &QTabBar::tabMoved, this, [this](int from, int to) {
        if (from < 0 || to < 0 || from >= int(m_docs.size()) || to >= int(m_docs.size())) return;
        std::swap(m_docs[from], m_docs[to]);
        m_cur = m_tabs->currentIndex();
    });
    connect(m_canvas, &CanvasView::viewChanged, this, [this] { updateStatus(); });
    connect(m_canvas, &CanvasView::documentEdited, this, [this](const QString& w) { onEdited(w); });
    connect(m_canvas, &CanvasView::textRequested, this, [this](const QPointF& at) { m_canvas->cancelInteraction(); insertTextAt(at); }, Qt::QueuedConnection);
    m_recTimer.setInterval(800);
    connect(&m_recTimer, &QTimer::timeout, this, [this] { recordNow(); });
    m_recTimer.start();
    connect(m_canvas, &CanvasView::colourPicked, this, [](const QColor& c) { AppState::I().setFg(c, true); });
    connect(m_canvas, &CanvasView::toolRestoreRequested, this, [this] { restoreToolAfterPick(); });
    connect(m_canvas, &CanvasView::radialRequested, this, [this](const QPoint& g, bool hold) {
        if (g.x() == -1 && g.y() == -1 && hold) { if (m_radial->isOpen()) m_radial->releaseHold(); }
        else openRadial(g, hold);
    });
    connect(m_canvas, &CanvasView::pressureChanged, this, [this](float raw, float adj, bool contact) {
        if (contact) m_stPressure->setText(QString("Pressure %1%").arg(int(adj * 100 + 0.5f)));
        else m_stPressure->setText("");
        Q_UNUSED(raw);
    });
    connect(m_radial, &RadialPalette::closedWith, this, [this](const QString& slot) { radialChosen(slot); });
    connect(m_layers, &LayerPanel::layersEdited, this, [this](const QString& what) {
        m_canvas->invalidateAll();
        onEdited(what);
    });
    connect(m_layers, &LayerPanel::activeChanged, this, [this] { updateStatus(); m_canvas->update(); m_anim->refresh(); });
    // --- animation
    connect(m_anim, &AnimationPanel::frameSwitched, this, [this] { m_canvas->invalidateAll(); m_layers->refresh(); updateStatus(); });
    connect(m_anim, &AnimationPanel::structureEdited, this, [this](const QString& what) {
        m_canvas->invalidateAll();
        onEdited(what);
        if (current() && current()->doc && current()->doc->animated()) m_dockAnim->show();
    });
    connect(m_anim, &AnimationPanel::settingsEdited, this, [this] {
        m_canvas->invalidateAll();      // onion skin on/off
        updateTitle(); updateTabs(); updateStatus();
    });
    connect(m_anim, &AnimationPanel::playbackChanged, this, [this](bool on) { m_canvas->setPlaybackLock(on); updateStatus(); });
    connect(m_anim, &AnimationPanel::playbackImage, this, [this](const QImage& img) { m_canvas->showImage(img); updateStatus(); });
    connect(m_anim, &AnimationPanel::exportRequested, this, [this] { exportAnimation(current()); });
    connect(m_anim, &AnimationPanel::importVideoRequested, this, [this] { importVideoDialog(); });
    connect(m_anim, &AnimationPanel::addSoundRequested, this, [this](int frame) { addSoundDialog(frame); });
    connect(m_canvas, &CanvasView::playbackInterrupted, this, [this] { m_anim->pause(); });
    connect(&st, &AppState::toolChanged, this, [this] { updateToolButtons(); updateContext(); m_canvas->update(); });
    connect(&st, &AppState::brushChanged, this, [this] {
        m_sizeSlider->setValue(AppState::I().activeSize());
        updateContext();
        m_canvas->update();
    });
    connect(&st, &AppState::sizeChanged, this, [this] { m_sizeSlider->setValue(AppState::I().activeSize()); m_canvas->update(); });
    connect(&st, &AppState::opacityChanged, this, [this] { m_opSlider->setValue(AppState::I().opacity() * 100.0); });
    connect(&st, &AppState::themeChanged, this, [this] { applyTheme(); });
    connect(&st, &AppState::settingsChanged, this, [this] { applyTheme(); });
    connect(&st, &AppState::tabletChanged, this, [this] { applyHandedness(); m_canvas->update(); });
    connect(InputRouter::instance(), &InputRouter::statusChanged, this, [this] { updateStatus(); });
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState s) {
        if (s != Qt::ApplicationActive) hardReleaseModes();
    });
    qApp->installEventFilter(this);

    m_autoSnap.setInterval(45 * 1000);
    connect(&m_autoSnap, &QTimer::timeout, this, [this] { snapshotRecoveryNow(); });
    m_autoSnap.start();

    restoreWindowState();
    updateToolButtons();
    updateContext();
    updateStatus();
    m_canvas->setFocus();
    resize(1500, 900);
}

MainWindow::~MainWindow() {
    m_canvas->setSession(nullptr);
    qApp->removeEventFilter(this);
}

DocSession* MainWindow::current() const { return (m_cur >= 0 && m_cur < int(m_docs.size())) ? m_docs[m_cur].get() : nullptr; }

// ---------------------------------------------------------------------------------------------
void MainWindow::buildToolStrip() {
    m_toolStrip = new QToolBar("Tools");
    m_toolStrip->setObjectName("toolStrip");
    m_toolStrip->setOrientation(Qt::Vertical);
    m_toolStrip->setMovable(false);
    m_toolStrip->setFloatable(false);
    auto* box = new QWidget;
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(4, 4, 4, 4);
    v->setSpacing(4);
    auto* grid = new QGridLayout;
    grid->setSpacing(3);
    struct T { Tool t; const char* icon; const char* tip; const char* cmd; };
    const T tools[] = {
        {Tool::Paint, "brush", "Brush", "tool.brush"},       {Tool::Erase, "eraser", "Eraser", "tool.eraser"},
        {Tool::Smudge, "smudge", "Smudge / blender", "tool.smudge"}, {Tool::Fill, "fill", "Fill", "tool.fill"},
        {Tool::Eyedrop, "eyedrop", "Eyedropper", "tool.eyedrop"},   {Tool::ColourSelect, "wand", "Colour select", "tool.selcolour"},
        {Tool::SelRect, "selrect", "Rectangle select", "tool.selrect"}, {Tool::SelEllipse, "selellipse", "Ellipse select", "tool.selellipse"},
        {Tool::Lasso, "lasso", "Lasso select", "tool.lasso"},   {Tool::LassoFill, "lassofill", "Lasso fill", "tool.lassofill"},
        {Tool::Text, "text", "Text", "tool.text"},
    };
    const Theme th = AppState::I().theme();
    int i = 0;
    for (const T& t : tools) {
        auto* b = new QToolButton;
        b->setCheckable(true);
        b->setAutoRaise(true);
        b->setFocusPolicy(Qt::NoFocus);
        b->setIcon(makeIcon(t.icon, th.text, th.accent));
        b->setIconSize(QSize(22, 22));
        b->setFixedSize(36, 36);
        b->setProperty("cmd", t.cmd);
        b->setProperty("tipBase", t.tip);
        const Tool tool = t.t;
        connect(b, &QToolButton::clicked, this, [this, tool] {
            AppState::I().setReturnTool(tool);
            AppState::I().setTool(tool);
            m_canvas->setFocus();
        });
        grid->addWidget(b, i / 2, i % 2);
        m_toolBtn[t.t] = b;
        ++i;
    }
    v->addLayout(grid);
    // undo / redo
    auto* ur = new QHBoxLayout;
    ur->setSpacing(3);
    auto mk = [&](const char* icon, const char* tip, const char* cmd) {
        auto* b = new QToolButton;
        b->setAutoRaise(true);
        b->setFocusPolicy(Qt::NoFocus);
        b->setIcon(makeIcon(icon, th.text, th.accent));
        b->setProperty("iconName", icon);
        b->setIconSize(QSize(20, 20));
        b->setFixedSize(36, 30);
        b->setToolTip(tip);
        const QString id = cmd;
        connect(b, &QToolButton::clicked, this, [this, id] { runCommand(id); m_canvas->setFocus(); });
        ur->addWidget(b);
    };
    mk("undo", "Undo", "edit.undo");
    mk("redo", "Redo", "edit.redo");
    v->addLayout(ur);
    // size + opacity
    auto* sl = new QHBoxLayout;
    sl->setSpacing(2);
    m_sizeSlider = new VSlider("Size");
    m_sizeSlider->setRange(1, 500, true);
    m_sizeSlider->setSuffix("");
    m_sizeSlider->setMinimumHeight(170);
    m_sizeSlider->setFixedWidth(38);
    m_opSlider = new VSlider("Opac.");
    m_opSlider->setRange(1, 100, false);
    m_opSlider->setSuffix("%");
    m_opSlider->setValue(100);
    m_opSlider->setMinimumHeight(170);
    m_opSlider->setFixedWidth(38);
    sl->addWidget(m_sizeSlider);
    sl->addWidget(m_opSlider);
    v->addLayout(sl, 1);
    m_toolStrip->addWidget(box);
    addToolBar(Qt::LeftToolBarArea, m_toolStrip);
    m_sizeSlider->setValue(AppState::I().activeSize());
    m_opSlider->setValue(AppState::I().opacity() * 100.0);
    connect(m_sizeSlider, &VSlider::valueChanged, this, [](double v2) { AppState::I().setActiveSize(v2); });
    connect(m_sizeSlider, &VSlider::dragging, this, [this](bool on) { m_canvas->showSizeFootprint(on); });
    connect(m_opSlider, &VSlider::valueChanged, this, [](double v2) { AppState::I().setOpacity(v2 / 100.0); });
}

void MainWindow::buildContextStrip() {
    m_context = new QToolBar("Context");
    m_context->setObjectName("contextStrip");
    m_context->setMovable(false);
    m_context->setFloatable(false);
    m_ctxStack = new QStackedWidget;
    auto page = [&](std::function<void(QHBoxLayout*)> fill) {
        auto* w = new QWidget;
        auto* l = new QHBoxLayout(w);
        l->setContentsMargins(6, 2, 6, 2);
        l->setSpacing(8);
        fill(l);
        l->addStretch(1);
        m_ctxStack->addWidget(w);
    };
    // 0: paint / smudge / erase
    page([&](QHBoxLayout* l) {
        m_brushName = new QLabel;
        l->addWidget(m_brushName);
        l->addWidget(new QLabel("Stabiliser"));
        m_stabSpin = new QSpinBox;
        m_stabSpin->setRange(-1, 100);
        m_stabSpin->setSpecialValueText("Brush default");
        m_stabSpin->setToolTip("0 = raw pen motion. Higher values smooth the line but add a little lag.");
        l->addWidget(m_stabSpin);
        m_shapeHold = new QCheckBox("Hold to straighten shapes");
        m_shapeHold->setToolTip("Pause at the end of a stroke to turn it into a line, arc, ellipse or rectangle");
        l->addWidget(m_shapeHold);
        m_eraseWith = new QCheckBox("Erase with current brush");
        m_eraseWith->setToolTip("The eraser uses the active brush's tip and texture");
        l->addWidget(m_eraseWith);
    });
    // 1: fill
    page([&](QHBoxLayout* l) {
        l->addWidget(new QLabel("Fill by"));
        m_fillSrc = new QComboBox;
        m_fillSrc->addItems({"Current layer", "Everything visible", "Marked boundary layers"});
        m_fillSrc->setToolTip("Which pixels decide where the fill stops. Mark an ink layer with 'Ref' in the Layers panel to use it as the boundary.");
        l->addWidget(m_fillSrc);
        l->addWidget(new QLabel("Tolerance"));
        m_tolSpin = new QSpinBox; m_tolSpin->setRange(0, 255);
        l->addWidget(m_tolSpin);
        l->addWidget(new QLabel("Close gaps"));
        m_gapSpin = new QSpinBox; m_gapSpin->setRange(0, 40); m_gapSpin->setSuffix(" px");
        m_gapSpin->setToolTip("Bridge gaps in the boundary up to this size");
        l->addWidget(m_gapSpin);
        l->addWidget(new QLabel("Expand"));
        m_expandSpin = new QSpinBox; m_expandSpin->setRange(0, 20); m_expandSpin->setSuffix(" px");
        m_expandSpin->setToolTip("Grow the fill under the lines so no light fringe shows");
        l->addWidget(m_expandSpin);
        auto* hint = new QLabel("Click to fill. Drag sideways to adjust tolerance live.");
        hint->setObjectName("dim");
        l->addWidget(hint);
    });
    // 2: selection
    page([&](QHBoxLayout* l) {
        l->addWidget(new QLabel("Mode"));
        m_selOp = new QComboBox;
        m_selOp->addItems({"Replace", "Add", "Subtract", "Intersect"});
        l->addWidget(m_selOp);
        l->addWidget(new QLabel("Feather"));
        m_featherSpin = new QDoubleSpinBox; m_featherSpin->setRange(0, 200); m_featherSpin->setSuffix(" px");
        l->addWidget(m_featherSpin);
        for (auto [text, cmd] : std::initializer_list<std::pair<const char*, const char*>>{{"Select all", "select.all"}, {"Deselect", "select.none"}, {"Invert", "select.invert"}}) {
            auto* b = new QPushButton(text);
            b->setFocusPolicy(Qt::NoFocus);
            const QString id = cmd;
            connect(b, &QPushButton::clicked, this, [this, id] { runCommand(id); });
            l->addWidget(b);
        }
    });
    // 3: eyedropper
    page([&](QHBoxLayout* l) {
        l->addWidget(new QLabel("Sample from"));
        m_sampleSrc = new QComboBox;
        m_sampleSrc->addItems({"Current layer", "Everything visible"});
        l->addWidget(m_sampleSrc);
        auto* h = new QLabel("Click to pick a colour, then the previous tool returns. Hold Alt for a quick pick.");
        h->setObjectName("dim");
        l->addWidget(h);
    });
    // 4: text
    page([&](QHBoxLayout* l) {
        auto* h = new QLabel("Click the picture to write there. Each piece of text gets its own layer; move it with Transform.");
        h->setObjectName("dim");
        l->addWidget(h);
    });
    m_context->addWidget(m_ctxStack);
    addToolBar(Qt::TopToolBarArea, m_context);

    auto& st = AppState::I();
    m_stabSpin->setValue(int(st.stabilisation()));
    m_shapeHold->setChecked(st.shapeHold);
    m_eraseWith->setChecked(st.eraseWithCurrentBrush());
    m_fillSrc->setCurrentIndex(int(st.fillSource));
    m_tolSpin->setValue(st.fillOpts.tolerance);
    m_gapSpin->setValue(st.fillOpts.gapClose);
    m_expandSpin->setValue(st.fillOpts.expand);
    m_selOp->setCurrentIndex(int(st.selOp));
    m_featherSpin->setValue(st.selFeather);
    m_sampleSrc->setCurrentIndex(int(st.sampling));
    connect(m_stabSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, [](int v) { AppState::I().setStabilisation(v); });
    connect(m_shapeHold, &QCheckBox::toggled, this, [](bool b) { AppState::I().shapeHold = b; });
    connect(m_eraseWith, &QCheckBox::toggled, this, [](bool b) { AppState::I().setEraseWithCurrentBrush(b); });
    connect(m_fillSrc, QOverload<int>::of(&QComboBox::activated), this, [](int i) { AppState::I().fillSource = FillSource(i); });
    connect(m_tolSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, [](int v) { AppState::I().fillOpts.tolerance = v; });
    connect(m_gapSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, [](int v) { AppState::I().fillOpts.gapClose = v; });
    connect(m_expandSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, [](int v) { AppState::I().fillOpts.expand = v; });
    connect(m_selOp, QOverload<int>::of(&QComboBox::activated), this, [](int i) { AppState::I().selOp = sel::Op(i); });
    connect(m_featherSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [](double v) { AppState::I().selFeather = v; });
    connect(m_sampleSrc, QOverload<int>::of(&QComboBox::activated), this, [](int i) { AppState::I().sampling = SamplingSource(i); });
}

void MainWindow::updateContext() {
    const Tool t = AppState::I().tool();
    int page = 0;
    switch (t) {
    case Tool::Fill: page = 1; break;
    case Tool::SelRect: case Tool::SelEllipse: case Tool::Lasso: case Tool::ColourSelect: case Tool::LassoFill: page = 2; break;
    case Tool::Eyedrop: page = 3; break;
    case Tool::Text: page = 4; break;
    default: page = 0; break;
    }
    m_ctxStack->setCurrentIndex(page);
    m_brushName->setText(QString("<b>%1</b>").arg(AppState::I().currentBrush().name));
    m_stabSpin->blockSignals(true);
    m_stabSpin->setValue(int(AppState::I().stabilisation()));
    m_stabSpin->blockSignals(false);
}

void MainWindow::updateToolButtons() {
    const Tool cur = AppState::I().tool();
    const Theme th = AppState::I().theme();
    (void)th;
    for (auto& [t, b] : m_toolBtn) {
        b->setChecked(t == cur);
        const QString id = b->property("cmd").toString();
        b->setToolTip(QString("%1 (%2)").arg(b->property("tipBase").toString(), ShortcutMap::I().keyText(id)));
    }
    m_sizeSlider->setValue(AppState::I().activeSize());
}

void MainWindow::buildDocks() {
    auto mk = [&](const QString& title, const QString& name, QWidget* w) {
        auto* d = new QDockWidget(title);
        d->setObjectName(name);
        d->setWidget(w);
        d->setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable | QDockWidget::DockWidgetClosable);
        return d;
    };
    m_colourPanel = new ColourPanel;
    m_brushPanel = new BrushPanel;
    m_layers = new LayerPanel;
    m_refs = new ReferencePanel;
    m_dockColour = mk("Colour", "dockColour", m_colourPanel);
    m_dockBrush = mk("Brushes", "dockBrushes", m_brushPanel);
    m_dockLayers = mk("Layers", "dockLayers", m_layers);
    m_dockRefs = mk("Reference", "dockReference", m_refs);
    m_dockColour->setMinimumWidth(250);
    m_dockBrush->setMinimumWidth(250);
    m_dockLayers->setMinimumWidth(250);
    m_dockRefs->setMinimumWidth(250);
    connect(m_refs, &ReferencePanel::previewRequested, this, &MainWindow::showReferencePreview);
    connect(m_refs, &ReferencePanel::backgroundChanged, this, [this] { m_canvas->update(); });
    connect(m_refs, &ReferencePanel::colourSampled, this, [](const QColor& c) { AppState::I().setFg(c, true); });
    m_anim = new AnimationPanel;
    m_dockAnim = mk("Timeline", "dockTimeline", m_anim);
    m_dockAnim->setMinimumHeight(150);
    addDockWidget(Qt::BottomDockWidgetArea, m_dockAnim);
    m_dockAnim->hide();     // appears when a project is an animation
    addDockWidget(Qt::RightDockWidgetArea, m_dockColour);
    addDockWidget(Qt::RightDockWidgetArea, m_dockBrush);
    addDockWidget(Qt::RightDockWidgetArea, m_dockLayers);
    addDockWidget(Qt::LeftDockWidgetArea, m_dockRefs);      // its own side of the window, so it doesn't squeeze the others
    resizeDocks({m_dockColour, m_dockBrush, m_dockLayers}, {250, 200, 260}, Qt::Vertical);
    resizeDocks({m_dockColour}, {290}, Qt::Horizontal);
    m_dockRefs->hide();   // opt-in: most sessions draw without a reference
    m_brushPanel->refresh();
}

void MainWindow::buildStatusBar() {
    auto mkLabel = [&](int minW) {
        auto* l = new QLabel;
        l->setMinimumWidth(minW);
        return l;
    };
    m_stFrame = mkLabel(0);
    m_stInput = mkLabel(260);
    m_stPressure = mkLabel(90);
    m_stLayer = mkLabel(160);
    m_stZoom = mkLabel(60);
    m_stRot = mkLabel(70);
    m_stSave = mkLabel(160);
    statusBar()->setSizeGripEnabled(false);
    statusBar()->addWidget(m_stInput, 1);
    m_stRec = new QToolButton;
    m_stRec->setAutoRaise(true);
    m_stRec->setFocusPolicy(Qt::NoFocus);
    m_stRec->setToolTip("Recording of how this picture is made. Click to pause or continue.");
    connect(m_stRec, &QToolButton::clicked, this, [this] { setRecording(!(current() && current()->recOn)); m_canvas->setFocus(); });
    statusBar()->addPermanentWidget(m_stRec);
    statusBar()->addPermanentWidget(m_stFrame);
    statusBar()->addPermanentWidget(m_stPressure);
    statusBar()->addPermanentWidget(m_stLayer);
    const Theme th = AppState::I().theme();
    auto btn = [&](const char* icon, const char* tip, const char* cmd) {
        auto* b = new QToolButton;
        b->setAutoRaise(true);
        b->setFocusPolicy(Qt::NoFocus);
        b->setIcon(makeIcon(icon, th.text, th.accent));
        b->setProperty("iconName", icon);
        b->setToolTip(tip);
        const QString id = cmd;
        connect(b, &QToolButton::clicked, this, [this, id] { runCommand(id); m_canvas->setFocus(); });
        statusBar()->addPermanentWidget(b);
    };
    btn("fit", "Fit artwork (0)", "view.fit");
    statusBar()->addPermanentWidget(m_stZoom);
    btn("rotate", "Reset rotation (Shift+R)", "view.rotreset");
    statusBar()->addPermanentWidget(m_stRot);
    btn("mirror", "Mirror the view (M) - view only, the artwork is not changed", "view.mirror");
    statusBar()->addPermanentWidget(m_stSave);
}

void MainWindow::updateStatus() {
    DocSession* s = current();
    const InputStatus& is = InputRouter::instance()->status();
    QString in;
    if (!AppState::I().tablet.usesTablet()) in = "Mouse (pen tablet is off)";
    else if (!is.sawPen) in = is.sawMouseOnly ? "Waiting for pen input (mouse seen)" : "Waiting for pen input";
    else in = QString("Pen: %1").arg(apiName(is.lastApi));
    m_stInput->setText(in);
    if (s && s->doc) {
        const Layer* l = s->doc->active();
        if (s->doc->animated()) {
            const int cur = m_anim->playing() ? m_anim->playFrame() : s->doc->currentFrame();
            m_stFrame->setText(QString("Frame %1/%2, %3 fps").arg(cur + 1).arg(s->doc->frameCount()).arg(s->doc->fps()));
        } else m_stFrame->clear();
        m_stLayer->setText(l ? QString("Layer: %1%2").arg(l->name, s->doc->editMask() && l->hasMask ? " (mask)" : "") : "No layer");
        m_stZoom->setText(QString("%1%").arg(int(m_canvas->zoomPercent() + 0.5)));
        const ViewState& v = m_canvas->view();
        m_stRot->setText(QString("%1%2").arg(int(std::round(v.rotDeg))).arg(QChar(0x00B0)) + (v.mirror ? " M" : ""));
        if (s->dirty) m_stSave->setText("Unsaved changes");
        else if (!s->path.isEmpty()) m_stSave->setText("Saved " + (s->lastSaved.isValid() ? s->lastSaved.toString("hh:mm") : QString()));
        else m_stSave->setText("Not saved yet");
    } else {
        m_stFrame->clear(); m_stLayer->clear(); m_stZoom->clear(); m_stRot->clear(); m_stSave->clear();
    }
}

void MainWindow::applyTheme() {
    AppState& st = AppState::I();
    qApp->setStyleSheet(buildStyleSheet(st.theme(), st.uiScale()));
    const Theme th = st.theme();
    for (auto& [t, b] : m_toolBtn) {
        static const std::map<Tool, const char*> icons = {{Tool::Paint, "brush"}, {Tool::Erase, "eraser"}, {Tool::Smudge, "smudge"}, {Tool::Fill, "fill"},
            {Tool::Eyedrop, "eyedrop"}, {Tool::ColourSelect, "wand"}, {Tool::SelRect, "selrect"}, {Tool::SelEllipse, "selellipse"},
            {Tool::Lasso, "lasso"}, {Tool::LassoFill, "lassofill"}};
        auto it = icons.find(t);
        if (it != icons.end()) b->setIcon(makeIcon(it->second, th.text, th.accent));
    }
    for (QWidget* w : QApplication::allWidgets())
        if (auto* tb = qobject_cast<QToolButton*>(w)) {
            const QVariant n = tb->property("iconName");
            if (n.isValid()) tb->setIcon(makeIcon(n.toString(), th.text, th.accent));
        }
    m_canvas->update();
    m_layers->list()->invalidateThumbs(-1);
    m_brushPanel->refresh();
}

void MainWindow::applyHandedness() {
    const bool left = AppState::I().tablet.leftHanded;
    if (m_leftApplied == left && m_leftApplied == false && !m_firstShown) { /* initial layout already right-handed */ }
    if (left == m_leftApplied && m_firstShown) return;
    m_leftApplied = left;
    removeToolBar(m_toolStrip);
    addToolBar(left ? Qt::RightToolBarArea : Qt::LeftToolBarArea, m_toolStrip);
    m_toolStrip->show();
    const bool refsWereVisible = m_dockRefs->isVisible();
    for (QDockWidget* d : {m_dockColour, m_dockBrush, m_dockLayers, m_dockRefs}) removeDockWidget(d);
    const auto area = left ? Qt::LeftDockWidgetArea : Qt::RightDockWidgetArea;
    addDockWidget(area, m_dockColour);
    addDockWidget(area, m_dockBrush);
    addDockWidget(area, m_dockLayers);
    addDockWidget(left ? Qt::RightDockWidgetArea : Qt::LeftDockWidgetArea, m_dockRefs);
    for (QDockWidget* d : {m_dockColour, m_dockBrush, m_dockLayers}) d->show();
    m_dockRefs->setVisible(refsWereVisible);
    resizeDocks({m_dockColour, m_dockBrush, m_dockLayers}, {250, 200, 260}, Qt::Vertical);
}

void MainWindow::applyWorkspace(const QString& name) {
    if (name == "Sketch") {
        m_dockColour->show(); m_dockBrush->show(); m_dockLayers->show();
        resizeDocks({m_dockColour, m_dockBrush, m_dockLayers}, {300, 260, 300}, Qt::Vertical);
    } else if (name == "Colour") {
        m_dockColour->show(); m_dockBrush->hide(); m_dockLayers->show();
        resizeDocks({m_dockColour, m_dockLayers}, {420, 320}, Qt::Vertical);
    } else if (name == "Minimal") {
        m_dockColour->hide(); m_dockBrush->hide(); m_dockLayers->show();
    }
    statusBar()->showMessage("Workspace: " + name + " (panels only - your brushes, colours and layers are shared by every workspace)", 4000);
}

void MainWindow::setCanvasOnly(bool on) {
    if (on == m_canvasOnly) return;
    if (on) {
        m_layoutBeforeCanvasOnly = saveState();
        m_canvasOnly = true;
        for (QDockWidget* d : {m_dockColour, m_dockBrush, m_dockLayers, m_dockAnim, m_dockRefs}) d->hide();
        m_toolStrip->hide();
        m_context->hide();
        m_tabs->hide();
        statusBar()->hide();
        menuBar()->hide();
    } else {
        m_canvasOnly = false;
        menuBar()->show();
        statusBar()->show();
        m_tabs->show();
        m_context->show();
        m_toolStrip->show();
        restoreState(m_layoutBeforeCanvasOnly);
        for (QDockWidget* d : {m_dockColour, m_dockBrush, m_dockLayers}) (void)d;
    }
    m_canvas->setCanvasOnly(on);
    m_canvas->setFocus();
    m_canvas->toast(on ? "Canvas only - Tab to bring the panels back" : "Panels restored");
}

void MainWindow::saveWindowState() {
    QSettings& s = AppState::I().settings();
    s.setValue("win/geometry", saveGeometry());
    s.setValue("win/state", m_canvasOnly ? m_layoutBeforeCanvasOnly : saveState());
}
void MainWindow::restoreWindowState() {
    QSettings& s = AppState::I().settings();
    m_loadingState = true;
    if (s.contains("win/geometry")) restoreGeometry(s.value("win/geometry").toByteArray());
    if (s.contains("win/state")) restoreState(s.value("win/state").toByteArray());
    m_loadingState = false;
}

void MainWindow::showEvent(QShowEvent* e) {
    QMainWindow::showEvent(e);
    if (m_firstShown) return;
    m_firstShown = true;
    QTimer::singleShot(0, this, [this] {
        applyHandedness();
        if (m_start->isActive()) m_start->setFocus(); else m_canvas->setFocus();
    });
}
void MainWindow::changeEvent(QEvent* e) {
    QMainWindow::changeEvent(e);
    if (e->type() == QEvent::ActivationChange && !isActiveWindow()) hardReleaseModes();
}

// ---------------------------------------------------------------------------------------------
void MainWindow::showTabletSettings(int page) {
    // The start menu blocks the pen so it can't draw underneath; the dialog's scratch pad needs it.
    InputRouter* r = InputRouter::instance();
    const bool blocked = r && r->blocked();
    if (r) r->setBlocked(false);
    TabletDialog dlg(this, page);
    dlg.exec();
    if (r) r->setBlocked(blocked);
    updateStatus();
    if (m_start->isActive()) m_start->setFocus(); else m_canvas->setFocus();
}

void MainWindow::setUsesTablet(bool on) {
    TabletConfig c = AppState::I().tablet;
    c.setUsesTablet(on);
    c.askedUse = true;
    AppState::I().setTablet(c);
    AppState::I().save();
    updateStatus();
}

void MainWindow::askAboutTablet() {
    if (AppState::I().tablet.askedUse) return;
    QMessageBox box(this);
    box.setObjectName("tabletQuestion");
    box.setWindowTitle("Welcome to " WP_APP_NAME);
    box.setText("<b>Do you draw with a pen tablet?</b>");
    box.setInformativeText("Without one, everything works with a mouse or touchpad.\nYou can change this at any time under Settings > Use a pen tablet.");
    auto* yes = box.addButton("Yes, set it up", QMessageBox::AcceptRole);
    auto* no = box.addButton("No, I use a mouse", QMessageBox::NoRole);
    auto* later = box.addButton("Ask me later", QMessageBox::RejectRole);
    no->setObjectName("noTablet");
    box.setEscapeButton(later);
    box.setDefaultButton(yes);
    box.exec();
    if (box.clickedButton() == yes) { setUsesTablet(true); showTabletSettings(1); }
    else if (box.clickedButton() == no) setUsesTablet(false);
    if (m_start->isActive()) m_start->setFocus(); else m_canvas->setFocus();
}

void MainWindow::showShortcuts() {
    QDialog dlg(this);
    dlg.setWindowTitle("Keyboard shortcuts");
    dlg.resize(640, 640);
    auto* l = new QVBoxLayout(&dlg);
    auto* note = new QLabel("Click a key box and press the new shortcut. The same shortcuts work for every workspace and for tablet express keys that send keystrokes. Conflicts are refused.");
    note->setWordWrap(true);
    l->addWidget(note);
    auto* table = new QTableWidget;
    const auto& defs = ShortcutMap::I().defs();
    table->setColumnCount(3);
    table->setHorizontalHeaderLabels({"Command", "Category", "Shortcut"});
    table->setRowCount(defs.size());
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table->verticalHeader()->hide();
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    for (int i = 0; i < defs.size(); ++i) {
        table->setItem(i, 0, new QTableWidgetItem(defs[i].text));
        table->setItem(i, 1, new QTableWidgetItem(defs[i].category));
        auto* ed = new QKeySequenceEdit(ShortcutMap::I().keys(defs[i].id).value(0));
        ed->setMaximumSequenceLength(1);
        table->setCellWidget(i, 2, ed);
        const QString id = defs[i].id;
        connect(ed, &QKeySequenceEdit::editingFinished, &dlg, [this, ed, id, &dlg] {
            const QKeySequence ks = ed->keySequence();
            if (ks.isEmpty()) { ShortcutMap::I().setKeys(id, {}); refreshActionTexts(); return; }
            const QString clash = ShortcutMap::I().conflictFor(ks, id);
            if (!clash.isEmpty()) {
                QMessageBox::warning(&dlg, "Shortcut in use", QString("%1 is already used by \"%2\". Choose another key.").arg(ks.toString(QKeySequence::NativeText), clash));
                ed->setKeySequence(ShortcutMap::I().keys(id).value(0));
                return;
            }
            ShortcutMap::I().setKeys(id, {ks});
            refreshActionTexts();
        });
    }
    l->addWidget(table, 1);
    auto* row = new QHBoxLayout;
    auto* reset = new QPushButton("Restore defaults");
    auto* close = new QPushButton("Close");
    row->addWidget(reset);
    row->addStretch(1);
    row->addWidget(close);
    l->addLayout(row);
    connect(reset, &QPushButton::clicked, &dlg, [&] {
        ShortcutMap::I().resetAll();
        for (int i = 0; i < defs.size(); ++i) qobject_cast<QKeySequenceEdit*>(table->cellWidget(i, 2))->setKeySequence(ShortcutMap::I().keys(defs[i].id).value(0));
        refreshActionTexts();
    });
    connect(close, &QPushButton::clicked, &dlg, &QDialog::accept);
    dlg.exec();
    AppState::I().save();
}

void MainWindow::showAbout() {
    QMessageBox::about(this, "About " WP_APP_NAME,
                       QString("<b>%1</b> %2<br>An offline drawing and painting app for Windows, built around pen tablets such as the GAOMON M10K 2018.<br><br>"
                               "Executable: %3<br>No account, no ads, no cloud.").arg(WP_APP_NAME, WP_APP_VERSION, QDir::toNativeSeparators(QCoreApplication::applicationFilePath())));
}

void MainWindow::showGuide() {
    QDialog dlg(this);
    dlg.setWindowTitle("Quick start");
    dlg.resize(620, 560);
    auto* l = new QVBoxLayout(&dlg);
    auto* t = new QTextBrowser;
    t->setHtml(
        "<h3>Draw right away</h3><p>Pick a brush on the right, drag with the pen. <b>[</b> and <b>]</b> change the size; the Size and Opacity sliders are on the left strip.</p>"
        "<h3>Pen and tablet</h3><p>Settings &gt; Tablet shows what the app actually detects, a scratch pad with live pressure, and a suggested key layout for the M10K 2018.</p>"
        "<h3>Sticker workflow</h3><ol>"
        "<li>Sketch on a layer with <i>Blue Draft</i>, then lower the layer opacity.</li>"
        "<li>Add a layer and ink with <i>Ribbon Ink</i> (tapered line).</li>"
        "<li>Click <b>Ref</b> on the ink layer to mark it as the fill boundary.</li>"
        "<li>Add a layer for flats, choose the Fill tool, set <i>Fill by</i> to Marked boundary layers and click inside the shapes. Close gaps handles tiny breaks in the line.</li>"
        "<li>Add a clipped layer (Clip button) for shadows and highlights.</li>"
        "<li>M mirrors the view (the artwork is not changed). Hide the sketch with its eye.</li>"
        "<li>File &gt; Save (project, keeps layers) and File &gt; Export (PNG, transparent).</li></ol>"
        "<h3>Hold and release keys</h3><p>Space = pan, R = rotate, Alt = sample colour, Q = radial palette. Right-click or the pen's upper button also opens the radial palette.</p>"
        "<h3>Straighten shapes</h3><p>Draw a rough line, circle or box and keep the pen still for a moment: it snaps to a clean shape.</p>"
        "<h3>Video and sound</h3><p>Animation &gt; Import video turns a video into frames you can draw over. Animation &gt; Add sound puts "
        "a sound on the timeline; drag its bar to move it. Export the animation as a Video (MP4) to keep the sound.</p>");
    l->addWidget(t);
    auto* ok = new QPushButton("Close");
    connect(ok, &QPushButton::clicked, &dlg, &QDialog::accept);
    l->addWidget(ok, 0, Qt::AlignRight);
    dlg.exec();
}

void MainWindow::buildMenus() {
    QMenuBar* mb = menuBar();
    // File
    QMenu* f = mb->addMenu("&File");
    addAct(f, "file.new");
    addAct(f, "file.open");
    m_recentMenu = f->addMenu("Open &recent");
    f->addSeparator();
    addAct(f, "file.save");
    addAct(f, "file.saveas");
    addAct(f, "file.savenew");
    addAct(f, "file.export");
    f->addSeparator();
    f->addAction("Add reference pictures...", this, [this] {
        m_dockRefs->show();
        m_dockRefs->raise();
        m_refs->chooseImages();
    });
    f->addAction("Import video...", this, [this] { runCommand("anim.video"); });
    f->addSeparator();
    // Electricity is a separate app: offered only where it is installed, and started from its own folder.
    const QString electricity = qEnvironmentVariable("LOCALAPPDATA") + "/Electricity/Electricity.exe";
    if (QFileInfo::exists(electricity))
        f->addAction("Open Electricity", this, [electricity] { QProcess::startDetached(electricity, {}, QFileInfo(electricity).absolutePath()); });
    f->addAction("Start menu", this, [this] { showStartScreen(); });
    addAct(f, "file.close");
    f->addAction("E&xit", this, [this] { close(); });
    rebuildRecentMenu();
    // Edit
    QMenu* e = mb->addMenu("&Edit");
    addAct(e, "edit.undo");
    addAct(e, "edit.redo");
    e->addSeparator();
    addAct(e, "edit.cut");
    addAct(e, "edit.copy");
    addAct(e, "edit.paste");
    addAct(e, "edit.clear");
    e->addSeparator();
    addAct(e, "edit.transform");
    // Select
    QMenu* s = mb->addMenu("&Select");
    addAct(s, "select.all");
    addAct(s, "select.none");
    addAct(s, "select.invert");
    s->addAction("Feather selection...", this, [this] { featherSelection(); });
    // Layer
    QMenu* l = mb->addMenu("&Layer");
    addAct(l, "layer.new");
    l->addAction("Insert text...", this, [this] { runCommand("text.insert"); });
    l->addAction("New folder", this, [this] { m_layers->addFolder(); });
    addAct(l, "layer.newclip");
    addAct(l, "layer.duplicate");
    addAct(l, "layer.mergedown");
    l->addSeparator();
    l->addAction("Add / switch to layer mask", this, [this] { m_layers->addOrToggleMask(); });
    addAct(l, "layer.alphalock");
    l->addAction("Delete layer", this, [this] { m_layers->deleteLayer(); });
    // Animation
    QMenu* an = mb->addMenu("&Animation");
    an->addAction("Turn on animation", this, [this] { runCommand("anim.on"); });
    an->addAction("Turn off animation (keep this frame only)", this, [this] { runCommand("anim.off"); });
    an->addSeparator();
    an->addAction("Import video...", this, [this] { runCommand("anim.video"); });
    an->addAction("Add sound...", this, [this] { runCommand("anim.sound"); });
    an->addSeparator();
    addAct(an, "anim.new");
    addAct(an, "anim.dup");
    an->addAction("Delete frame", this, [this] { runCommand("anim.delete"); });
    an->addSeparator();
    addAct(an, "anim.prev");
    addAct(an, "anim.next");
    addAct(an, "anim.play");
    an->addSeparator();
    an->addAction("Frame rate...", this, [this] { runCommand("anim.fps"); });
    an->addAction("Onion skin", this, [this] { runCommand("anim.onion"); });
    an->addAction("Show / hide timeline", this, [this] { m_dockAnim->setVisible(!m_dockAnim->isVisible()); });
    an->addSeparator();
    an->addAction("Export animation...", this, [this] { runCommand("anim.export"); });
    // Recording
    QMenu* r = mb->addMenu("Re&cording");
    auto* recThis = r->addAction("Record this picture");
    recThis->setCheckable(true);
    connect(recThis, &QAction::triggered, this, [this](bool on) { setRecording(on); });
    auto* recAuto = r->addAction("Record new pictures and animations automatically");
    recAuto->setCheckable(true);
    recAuto->setChecked(AppState::I().settings().value("rec/auto", true).toBool());
    connect(recAuto, &QAction::toggled, this, [](bool b) { AppState::I().settings().setValue("rec/auto", b); });
    r->addSeparator();
    r->addAction("Watch the recording...", this, [this] { watchRecording(); });
    r->addAction("Save the recording as a video...", this, [this] { saveRecordingAsVideo(); });
    r->addAction("Open the recordings folder", this, [] { QDesktopServices::openUrl(QUrl::fromLocalFile(Recorder::rootDir())); });
    connect(r, &QMenu::aboutToShow, this, [this, recThis] { recThis->setEnabled(current()); recThis->setChecked(current() && current()->recOn); });
    // View
    m_viewMenu = mb->addMenu("&View");
    addAct(m_viewMenu, "view.zoomin");
    addAct(m_viewMenu, "view.zoomout");
    addAct(m_viewMenu, "view.fit");
    addAct(m_viewMenu, "view.actual");
    addAct(m_viewMenu, "view.rotreset");
    addAct(m_viewMenu, "view.mirror");
    addAct(m_viewMenu, "view.canvasonly");
    m_viewMenu->addSeparator();
    m_workspaceMenu = m_viewMenu->addMenu("Workspace");
    for (const char* w : {"Sketch", "Colour", "Minimal"}) m_workspaceMenu->addAction(w, this, [this, w] { applyWorkspace(w); });
    m_viewMenu->addAction(m_dockColour->toggleViewAction());
    m_viewMenu->addAction(m_dockBrush->toggleViewAction());
    m_viewMenu->addAction(m_dockLayers->toggleViewAction());
    m_viewMenu->addAction(m_dockRefs->toggleViewAction());
    m_viewMenu->addSeparator();
    auto* dark = m_viewMenu->addAction("Light theme");
    dark->setCheckable(true);
    dark->setChecked(!AppState::I().darkTheme());
    connect(dark, &QAction::toggled, this, [](bool b) { AppState::I().setDarkTheme(!b); AppState::I().save(); });
    QMenu* sc = m_viewMenu->addMenu("Interface size");
    for (double v : {0.9, 1.0, 1.15, 1.3, 1.5}) {
        sc->addAction(QString("%1%").arg(int(v * 100)), this, [v] { AppState::I().setUiScale(v); AppState::I().save(); });
    }
    // Settings
    QMenu* t = mb->addMenu("Se&ttings");
    auto* useTablet = t->addAction("Use a pen tablet");
    useTablet->setCheckable(true);
    useTablet->setChecked(AppState::I().tablet.usesTablet());
    connect(useTablet, &QAction::triggered, this, [this](bool on) { setUsesTablet(on); });
    connect(&AppState::I(), &AppState::tabletChanged, useTablet, [useTablet] { useTablet->setChecked(AppState::I().tablet.usesTablet()); });
    t->addAction("Tablet setup...", this, [this] { showTabletSettings(0); });
    t->addSeparator();
    t->addAction("Keyboard shortcuts...", this, [this] { showShortcuts(); });
    auto* tapPan = t->addAction("Tap Space to toggle panning (instead of hold)");
    tapPan->setCheckable(true);
    tapPan->setChecked(AppState::I().tapToPan);
    connect(tapPan, &QAction::toggled, this, [](bool b) { AppState::I().tapToPan = b; AppState::I().save(); });
    auto* tapRad = t->addAction("Tap Q to open the radial palette and click a wedge");
    tapRad->setCheckable(true);
    tapRad->setChecked(AppState::I().tapToRadial);
    connect(tapRad, &QAction::toggled, this, [](bool b) { AppState::I().tapToRadial = b; AppState::I().save(); });
    // Help
    QMenu* h = mb->addMenu("&Help");
    h->addAction("Quick start", this, [this] { showGuide(); });
    h->addAction("About", this, [this] { showAbout(); });
}

QAction* MainWindow::addAct(QMenu* m, const QString& id, const QString& text) {
    const CommandDef* d = ShortcutMap::I().def(id);
    auto* a = new QAction(m);
    a->setText((text.isEmpty() ? (d ? d->text : id) : text));
    connect(a, &QAction::triggered, this, [this, id] { runCommand(id); });
    m->addAction(a);
    m_actions[id] = a;
    refreshActionTexts();
    return a;
}
void MainWindow::refreshActionTexts() {
    // Shortcut text is shown but not bound to the QAction: the key router owns every key so hold modes, text fields
    // and tablet-sent keys all behave the same way and nothing can fire twice.
    for (auto& [id, a] : m_actions) {
        const CommandDef* d = ShortcutMap::I().def(id);
        QString base = d ? d->text : id;
        const QString k = ShortcutMap::I().keyText(id);
        a->setText(k.isEmpty() ? base : base + "\t" + k);
    }
}
} // namespace wp
