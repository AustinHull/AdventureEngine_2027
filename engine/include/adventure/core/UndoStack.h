#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace ae {

// One undoable change (the "command pattern"): it knows how to undo itself
// and how to do itself again.
class Command {
public:
    virtual ~Command() = default;
    virtual void undo() = 0;
    virtual void redo() = 0;
    // Shown in Edit > Undo "<description>" and the History panel.
    virtual std::string description() const = 0;
};

// The most common command: something had value `before`, now has `after`.
// `apply` puts a value back (e.g. writes it into the scene and selects it).
template <typename T>
class ValueCommand final : public Command {
public:
    ValueCommand(std::string description, T before, T after, std::function<void(const T&)> apply)
        : m_description(std::move(description)),
          m_before(std::move(before)),
          m_after(std::move(after)),
          m_apply(std::move(apply)) {}
    void undo() override { m_apply(m_before); }
    void redo() override { m_apply(m_after); }
    std::string description() const override { return m_description; }

private:
    std::string m_description;
    T m_before;
    T m_after;
    std::function<void(const T&)> m_apply;
};

// For changes that aren't a single value, such as adding or deleting.
class FunctionCommand final : public Command {
public:
    FunctionCommand(std::string description, std::function<void()> undo, std::function<void()> redo)
        : m_description(std::move(description)), m_undo(std::move(undo)), m_redo(std::move(redo)) {}
    void undo() override { m_undo(); }
    void redo() override { m_redo(); }
    std::string description() const override { return m_description; }

private:
    std::string m_description;
    std::function<void()> m_undo;
    std::function<void()> m_redo;
};

// Undo history: a list of commands and a cursor. Undo steps the cursor back
// and undoes that command; redo steps forward and redoes it. Recording a new
// command after undoing throws away the undone ones (you can't redo into a
// different history).
//
// The editor applies changes as you make them (dragging a slider moves the
// object live), so push() records a change that has *already happened*; it
// doesn't run it again.
class UndoStack {
public:
    explicit UndoStack(size_t limit = 200) : m_limit(limit) {}

    void push(std::unique_ptr<Command> command);
    bool canUndo() const { return m_cursor > 0; }
    bool canRedo() const { return m_cursor < m_commands.size(); }
    void undo();
    void redo();
    void clear();

    // What undo/redo would do next, for menu labels (empty if nothing).
    std::string undoDescription() const { return canUndo() ? m_commands[m_cursor - 1]->description() : ""; }
    std::string redoDescription() const { return canRedo() ? m_commands[m_cursor]->description() : ""; }

    // Oldest first. Entries before cursor() are done; the rest are undone.
    const std::vector<std::unique_ptr<Command>>& commands() const { return m_commands; }
    size_t cursor() const { return m_cursor; }
    // Undoes or redoes until cursor() == index (for clicking in a history list).
    void jumpTo(size_t index);

    // For "unsaved changes": call markSaved() after saving; isModified() is
    // then true until undo or redo comes back to exactly that point.
    void markSaved() { m_saved = m_cursor; }
    bool isModified() const { return m_saved != m_cursor; }

    void setLimit(size_t limit);
    size_t limit() const { return m_limit; }

private:
    void trim();

    std::vector<std::unique_ptr<Command>> m_commands;
    size_t m_cursor = 0;
    size_t m_limit;
    static constexpr size_t kUnreachable = static_cast<size_t>(-1);
    size_t m_saved = 0;  // the cursor position that matches the file, or kUnreachable
};

}  // namespace ae
