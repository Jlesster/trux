/// @file dropdown.hpp
/// @brief Dropdown: a closed/open selector — collapsed it shows only
///        the current selection, and Enter/Space expands it into a
///        scrollable option list.

#pragma once

#include "trux/component/border.hpp"
#include "trux/component/component_flags.hpp"
#include "trux/component/item_view.hpp"
#include "trux/component/look.hpp"
#include "trux/diag/diag.hpp"
#include "trux/input/event.hpp"
#include "trux/input/key.hpp"
#include "trux/renderer/draw_command.hpp"
#include "trux/renderer/draw_command_buffer.hpp"
#include "trux/style/color.hpp"
#include "trux/style/style.hpp"

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace trux::component {

/// A collapsible single-selection list. While closed (the default),
/// only the currently selected option is drawn. Enter or Space opens
/// it, revealing a vertically-scrollable list where Up/Down (or j/k)
/// move the selection, and Enter/Space/Escape close it again.
///
/// A default-constructed Dropdown is unbound: it draws `--` and
/// consumes no events. The option range is held by pointer and must
/// outlive the dropdown. `selection`, `open` and `offset` are plain
/// owned fields; the selected option's text is also owned and exposed
/// through value().
struct Dropdown {
    Dropdown() = default;

    /// Binds the dropdown to an external `options` range. `proj` maps
    /// an option to something convertible to std::string_view.
    template <typename R, typename Proj = std::identity>
        requires(!std::same_as<std::remove_cvref_t<R>, Dropdown> &&
                 !std::same_as<Proj, Look>)
    explicit Dropdown(R& options, Proj proj = {}) {
        bind(options, std::move(proj));
    }

    /// Same as above, additionally applying `look` (border, colours, title).
    template <typename R, typename Proj = std::identity>
        requires(!std::same_as<std::remove_cvref_t<R>, Dropdown>)
    explicit Dropdown(R& options, const Look& look, Proj proj = {})
        : Dropdown(options, std::move(proj)) {
        apply_look(*this, look);
    }

    /// (Re)binds to `options`, keeping selection, open state and offset.
    template <typename R, typename Proj = std::identity>
    void bind(R& options, Proj proj = {}) {
        view.bind(options, std::move(proj));
        sync_value();
    }

    /// Number of bound options; 0 while unbound.
    size_t size() const { return view.size(); }

    /// The title to be displayed, with styling
    Title title;

    /// Type-erased view of the bound range and projection.
    ItemView view;

    /// Index of the currently selected option. Owned by the dropdown,
    /// so it can drift from the bound range when options are removed;
    /// it is re-clamped by build(), handle() and clamp().
    mutable int selection{0};
    /// Whether the option list is currently expanded.
    bool open{false};

    /// Style applied to the highlighted option while open.
    style::Style selection_style{style::Style::Reverse};
    ComponentFlags flags{};
    /// Whether this is the currently focused (active) panel, as of the
    /// last time Renderer updated focus. Always false for a component
    /// that can't take focus.
    [[nodiscard]]
    bool is_active() const noexcept {
        return flags.active;
    }
    style::Color border_color{255, 255, 255, 255};
    /// Border color used when unfocused (see component::BorderColor).
    std::optional<style::Color> border_color_fixed;
    /// Border color used while focused; falls back to
    /// `border_color_fixed` when unset.
    std::optional<style::Color> border_color_active;
    /// Foreground for options; unset keeps the default.
    std::optional<style::Color> text_color;
    /// Foreground for the highlighted option while open; falls back to
    /// `text_color`.
    OptColor selection_color;
    /// While open, drawn in front of the selected row (the one at `selection`),
    /// shifting that row's content right by the prefix's display width; other
    /// rows are untouched. Unset (the default) draws no prefix. Takes
    /// the selected row's style and colour.
    std::optional<std::string> prefix;
    /// Height of the list while open (border included). Unset fits every
    /// option; always clamped to the room on screen, so a long list is
    /// capped there and scrolls. Use layout::kFill to take all of it.
    std::optional<int> expanded_height;

    /// Rows the dropdown occupies while closed: the selection line, plus
    /// the border's top and bottom when one is set.
    int collapsed_height() const { return active_border(flags) ? 3 : 1; }

    /// Rows used while open: `expanded_height` if set, otherwise enough
    /// for every option (plus the border rows, if any).
    int open_height() const {
        return expanded_height.value_or(std::max(
            collapsed_height(),
            static_cast<int>(size()) + (active_border(flags) ? 2 : 0)));
    }

    /// While open, Tab goes to handle() (which swallows it) instead of
    /// moving focus away and leaving the list expanded.
    bool captures_tab() const { return open; }

    /// Index of the first visible option while open; clamped during build().
    mutable int offset = 0;
    /// Per-item foreground overrides; see set_color()/color_for().
    ItemColors item_colors;

    /// Sets the foreground color for the item at `index`, overriding
    /// `text_color` for that item. Pass std::nullopt to go back to the
    /// component-wide color.
    void set_color(size_t index, std::optional<style::Color> color) {
        item_colors.set(index, color);
    }

    /// The color override for the item at `index`, if one was set.
    std::optional<style::Color> color_for(size_t index) const {
        return item_colors.get(index);
    }

    /// Content height from the most recent build(), used by
    /// handle()'s keep_visible() to scroll the selection into view.
    mutable int last_height{0};

    /// Pulls `selection` back into [0, size()-1] (0 when empty).
    /// Called automatically by build() and handle().
    void clamp() const {
        selection =
            std::clamp(selection, 0, std::max(0, static_cast<int>(size()) - 1));
    }

    /// Owned copy of the currently selected option's text. Empty while
    /// unbound or when there are no options. Also re-clamps `selection`,
    /// so it is safe to call after externally shrinking the options.
    std::string value() const {
        sync_value();
        return selection_value_;
    }

    /// While closed, draws only the selected option's text (or `--`
    /// if there are no options). While open, clamps `offset` and draws
    /// the visible slice of options, highlighting `selection`.
    void build(layout::Region area, renderer::DrawCommandBuffer& cmd) const {
        if(!view.bound())
            TRUX_WARN_ONCE("Dropdown",
                           "built while unbound: nothing will be drawn until "
                           "bind(items) is called");
        // The split always sees the closed footprint, so toggling never
        // moves a sibling.
        area.request_size({.height = collapsed_height()});

        // Open: paint a taller frame on the overlay layer, over whatever
        // it lands on. It grows down unless that doesn't fit and there is
        // more room above, in which case it grows up from our bottom edge.
        auto frame = area;
        std::optional<renderer::OverlayScope> overlay;
        if(open) {
            auto [x, y] = area.position();
            auto [w, h] = area.size();
            auto screen = area.root_rect();
            int want = open_height();
            int below = screen.position.y + screen.size.height - y;
            int above = y + h - screen.position.y;
            bool up = want > below && above > below;
            int rows = std::clamp(want, h, std::max(h, up ? above : below));
            frame = layout::Region{
                {x, up ? y + h - rows : y},
                {w, rows                 }
            };
            overlay.emplace(cmd, frame);
        }

        auto content = frame;
        if(auto border = active_border(flags)) {
            build_border(frame, *border, cmd, border_color);
            build_title(frame, title, border_color, cmd);
            content = inset(frame);
        }

        sync_value();
        auto pos = content.position();
        if(!open) {
            if(size() == 0 || static_cast<size_t>(selection) >= size()) {
                cmd.push(renderer::DrawText{
                    .position = pos,
                    .text = std::string_view{"--"},
                });
            } else {
                view.draw(static_cast<size_t>(selection),
                          pos,
                          style::Style::None,
                          cmd,
                          color_for(static_cast<size_t>(selection))
                              ? color_for(static_cast<size_t>(selection))
                              : text_color);
            }
            return;
        }
        auto [w, h] = content.size();
        last_height = h;

        int max_offset = std::max(0, static_cast<int>(size()) - h);
        offset = std::clamp(offset, 0, max_offset);

        size_t begin = static_cast<size_t>(offset);
        size_t end =
            std::min(size(), begin + static_cast<size_t>(std::max(h, 0)));
        for(size_t i = begin; i < end; i++) {
            const bool selected = static_cast<int>(i) == selection;
            const auto row_style =
                selected ? selection_style : style::Style::None;
            const auto row_fg =
                (selected && selection_color)
                    ? selection_color
                    : (color_for(i) ? color_for(i) : text_color);
            auto row_pos =
                selected ? draw_prefix(prefix, pos, row_style, row_fg, cmd)
                         : pos;
            view.draw(i, row_pos, row_style, cmd, row_fg);
            pos.y++;
        }
    }

    /// While closed: Enter/Space opens the list. While open: Up/k and
    /// Down/j move `selection` (wrapping) and scroll to keep it visible;
    /// Enter/Space/Escape close it; any other key is consumed without
    /// effect. Returns whether the event was consumed.
    [[nodiscard]]
    bool handle(const input::Event& event) {
        if(size() == 0) return false;
        sync_value();

        if(!open) {
            switch(event.code) {
                case input::Key::Enter:
                case static_cast<char32_t>(' '): open = true; return true;
                default: return false;
            }
        }

        auto keep_visible = [this] {
            if(selection < offset) {
                offset = selection;
            } else if(last_height > 0 && selection >= offset + last_height) {
                offset = selection - last_height + 1;
            }
        };

        switch(event.code) {
            case input::Key::Up:
            case static_cast<char32_t>('k'):
                selection = (selection == 0) ? static_cast<int>(size()) - 1
                                             : selection - 1;
                keep_visible();
                sync_value();
                return true;

            case input::Key::Down:
            case static_cast<char32_t>('j'):
                selection = (selection == static_cast<int>(size()) - 1)
                                ? 0
                                : selection + 1;
                keep_visible();
                sync_value();
                return true;

            case input::Key::Enter:
            case static_cast<char32_t>(' '):
            case input::Key::Escape: open = false; return true;

            default: return true;
        }
    }

private:
    /// Owned copy of the selected option's text; kept in sync by
    /// sync_value().
    mutable std::string selection_value_;

    /// Re-clamps `selection` and refreshes `selection_value_` from the
    /// bound options (empty while unbound or when there are none).
    void sync_value() const {
        clamp();
        selection_value_ = size() == 0
                               ? std::string{}
                               : view.text(static_cast<size_t>(selection));
    }
};
}  // namespace trux::component
