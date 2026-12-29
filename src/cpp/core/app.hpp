#pragma once

//
// app.hpp
//
// Application state and discrete actions. Continuous input stays on the
// capture session's direct path.
//

#include "capture/session.hpp"
#include "capture/stitcher.hpp"
#include "core/action.hpp"
#include "core/config.hpp"
#include "features.hpp"
#include "platform_types.hpp"
#include "record/gif.hpp"
#include "ui/preferences.hpp"
#include "ui/views/preferences.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string_view>

namespace snip::app {

inline constexpr size_t max_ini = 1024 * 1024;

bool valid(const char* utf8, size_t size) noexcept;

struct Document {
    char path[1024]{};
    char* data = nullptr;
    size_t size = 0;

    Document() = default;
    Document(const Document&) = delete;
    Document& operator=(const Document&) = delete;
    ~Document() noexcept { deinit(); }

    std::string_view bytes() const noexcept {
        return data ? std::string_view(data, size) : std::string_view{};
    }

    bool read(const Platform* plat) noexcept;

    void deinit() noexcept {
        if (data) {
            std::free(data);
            data = nullptr;
            size = 0;
        }
    }
};

struct CoreState {
    Platform platform{};
    config::Config cfg{};
    ui::prefs_schema::SchemaBuilder schema_builder{};
    ui::prefs_view::PrefsUi prefs{};
    capture::OverlaySession session;
    config::Config baseline{};
    std::optional<capture::stitcher::Stitcher> active_stitcher = std::nullopt;
#if SNIP_HAS_RECORD
    std::optional<record::GifEncoder> active_gif = std::nullopt;
#endif

    explicit CoreState(const Platform& plat) noexcept
        : platform(plat), session(&platform, &cfg) {}

    CoreState(const CoreState&) = delete;
    CoreState& operator=(const CoreState&) = delete;

    // A completed capture only touches the INI if a persistent tool changed.
    void store() noexcept;
};

bool save_config_file(CoreState* state) noexcept;
void load_settings(CoreState* state, bool reload) noexcept;
void dispatch(CoreState* state, actions::Action action);
void hotkey(CoreState* state, uint32_t slot);

} // namespace snip::app
