// The application window: menus, document tabs, tool strip, context strip, docks, status bar and the key router.
#pragma once
#include "ui/AnimationPanel.h"
#include "ui/AppState.h"
#include "ui/BrushPanel.h"
#include "ui/CanvasView.h"
#include "ui/Dialogs.h"
#include "core/AnimExport.h"
#include "ui/LayerPanel.h"
#include "ui/RadialPalette.h"
#include "ui/Recorder.h"
#include "ui/TextTool.h"
#include "ui/VideoImport.h"
#include "ui/ReferencePanel.h"
#include "ui/StartScreen.h"
#include "ui/Widgets.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDockWidget>
#include <QLabel>
#include <QMainWindow>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTabBar>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <functional>
#include <map>
#include <memory>
#include <vector>

namespace wp {
class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;
    // ---- documents ----
    DocSession* current() const;
    DocSession* newDocument(const NewDocParams& p);
    DocSession* addSession(std::unique_ptr<Document> doc, const QString& title, const QString& path, bool dirty);
    bool openFile(const QString& path);
    bool saveSession(DocSession* s, bool forceDialog);
    bool exportSession(DocSession* s);
    bool exportAnimation(DocSession* s);                                                   // asks for format and file
    IOResult exportAnimationFile(DocSession* s, const AnimExportParams& p, const QString& target);   // no dialogs
    // ---- video and sound ----
    void importVideoDialog();
    bool importVideo(const VideoImportParams& p, QString* error);             // no questions; false + empty error = cancelled
    void addSoundDialog(int startFrame);                                      // -1 = the current frame
    bool addSoundFile(const QString& path, int startFrame, QString* error);
    bool saveAndNew(const NewDocParams* preset = nullptr);                                 // save this project, then start another
    bool closeSession(int index, bool askUser = true);
    void openFirstDocumentIfNone();
    void checkRecovery();
    // ---- start menu ----
    void showStartScreen();
    StartScreen* startScreen() { return m_start; }
    // ---- automation / tests ----
    CanvasView* canvas() { return m_canvas; }
    LayerPanel* layers() { return m_layers; }
    RadialPalette* radial() { return m_radial; }
    AnimationPanel* anim() { return m_anim; }
    ReferencePanel* references() { return m_refs; }
    bool runCommand(const QString& id);
    void applyWorkspace(const QString& name);
    void setCanvasOnly(bool on);
    bool canvasOnly() const { return m_canvasOnly; }
    void showTabletSettings(int page = 0);
    void askAboutTablet();              // first start only: "do you draw with a pen tablet?"
    void setUsesTablet(bool on);
    void showReferencePreview(const QImage& img, const QString& title);
    int sessionCount() const { return int(m_docs.size()); }
    DocSession* sessionAt(int i) const { return i >= 0 && i < int(m_docs.size()) ? m_docs[i].get() : nullptr; }
    void setCurrentIndex(int i);
    void snapshotRecoveryNow();
    void hardReleaseModes();      // focus loss: release every temporary mode
    QString recoveryDir() const;
    void setSuppressPrompts(bool b) { m_suppressPrompts = b; }
    // ---- writing and recording ----
    bool addText(const TextSpec& spec, const QPointF& docPos);   // as a new layer, one undo step
    void recordNow();                                            // adds a picture to the recording if anything changed
    void setRecording(bool on);
    bool exportRecording(const QString& target, QString* error); // no dialogs

protected:
    bool eventFilter(QObject* o, QEvent* e) override;
    void closeEvent(QCloseEvent*) override;
    void changeEvent(QEvent*) override;
    void showEvent(QShowEvent*) override;

private:
    void buildMenus();
    void buildToolStrip();
    void buildContextStrip();
    void buildDocks();
    void buildStatusBar();
    void registerCommands();
    QAction* addAct(QMenu* m, const QString& cmdId, const QString& text = QString());
    void refreshActionTexts();
    void applyTheme();
    void applyHandedness();
    void updateTitle();
    void updateTabs();
    void updateStatus();
    void updateContext();
    void updateToolButtons();
    void bindSession(DocSession* s);
    void onEdited(const QString& what);
    void toggleEraser();
    void pickOnce();
    void restoreToolAfterPick();
    void changeBrushSize(int steps);
    void ringStep(const RingMode& m, int dir);
    bool handleKey(QKeyEvent* e, bool press);
    bool handleHoldKey(QKeyEvent* e, bool press);
    bool handleRing(QKeyEvent* e);
    bool handleWheel(QWheelEvent* e);
    QString keyTextFor(QKeyEvent* e) const;
    bool typingInTextField() const;
    void openRadial(const QPoint& globalPos, bool fromHold);
    void radialChosen(const QString& slot);
    void copySelection(bool cut);
    void pasteAsLayer();
    void clearSelectionContents();
    void runTransform();
    void featherSelection();
    void showShortcuts();
    void showAbout();
    void showGuide();
    void buildStartScreen();
    void insertTextAt(const QPointF& docPos);
    void watchRecording();
    void saveRecordingAsVideo();
    void updateRecordLabel();
    Recorder m_recorder;
    QTimer m_recTimer;
    QToolButton* m_stRec = nullptr;
    void leaveStartScreen();
    void startScreenNew(bool animation);
    void startScreenOpen();
    void addRecent(const QString& path);
    void rebuildRecentMenu();
    void writeRecovery(DocSession* s, bool sync);
    void removeRecovery(DocSession* s);
    void saveWindowState();
    void restoreWindowState();
    bool maybeSaveAll();

    // ui
    CanvasView* m_canvas;
    QTabBar* m_tabs;
    QToolBar* m_toolStrip;
    QToolBar* m_context;
    QStackedWidget* m_ctxStack;
    QDockWidget *m_dockColour, *m_dockBrush, *m_dockLayers, *m_dockAnim, *m_dockRefs;
    AnimationPanel* m_anim;
    ColourPanel* m_colourPanel;
    BrushPanel* m_brushPanel;
    LayerPanel* m_layers;
    ReferencePanel* m_refs;
    VSlider *m_sizeSlider, *m_opSlider;
    std::map<Tool, QToolButton*> m_toolBtn;
    QLabel *m_stFrame, *m_stInput, *m_stLayer, *m_stZoom, *m_stRot, *m_stSave, *m_stPressure;
    QMenu *m_recentMenu, *m_workspaceMenu, *m_viewMenu;
    RadialPalette* m_radial;
    std::vector<std::unique_ptr<DocSession>> m_docs;
    int m_cur = -1;
    std::map<QString, std::function<void()>> m_cmd;
    std::map<QString, QAction*> m_actions;
    // context controls
    QSpinBox *m_stabSpin, *m_tolSpin, *m_gapSpin, *m_expandSpin;
    QComboBox *m_fillSrc, *m_selOp, *m_sampleSrc;
    QDoubleSpinBox* m_featherSpin;
    QCheckBox *m_shapeHold, *m_eraseWith;
    QLabel* m_brushName;
    // modes
    bool m_canvasOnly = false;
    QByteArray m_layoutBeforeCanvasOnly;
    bool m_panDown = false, m_rotDown = false, m_altDown = false, m_radialKeyDown = false;
    qint64 m_panDownAt = 0, m_radialDownAt = 0;
    bool m_panUsed = false;
    Tool m_toolBeforeTemp = Tool::Paint;
    bool m_pickingOnce = false;
    WheelAccumulator m_ringWheel;
    QTimer m_autoSnap;
    ReferenceWindow* m_ref = nullptr;
    bool m_suppressPrompts = false;
    bool m_loadingState = false;
    bool m_firstShown = false;
    StartScreen* m_start = nullptr;
    bool m_closing = false;
    qint64 m_lastSnapRev = -1;
    bool m_leftApplied = false;
    bool m_panSticky = false;
};
} // namespace wp
