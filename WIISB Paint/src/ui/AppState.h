// Shared application state: one colour state, one brush library, one tool state, one tablet config.
// Every workspace, panel and the canvas observe this object, so rearranging docks never changes the document.
#pragma once
#include "core/Brush.h"
#include "core/Document.h"
#include "core/Fill.h"
#include "core/History.h"
#include "core/Selection.h"
#include "core/ShapeFit.h"
#include "input/InputRouter.h"
#include "input/Shortcuts.h"
#include "input/TabletConfig.h"
#include "ui/Theme.h"
#include <QColor>
#include <QDateTime>
#include <QImage>
#include <QObject>
#include <QSettings>
#include <memory>

namespace wp {
enum class Tool { Paint, Smudge, Erase, Fill, Eyedrop, SelRect, SelEllipse, Lasso, ColourSelect, LassoFill, Transform, Hand, Text };
enum class SamplingSource { CurrentLayer = 0, Composite = 1 };
enum class FillSource { CurrentLayer = 0, Composite = 1, Marked = 2 };

class BrushLibrary {
public:
    bool showNumericColour = false;   // RGB/HSV boxes in the colour panel (session only)
    BrushLibrary();
    const QList<BrushPreset>& all() const { return m_all; }
    const BrushPreset* find(const QString& id) const;
    BrushPreset* findMutable(const QString& id);
    void update(const BrushPreset& b);           // saves user override / user brush
    QString duplicate(const QString& id);
    bool remove(const QString& id);              // user brushes only
    bool reset(const QString& id);               // built-in: restore factory values
    bool exportTo(const QString& id, const QString& path) const;
    QString importFrom(const QString& path);
    void setFavourite(const QString& id, bool f);
    QStringList allTags() const;
    static QString userDir();
private:
    void load();
    void saveUser(const BrushPreset& b) const;
    QList<BrushPreset> m_all;
    QList<BrushPreset> m_factory;
};

// An open document with its history, view and file bookkeeping.
struct ViewState {
    QPointF centerDoc;
    double zoom = 1.0;
    double rotDeg = 0.0;
    bool mirror = false;
    bool fitted = false;
};
struct DocSession {
    std::unique_ptr<Document> doc;
    std::unique_ptr<History> hist;
    QString path;          // .wpaint path (never a PNG export path)
    QString title = "Untitled";
    QString uid;
    bool dirty = false;
    bool saving = false;
    qint64 dirtyRevision = 0, savedRevision = 0;
    qint64 snapshotRevision = -1;   // what the last recovery snapshot held
    ViewState view;
    QString lastExportPath;
    QDateTime lastSaved;
    void markDirty() { dirty = true; ++dirtyRevision; }
    // Process recording (see Recorder): where its pictures go, how many there are, and what the last one showed.
    QString recDir, recSignature;
    int recCount = 0;
    bool recOn = false;
    // Reference picture shown behind the artwork. Set in the Reference panel, which also remembers it per project file.
    // Only the canvas view draws it: it is never part of the project, the undo history or an export.
    QString bgReferencePath;
    QImage bgReferenceImg;
    float bgReferenceOpacity = 0.5f;
    bool bgReferenceLoaded = false;   // the remembered picture for this project has been looked up
};

class AppState : public QObject {
    Q_OBJECT
public:
    static AppState& I();
    bool showNumericColour = false;   // RGB/HSV boxes in the colour panel (session only)
    QSettings& settings() { return *m_settings; }
    void load();
    void save();

    // colour
    QColor fg() const { return m_fg; }
    QColor bg() const { return m_bg; }
    void setFg(const QColor& c, bool recent = true);
    void setBg(const QColor& c);
    void swapColours();
    const QList<QColor>& recentColours() const { return m_recent; }
    QList<QColor>& pinnedColours() { return m_pinned; }
    // tools & brushes
    Tool tool() const { return m_tool; }
    void setTool(Tool t);
    Tool lastPaintTool() const { return m_lastPaintTool; }
    void setReturnTool(Tool t) { m_returnTool = t; }
    Tool returnTool() const { return m_returnTool; }
    QString brushId(BrushKind k) const { return m_brushId[int(k)]; }
    void selectBrush(const QString& id);
    const BrushPreset& currentBrush() const;       // the preset for the active tool (eraser tool -> eraser or current paint brush)
    const BrushPreset& paintBrush() const;
    double size(BrushKind k) const { return m_size[int(k)]; }
    void setSize(BrushKind k, double s);
    double activeSize() const;
    void setActiveSize(double s);
    double opacity() const { return m_opacity; }
    void setOpacity(double o);
    bool eraseWithCurrentBrush() const { return m_eraseWithBrush; }
    void setEraseWithCurrentBrush(bool b);
    double tipAngleOffset() const { return m_angleOffset; }
    void setTipAngleOffset(double a);
    double stabilisation() const { return m_stabOverride; }   // <0 = brush default
    void setStabilisation(double s);
    BrushLibrary& brushes() { return m_lib; }
    // fill / selection options
    FillOptions fillOpts;
    FillSource fillSource = FillSource::CurrentLayer;
    SamplingSource sampling = SamplingSource::Composite;
    sel::Op selOp = sel::Op::Replace;
    double selFeather = 0.0;
    bool shapeHold = true;
    int shapeHoldMs = 450;
    // tablet & input
    TabletConfig tablet;
    void setTablet(const TabletConfig& t);
    // appearance
    Theme theme() const { return m_dark ? Theme::dark_() : Theme::light_(); }
    bool darkTheme() const { return m_dark; }
    void setDarkTheme(bool d);
    double uiScale() const { return m_scale; }
    void setUiScale(double s);
    // radial palette slots: "brush:<id>" or "tool:<name>"
    QStringList radialSlots;
    // key guide + ring
    QVector<KeyGuideEntry> keyGuide;
    QVector<RingMode> ringModes;
    int activeRingMode = 0;
    bool tapToPan = false, tapToRadial = true;

signals:
    void colourChanged();
    void toolChanged();
    void brushChanged();
    void sizeChanged();
    void opacityChanged();
    void tabletChanged();
    void themeChanged();
    void settingsChanged();
    void recentChanged();

private:
    AppState();
    std::unique_ptr<QSettings> m_settings;
    QColor m_fg{20, 20, 24}, m_bg{255, 255, 255};
    QList<QColor> m_recent, m_pinned;
    Tool m_tool = Tool::Paint, m_lastPaintTool = Tool::Paint, m_returnTool = Tool::Paint;
    QString m_brushId[3] = {"ribbon-ink", "blender", "eraser"};
    double m_size[3] = {14, 44, 30};
    double m_opacity = 1.0;
    bool m_eraseWithBrush = false;
    double m_angleOffset = 0, m_stabOverride = -1;
    BrushLibrary m_lib;
    bool m_dark = true;
    double m_scale = 1.0;
};

QString uniqueId();
QString toolName(Tool t);
} // namespace wp
