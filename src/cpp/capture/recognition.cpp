//
// recognition.cpp
//
// An attached panel follows the latest revision. Detached requests retain
// their own destination even if another capture replaces the selection.
//

#include "capture/recognition.hpp"

namespace snip::capture::recognition {

bool Recognition::submit(
    const Platform* platform,
    std::optional<CaptureReply> dest,
    const uint32_t* px,
    int32_t width,
    int32_t height,
    bool copy,
    bool scrolling) noexcept {
    if (!platform || !platform->ocr_recognize_async) return false;
    if (job.has_value()) return false;
    std::optional<CaptureReply> reply = dest;
    if (reply.has_value()) {
        reply->region.right = reply->region.left + width;
        reply->region.bottom = reply->region.top + height;
    }
    job = Job{platform, reply, scrolling, copy};
    if (platform->ocr_recognize_async(
            platform->context,
            px,
            width,
            height,
            width,
            &Recognition::recognition_done,
            this)) {
        return true;
    }
    job = std::nullopt;
    return false;
}

void Recognition::recognition_done(const char* text, size_t len, bool ok, void* ctx) noexcept {
    auto* self = static_cast<Recognition*>(ctx);
    if (!self || !self->job.has_value()) return;
    const Job done = *self->job;
    self->job = std::nullopt;
    const Platform* p = done.platform;
    actions::CaptureAction action = actions::CaptureAction::failure;
    if (ok && len > 0) {
        if (!done.copy && p->ocr_show_result != nullptr) {
            p->ocr_show_result(p->context, text, len);
            action = actions::CaptureAction::view;
        } else if (p->clipboard_write_text != nullptr) {
            if (p->clipboard_write_text(p->context, text, len)) {
                action = actions::CaptureAction::text;
            }
        }
    }
    if (done.reply.has_value()) {
        (void)done.reply->notify(action, done.scrolling);
    }
}

void Panel::dismiss(const Platform* platform, bool notify) noexcept {
    if (!open) return;
    // An outstanding read still owns its callback after the panel closes.
    open = false;
    copy_pending = false;
    revision = 0;
    if (notify && platform && platform->ocr_panel != nullptr) {
        platform->ocr_panel(platform->context, -1, Rect{}, nullptr, 0);
    }
}

bool Panel::current(uint64_t session_id, uint64_t revision_id) const noexcept {
    return session == session_id && revision == revision_id;
}

Panel::Outcome Panel::completed(bool stable, uint64_t session_id, uint64_t revision_id) noexcept {
    busy = false;
    if (!open) return Outcome::ignore;
    if (!stable) {
        revision = 0;
        return Outcome::ignore;
    }
    if (!current(session_id, revision_id)) return Outcome::refresh;
    if (!copy_pending) return Outcome::show;
    copy_pending = false;
    return Outcome::copy;
}

} // namespace snip::capture::recognition
