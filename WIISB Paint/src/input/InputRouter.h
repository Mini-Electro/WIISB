// One input stream per stroke. Receives pointer events from Windows Ink, Qt tablet events and the mouse,
// converts them to PointerEvent, arbitrates between sources and delivers them to registered widgets.
#pragma once
#include "input/PointerEvent.h"
#include "input/TabletConfig.h"
#include <QMouseEvent>
#include <QObject>
#include <QPointer>
#include <QTabletEvent>
#include <QWidget>
#include <functional>
#include <vector>

namespace wp {
struct InputStatus {
    InputApi lastApi = InputApi::None;
    QString device;
    bool sawPen = false;          // any pen contact or hover from a pen API
    bool sawPressureData = false; // the API reported pressure at least once
    bool sawPressureVary = false; // pressure changed between 0 and 1 exclusive during contact
    bool sawMouseOnly = false;
    int rawMax = 0;
    int lastRaw = -1;
    float lastPressure = 0.f;
    bool inContact = false, inRange = false, barrel = false, eraserEnd = false;
    qint64 events = 0;
    qint64 lastEventMs = 0;
    QString summary() const;
};

class InputRouter : public QObject {
    Q_OBJECT
public:
    using Handler = std::function<void(const PointerEvent&)>;
    explicit InputRouter(QObject* parent = nullptr);
    ~InputRouter() override;
    static InputRouter* instance();

    void registerTarget(QWidget* w, Handler h);
    void unregisterTarget(QWidget* w);
    // While something covers the whole window (the start menu) pen samples go to ordinary UI, never to a canvas under it.
    void setBlocked(bool b) { m_blocked = b; }
    bool blocked() const { return m_blocked; }
    void setApiPref(ApiPref p) { m_pref = p; }
    ApiPref apiPref() const { return m_pref; }
    bool wantsWindowsInk() const { return m_pref == ApiPref::Auto || m_pref == ApiPref::WindowsInk; }

    // Called by the native filter. clientLogical is relative to `topLevel` (logical px).
    bool handleNativePen(QWidget* topLevel, const QPointF& clientLogical, PointerEvent pe);
    // Called by widgets from their Qt event handlers.
    bool handleMouse(QWidget* w, QMouseEvent* e);
    bool handleTablet(QWidget* w, QTabletEvent* e);
    void handleLeave(QWidget* w);
    // Focus loss, capture loss, unplug: finish/cancel any stroke safely.
    void cancelActive(const char* reason = "");
    bool strokeActive() const { return m_cap.active; }
    const InputStatus& status() const { return m_status; }
    void resetEvidence();
    // Feed a synthetic event (tests): behaves exactly like a native pen event for target `w`.
    bool injectForTest(QWidget* w, PointerEvent pe) { return dispatch(w, pe); }

signals:
    void statusChanged();
    void strokeFinished(InputApi api);

private:
    bool m_blocked = false;
    struct Target { QPointer<QWidget> w; Handler h; };
    struct Capture { bool active = false; InputApi api = InputApi::None; quint32 id = 0; QPointer<QWidget> w; };
    bool dispatch(QWidget* w, PointerEvent pe);
    void note(const PointerEvent& pe, bool contact);
    Target* find(QWidget* w);
    std::vector<Target> m_targets;
    Capture m_cap;
    InputStatus m_status;
    ApiPref m_pref = ApiPref::Auto;
    qint64 m_lastPenMs = -100000;
    PointerEvent m_lastEvent;
    bool m_haveLast = false;
    int m_varyLow = 0, m_varyHigh = 0;
};
double nowMs();
} // namespace wp
