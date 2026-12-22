// Undo/redo built on copy-on-write document snapshots. One completed stroke/fill/transform/layer op = one entry.
#pragma once
#include "Document.h"
#include <QString>
#include <deque>

namespace wp {
class History {
public:
    explicit History(Document* doc) : m_doc(doc) {}
    void setDocument(Document* d) { m_doc = d; clear(); }
    // Call before mutating the document. Nested begin() calls are ignored.
    void begin();
    // Records the change. Returns false (and records nothing) if the document did not change.
    bool commit(const QString& name);
    void cancel(); // restore the pre-begin state
    bool canUndo() const { return m_pos > 0; }
    bool canRedo() const { return m_pos < int(m_entries.size()); }
    QString undoName() const { return canUndo() ? m_entries[m_pos - 1].name : QString(); }
    QString redoName() const { return canRedo() ? m_entries[m_pos].name : QString(); }
    // undo/redo fill dirtyTiles/all like Document::restoreState
    bool undo(std::vector<uint64_t>* dirty, bool* all);
    bool redo(std::vector<uint64_t>* dirty, bool* all);
    void clear();
    int count() const { return int(m_entries.size()); }
    int position() const { return m_pos; }
    size_t memoryBytes() const { return m_bytes; }
    void setLimits(size_t bytes, int entries) { m_maxBytes = bytes; m_maxEntries = entries; prune(); }
    bool recording() const { return m_open; }

private:
    struct Entry { QString name; DocState before, after; size_t bytes; };
    void prune();
    Document* m_doc;
    std::deque<Entry> m_entries;
    int m_pos = 0;
    bool m_open = false;
    DocState m_pending;
    size_t m_bytes = 0;
    size_t m_maxBytes = size_t(1536) << 20;
    int m_maxEntries = 400;
};
} // namespace wp
