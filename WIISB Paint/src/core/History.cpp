#include "History.h"

namespace wp {
void History::begin() {
    if (m_open) return;
    m_pending = m_doc->captureState();
    m_open = true;
}
bool History::commit(const QString& name) {
    if (!m_open) return false;
    m_open = false;
    DocState after = m_doc->captureState();
    const size_t changed = Document::changedTileCount(m_pending, after);
    if (changed == 0 && Document::sameStructure(m_pending, after) && m_pending.selection == after.selection) {
        m_pending = DocState();
        return false;
    }
    while (int(m_entries.size()) > m_pos) { m_bytes -= m_entries.back().bytes; m_entries.pop_back(); }
    Entry e{name, std::move(m_pending), std::move(after), changed * kTileBytes * 2 + 4096};
    m_bytes += e.bytes;
    m_entries.push_back(std::move(e));
    m_pending = DocState();
    m_pos = int(m_entries.size());
    prune();
    return true;
}
void History::cancel() {
    if (!m_open) return;
    m_open = false;
    m_doc->restoreState(m_pending, nullptr, nullptr);
    m_pending = DocState();
}
void History::prune() {
    while (!m_entries.empty() && m_pos > 1 && (m_bytes > m_maxBytes || int(m_entries.size()) > m_maxEntries)) {
        m_bytes -= m_entries.front().bytes;
        m_entries.pop_front();
        --m_pos;
    }
}
bool History::undo(std::vector<uint64_t>* dirty, bool* all) {
    if (!canUndo() || m_open) return false;
    m_doc->restoreState(m_entries[m_pos - 1].before, dirty, all);
    --m_pos;
    return true;
}
bool History::redo(std::vector<uint64_t>* dirty, bool* all) {
    if (!canRedo() || m_open) return false;
    m_doc->restoreState(m_entries[m_pos].after, dirty, all);
    ++m_pos;
    return true;
}
void History::clear() {
    m_entries.clear();
    m_pos = 0;
    m_bytes = 0;
    m_open = false;
    m_pending = DocState();
}
} // namespace wp
