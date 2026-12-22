// Windows Ink path: WM_POINTER pen messages with coalesced history. Windows only.
#pragma once
#include "input/PointerEvent.h"
#include <QAbstractNativeEventFilter>

struct tagPOINTER_PEN_INFO;
namespace wp {
class InputRouter;
// Pure conversion of one Windows pen sample (POINTER_PEN_INFO) to a PointerEvent. `msg` is the WM_POINTER* message code,
// `newest` is false for older coalesced history entries. Position is filled in by the caller. Windows only.
PointerEvent decodePenSample(const tagPOINTER_PEN_INFO& pi, unsigned msg, bool newest);
class WinPointerFilter : public QAbstractNativeEventFilter {
public:
    explicit WinPointerFilter(InputRouter* r) : m_router(r) { s_instance = this; }
    static WinPointerFilter* instance() { return s_instance; }
    bool nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result) override;
    void setEnabled(bool e) { m_enabled = e; }
    // diagnostics for the Tablet page
    struct Stats { quint64 messages = 0, samples = 0, historySamples = 0, noPressureSamples = 0, anyPointerMsgs = 0, nonPenMsgs = 0, unknownWindow = 0; };
    const Stats& stats() const { return m_stats; }

private:
    static inline WinPointerFilter* s_instance = nullptr;
    InputRouter* m_router;
    bool m_enabled = true;
    Stats m_stats;
};
} // namespace wp
