#pragma once

//
// history.hpp
//
// Ordered annotation list with complete operation-based undo/redo
// (add, delete, edit, z-order) and scene rendering.
//

#include "editor/annotation.hpp"
#include "graphics/draw.hpp"
#include "platform_types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace snip::editor {

// Operation types recorded on the full undo/redo history stack.
enum class OpKind : uint8_t {
    add,
    del,
    edit,
    reorder,
};

struct HistoryOp {
    OpKind kind = OpKind::add;
    size_t index = 0;
    size_t target_index = 0;
    std::optional<size_t> caret = std::nullopt;
    uint32_t sequence = 0;
    std::optional<Annotation> snapshot = std::nullopt;
};

// Ordered annotation list with complete operation-based undo/redo (add, del, edit, z-order).
struct AnnotationList {
    struct Preview {
        Rect bounds{};
        bool tracks_selection = false;
    };

    std::vector<Annotation> items;
    std::vector<HistoryOp> undo_ops;
    std::vector<HistoryOp> redo_ops;
    uint32_t next_number = 1;
    bool draft = false;
    bool undone_text = false;

    // Release all annotations and undo/redo history snapshots.
    void deinit() noexcept {
        clear();
        items.shrink_to_fit();
        undo_ops.shrink_to_fit();
        redo_ops.shrink_to_fit();
    }

    // Change the editor's origin without creating an undo step. A lens has
    // two positions, both of which are relative to the captured desktop.
    void rebase(int32_t dx, int32_t dy) noexcept;

    // Remove all annotations and clear history.
    void clear() noexcept;

    // A new text caret participates in layout, not history. Keep redo
    // until the first character is actually inserted.
    void begin_text(Annotation a);

    void finish_text(bool keep) noexcept;

    // Leaving a cleared text box is a deletion. Reuse the pre-edit snapshot
    // so one undo restores the text and no empty layer survives a redo.
    bool discard_empty(std::optional<size_t> selected) noexcept;

    // Reserve before mutating either stack. If memory is tight a failed
    // operation must not consume a snapshot or destroy the redo history.
    void push(Annotation anno);

    void remove_at(size_t idx);

    // Takes ownership of before, restoring it if the edit cannot be committed.
    void record_edit(size_t idx, Annotation before);

    size_t reorder(size_t idx, bool to_front);

    bool can_undo() const noexcept {
        return !undo_ops.empty();
    }

    bool can_redo() const noexcept {
        return !redo_ops.empty();
    }

    bool undo() noexcept;
    bool redo() noexcept;

    // A typing shortcut cannot move another layer or dismiss the editor.
    // Undoing the first insertion leaves an empty caret over the redo entry.
    std::optional<size_t> text_history(size_t idx, bool forward, size_t offset) noexcept;

    // Most previews only paint the transparent annotation layer. Multiply,
    // mosaic and lens also sample the original display behind it.
    bool needs_background(const Annotation* live = nullptr) const noexcept;

    // The preview can cross the crop. Only spotlights and lenses need
    // the crop itself as part of their drawing geometry.
    Preview preview_bounds(
        const Annotation* live,
        Rect selection,
        Rect limit,
        float scale) const noexcept;

    // Pick from the front, including older strokes. The text tool ignores non-text layers.
    std::optional<size_t> pick(
        int32_t px,
        int32_t py,
        float scale,
        Rect area,
        bool text_only) const noexcept;

    // Render all annotations (applying spotlight holes first if any exist) onto dst.
    void render_all(
        const Annotation* live_anno,
        const graphics::draw::Surface* dst,
        const graphics::draw::Surface* src_bg,
        float scale,
        const Platform* platform,
        Rect selection) const;

private:
    static void rebase_item(Annotation& item, int32_t dx, int32_t dy) noexcept;
    void clear_redo() noexcept;
    void move_layer(size_t from, size_t to) noexcept;
    bool transfer(std::vector<HistoryOp>& src, std::vector<HistoryOp>& dst, bool reverse) noexcept;
};

} // namespace snip::editor
