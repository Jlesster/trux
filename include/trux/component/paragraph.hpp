/// @file paragraph.hpp
/// @brief Paragraph: word-wrapped, vertically-scrollable block text.

#pragma once

#include "trux/component/border.hpp"
#include "trux/component/component_flags.hpp"
#include "trux/input/event.hpp"
#include "trux/renderer/draw_command_buffer.hpp"
#include "trux/style/color.hpp"
#include "trux/style/style.hpp"

#include <algorithm>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace trux::component {

/// Displays `text` word-wrapped to the component's width and
/// vertically scrollable via Up/Down. Rewraps on every build() (to
/// the current width), so `text` and `offset` may change between
/// frames. Both are plain owned fields, so a default-constructed
/// Paragraph can sit in a struct and be filled in later
/// (`ui.notes.text = "..."`).
struct Paragraph {
    Paragraph() = default;

    /// Constructs a paragraph showing `text` (copied).
    explicit Paragraph(std::string text)
        : text(std::move(text)) {}

    /// The text to wrap and display.
    std::string text;
    /// Index of the first visible wrapped line; clamped during build().
    mutable int offset = 0;

    /// The title to be displayed, with styling
    Title title;

    style::Style text_style{style::Style::None};
    /// Foreground color; unset keeps the default (see component::Color).
    std::optional<style::Color> text_color;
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

    /// Whether Tab/Shift+Tab can land on this paragraph (and a mouse
    /// click can focus it). Set false for static, non-interactive text;
    /// the paragraph then never steals focus, though Up/Down still
    /// scroll it if it is focused by other means.
    bool focusable = true;

    /// Content height from the most recent build(); reserved for
    /// callers wanting to know the visible line count.
    mutable int last_height{0};
    /// Word-wrapped lines from the most recent build(), cached so
    /// callers can inspect what was actually rendered.
    mutable std::vector<std::string> m_lines;

    /// Re-wraps `text` to the content width, clamps `scroll_offset`,
    /// and draws the visible slice of wrapped lines.
    void build(layout::Region area, renderer::DrawCommandBuffer& cmd) const {
        auto content = area;
        if(auto border = active_border(flags)) {
            build_border(area, *border, cmd, border_color);
            build_title(area, title, border_color, cmd);
            content = inset(area);
        }

        auto [w, h] = content.size();
        if(w <= 0 || h <= 0) return;
        last_height = h;

        m_lines = wrap(text, w);
        int max_offset = std::max(0, static_cast<int>(m_lines.size()) - h);
        offset = std::clamp(offset, 0, max_offset);

        auto pos = content.position();
        size_t begin = static_cast<size_t>(offset);
        size_t end = std::min(m_lines.size(), begin + static_cast<size_t>(h));
        for(size_t i = begin; i < end; i++) {
            renderer::DrawText t{
                .position = pos,
                .text = m_lines[i],
                .style = text_style,
            };
            if(text_color) t.fg = *text_color;
            cmd.push(t);
            pos.y++;
        }
    }

    /// Up scrolls up one line (clamped at 0); Down scrolls down one
    /// line (unclamped here — clamped against content on the next
    /// build()). Returns whether the event was consumed.
    [[nodiscard]]
    bool handle(const input::Event& event) {
        switch(event.code) {
            case input::Key::Up: offset = std::max(0, offset - 1); return true;
            case input::Key::Down: offset++; return true;
            default: return false;
        }
    }

private:
    /// Greedily word-wraps `text` (splitting on whitespace) into
    /// lines no wider than `width` columns. Note: uses byte length,
    /// not display width, so this assumes ASCII-ish content.
    [[nodiscard]]
    static std::vector<std::string> wrap(const std::string& text, int width) {
        std::vector<std::string> lines;
        std::istringstream words(text);
        std::string word, line;
        while(words >> word) {
            if(line.empty()) line = word;
            else if(line.size() + 1 + word.size() <= static_cast<size_t>(width))
                line += " " + word;
            else {
                lines.push_back(line);
                line = word;
            }
        }
        if(!line.empty()) lines.push_back(line);
        return lines;
    }
};

}  // namespace trux::component
