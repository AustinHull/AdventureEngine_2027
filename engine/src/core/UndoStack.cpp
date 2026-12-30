#include "adventure/core/UndoStack.h"

#include <algorithm>

namespace ae {

void UndoStack::push(std::unique_ptr<Command> command) {
    if (m_saved != kUnreachable && m_saved > m_cursor) {
        m_saved = kUnreachable;  // the saved state is one of those being dropped
    }
    m_commands.resize(m_cursor);  // drop anything that was undone
    m_commands.push_back(std::move(command));
    m_cursor = m_commands.size();
    trim();
}

void UndoStack::undo() {
    if (canUndo()) {
        m_commands[--m_cursor]->undo();
    }
}

void UndoStack::redo() {
    if (canRedo()) {
        m_commands[m_cursor++]->redo();
    }
}

void UndoStack::clear() {
    m_commands.clear();
    m_cursor = 0;
    m_saved = 0;
}

void UndoStack::jumpTo(size_t index) {
    index = std::min(index, m_commands.size());
    while (m_cursor > index) {
        undo();
    }
    while (m_cursor < index) {
        redo();
    }
}

void UndoStack::setLimit(size_t limit) {
    m_limit = std::max<size_t>(1, limit);
    trim();
}

void UndoStack::trim() {
    // Forget the oldest commands beyond the limit.
    if (m_commands.size() > m_limit) {
        const size_t excess = m_commands.size() - m_limit;
        m_commands.erase(m_commands.begin(), m_commands.begin() + static_cast<std::ptrdiff_t>(excess));
        m_cursor -= std::min(m_cursor, excess);
        if (m_saved != kUnreachable) {
            m_saved = m_saved >= excess ? m_saved - excess : kUnreachable;
        }
    }
}

}  // namespace ae
