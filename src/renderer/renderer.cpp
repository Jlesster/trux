#include "trux/component/border.hpp"
#include "trux/component/component.hpp"
#include "trux/focus/focus_manager.hpp"
#include "trux/input/event.hpp"
#include "trux/layout/layout.hpp"
#include "trux/layout/position.hpp"
#include "trux/layout/region.hpp"
#include "trux/renderer/cell.hpp"
#include "trux/renderer/draw_command.hpp"
#include "trux/util/util.hpp"

#include <trux/renderer/renderer.hpp>

using namespace trux;

renderer::Renderer::Renderer(layout::Size size) : m_size(size) {
    m_front.resize(size);
    m_back.resize(size);
    m_owner.assign(static_cast<size_t>(size.width) * size.height, false);
}

void renderer::Renderer::begin_draw() {
    m_back.clear();
    std::fill(m_owner.begin(), m_owner.end(), false);
    m_commands.clear();
    m_handlers.clear();
    m_tick = std::chrono::milliseconds{0};
    m_focus.begin_frame();
    m_root = layout::init(m_size);
}

void renderer::Renderer::end_draw() {
    push_diagnostic_toast();
    resolve();
    coalesce_borders();
    m_batches = build_batches();
    m_focus.end_frame();
    sync_active();
}

void renderer::Renderer::sync_active() {
    const focus::FocusID focused = m_focus.focused();
    for(const Handler& h : m_handlers)
        if(h.set_active) h.set_active(focused && h.id == focused);
}

void renderer::Renderer::commit() { m_front = m_back; }

void renderer::Renderer::resize(layout::Size size) {
    if(size == m_size) return;

    m_size = size;
    m_front.resize(size);
    m_front.invalidate();
    m_back.resize(size);
    m_owner.assign(static_cast<size_t>(size.width) * size.height, false);
    layout::propagate_resize(size);
}
void renderer::Renderer::resize(layout::Region& root) {
    layout::propagate_resize(root, m_size);
}

renderer::CellBuffer& renderer::Renderer::back_buffer() noexcept {
    return m_back;
}

const renderer::CellBuffer& renderer::Renderer::back_buffer() const noexcept {
    return m_back;
}

const renderer::CellBuffer& renderer::Renderer::front_buffer() const noexcept {
    return m_front;
}

renderer::RenderBatches renderer::Renderer::build_batches() const {
    RenderBatches batches;

    auto changes = m_back.diff(m_front);
    int running_x = 0;

    for(const auto& change : changes) {
        if(!batches.empty()) {
            auto& batch = batches.back();
            if(change.position.y == batch.position.y &&
               change.position.x == running_x &&
               can_merge(batch.cells.back(), change.cell)) {
                batch.cells.push_back(change.cell);
                running_x += util::glyph_width(change.cell.glyph);
                continue;
            }
        }
        batches.push_back(
            RenderBatch{.position = change.position, .cells = {change.cell}});
        running_x = change.position.x + util::glyph_width(change.cell.glyph);
    }
    return batches;
}

bool renderer::Renderer::can_merge(const Cell& prev, const Cell& next) {
    return prev.foreground == next.foreground &&
           prev.background == next.background && prev.style == next.style;
}

void renderer::Renderer::put(layout::Position pos, Cell cell) {
    if(m_clip && !m_clip->contains(pos)) return;
    if(!m_back.contains(pos)) return;

    auto& dst = m_back.at(pos);
    dst.background = blend(dst.background, cell.background);
    dst.foreground = blend(dst.foreground, cell.foreground);

    if(cell.glyph != U' ') dst.glyph = cell.glyph;
    dst.style = cell.style;

    m_owner[static_cast<size_t>(pos.y) * m_size.width + pos.x] =
        m_current_modal;
}

void renderer::Renderer::put(layout::Position pos, char32_t c) {
    put(pos, Cell{.glyph = c});
}

void renderer::Renderer::put_opaque(layout::Position pos, Cell cell) {
    if(m_clip && !m_clip->contains(pos)) return;
    if(!m_back.contains(pos)) return;

    m_back.at(pos) = cell;
    m_owner[static_cast<size_t>(pos.y) * m_size.width + pos.x] =
        m_current_modal;
}

void renderer::Renderer::push(component::ComponentBase& component,
                              layout::Region area,
                              bool modal) {
    auto id = static_cast<focus::FocusID>(&component);
    push_generic(
        id,
        area,
        modal,
        component.handleable(),
        component.focusable(),
        typeid(component),
        [&] {
            component.set_active(m_focus.is_focused(id));
            component.build(area, m_commands);
        },
        [&component](const input::Event& e) { return component.handle(e); },
        [&component] { return component.captures_tab(); },
        [&component] { return component.captures_enter(); },
        [&component](bool active) { component.set_active(active); },
        &component);
}

void renderer::Renderer::push(layout::Split& split,
                              layout::Region area,
                              bool modal) {
    push_generic(
        static_cast<focus::FocusID>(&split),
        area,
        modal,
        false,
        false,
        typeid(split),
        [&] { split.build(area, m_commands); },
        [](const input::Event&) { return false; });
    for(auto& part : split) register_region(part, modal);
}

void renderer::Renderer::register_region(layout::Region region, bool modal) {
    auto* comp = region.component_ptr();
    if(!comp) return;

    if(auto* nested = comp->as_split()) {
        for(const auto& part : *nested) register_region(part, modal);
        return;
    }
    if(!comp->handleable()) return;
    auto id = static_cast<focus::FocusID>(comp);
    const bool focusable = comp->focusable();
    if(!modal && focusable) m_focus.register_focusable(id, region.rect());
    if(modal || focusable)
        m_handlers.push_back(
            Handler{id,
                    region,
                    modal,
                    [comp](const input::Event& e) { return comp->handle(e); },
                    [comp] { return comp->captures_tab(); },
                    [comp] { return comp->captures_enter(); },
                    &typeid(*comp),
                    comp,
                    nullptr,
                    [comp](bool active) { comp->set_active(active); }});
}

void renderer::Renderer::text(layout::Region region,
                              layout::Position pos,
                              std::string_view text) {
    auto current = region.absolute(pos);
    for(char c : text) {
        put(current, static_cast<char32_t>(c));
        current.x++;
    }
}

bool renderer::Renderer::dispatch(const input::Event& e) {
    if(e.kind == input::EventKind::Resize) {
        resize(e.resize);
        return true;
    }

    for(auto it = m_handlers.rbegin(); it != m_handlers.rend(); it++) {
        if(it->modal) return call_handler(*it, e);
    }

    if(e.kind == input::EventKind::Key && e.code == input::Key::Tab) {
        // Components that opt in (e.g. an editor indenting) get Tab
        // first; focus moves only if they decline it.
        for(auto it = m_handlers.rbegin(); it != m_handlers.rend(); it++) {
            if(m_focus.is_focused(it->id)) {
                if(it->captures_tab && it->captures_tab() &&
                   call_handler(*it, e))
                    return true;
                break;
            }
        }
        if(e.mods.has(input::Mod::Shift)) m_focus.focus_prev();
        else m_focus.focus_next();
        sync_active();
        return true;
    }

    if(e.kind == input::EventKind::Mouse &&
       e.mouse.kind == input::MouseKind::Press) {
        for(auto it = m_handlers.rbegin(); it != m_handlers.rend(); it++) {
            if(it->region.contains(e.mouse.position)) {
                m_focus.focus(it->id);
                sync_active();
                break;
            }
        }
    }

    for(auto it = m_handlers.rbegin(); it != m_handlers.rend(); it++) {
        if(!m_focus.is_focused(it->id)) continue;
        const bool handled = call_handler(*it, e);
        if(handled && e.kind == input::EventKind::Key &&
           e.code == input::Key::Enter &&
           !(it->captures_enter && it->captures_enter()))
            return false;
        return handled;
    }
    return false;
    return false;
}

void renderer::Renderer::build_failed(const std::type_info& type,
                                      layout::Region area,
                                      DrawCommandBuffer::Checkpoint cp) {
    // Unwinding already ran any OverlayScope destructors; rollback drops
    // everything the component recorded, so only the error box remains.
    m_commands.rollback(cp);
    const auto name = diag::short_type_name(type);
    const auto what = diag::describe_current_exception();
    diag::error(
        name,
        "build() threw: " + what,
        "component replaced by an error box; the rest of the UI is unaffected");
    diag::build_error_box(area, name, what, m_commands);
}

bool renderer::Renderer::call_handler(const Handler& handler,
                                      const input::Event& e) {
    try {
        return handler.fn(e);
    } catch(...) {
        diag::error(handler.type ? diag::short_type_name(*handler.type)
                                 : std::string("component"),
                    "handle() threw: " + diag::describe_current_exception(),
                    "event ignored");
        return false;
    }
}

void renderer::Renderer::push_diagnostic_toast() {
    using namespace std::chrono_literals;
    if(!m_diag_overlay || m_size.width < 12 || m_size.height < 1) return;
    auto d = diag::Log::get().latest(diag::Severity::Warn, 6000ms);
    if(!d) return;

    const bool is_error = d->severity >= diag::Severity::Error;
    std::string line = std::format(
        " {} {}: {}", diag::label(d->severity), d->source, d->message);
    if(d->count > 1) line += std::format("  (x{})", d->count);
    // One row: cut to width (by code point, never mid-sequence).
    int cols = 0;
    size_t bytes = 0;
    while(bytes < line.size() && cols < m_size.width - 2) {
        bytes = util::next_boundary(line, static_cast<int>(bytes));
        cols++;
    }
    if(bytes < line.size()) {
        line.resize(bytes);
        line += "…";
    }
    line += ' ';

    const style::Color bg = style::Color::Ansi(is_error ? 1 : 3);
    const style::Color fg = style::Color::Ansi(is_error ? 15 : 0);
    layout::Region row{
        {0,            m_size.height - 1},
        {m_size.width, 1                }
    };
    OverlayScope scope(m_commands, row);
    m_commands.push(Fill{
        row, Cell{.glyph = U' ', .foreground = fg, .background = bg}
    });
    m_commands.push(DrawText{
        .position = {0, m_size.height - 1},
        .text = m_commands.own(std::move(line)),
        .style = style::Style::Bold,
        .fg = fg,
        .bg = bg
    });
    request_tick(250ms);  // so the strip clears itself
}

void renderer::Renderer::resolve() {
    for(const auto* layer :
        {&m_commands.commands(), &m_commands.overlay_commands()}) {
        for(const auto& command : *layer) {
            std::visit(
                [this](const auto& cmd) {
                    using T = std::decay_t<decltype(cmd)>;

                    if constexpr(std::is_same_v<T, DrawText>) {
                        auto pos = cmd.position;
                        std::string_view rest = cmd.text;
                        while(auto decoded = util::decode_utf8(rest)) {
                            auto [cp, len] = *decoded;
                            int width = std::max(1, util::glyph_width(cp));
                            put(pos,
                                Cell{.glyph = cp,
                                     .foreground = cmd.fg,
                                     .background = cmd.bg,
                                     .style = cmd.style});
                            for(int i = 1; i < width; i++)
                                put({pos.x + i, pos.y},
                                    Cell{.glyph = kContinuationGlyph});
                            pos.x += util::glyph_width(cp);
                            rest.remove_prefix(len);
                        }
                    } else if constexpr(std::is_same_v<T, DrawCell>) {
                        put(cmd.position, cmd.cell);
                    } else if constexpr(std::is_same_v<T, Fill>) {
                        auto [x, y] = cmd.region.position();
                        auto [w, h] = cmd.region.size();
                        for(int row = 0; row < h; row++) {
                            for(int col = 0; col < w; col++) {
                                put_opaque({x + col, y + row}, cmd.cell);
                            }
                        }
                    } else if constexpr(std::is_same_v<T, SetClip>) {
                        set_clip(cmd.region);
                        m_current_modal = cmd.modal;
                    } else if constexpr(std::is_same_v<T, ClearClip>) {
                        clear_clip();
                    }
                },
                command);
        }
        if(!m_clip_stack.empty())
            diag::warn("Renderer",
                       std::format("{} SetClip(s) never cleared by the end of "
                                   "a draw layer; a component's build() "
                                   "probably threw or returned early",
                                   m_clip_stack.size()));
        reset_clips();
    }
}

void renderer::Renderer::coalesce_borders() {
    auto size = m_back.size();
    if(size.width <= 0 || size.height <= 0) return;

    auto count =
        static_cast<size_t>(size.width) * static_cast<size_t>(size.height);
    std::vector<component::Classified> classified(count);

    auto idx = [&](int x, int y) {
        return static_cast<size_t>(y) * size.width + x;
    };

    for(int y = 0; y < size.height; y++)
        for(int x = 0; x < size.width; x++)
            classified[idx(x, y)] =
                component::classify_border_glyph(m_back.at({x, y}).glyph);

    for(int y = 0; y < size.height; y++) {
        for(int x = 0; x < size.width; x++) {
            auto& self = classified[idx(x, y)];
            if(!self.is_border) continue;

            uint8_t merged = self.mask;
            auto try_connect =
                [&](int nx, int ny, uint8_t toward, uint8_t back) {
                    if(nx < 0 || ny < 0 || nx >= size.width ||
                       ny >= size.height)
                        return;
                    auto& n = classified[idx(nx, ny)];
                    if(n.is_border && (n.mask & back) &&
                       m_owner[idx(nx, ny)] == m_owner[idx(x, y)])
                        merged |= toward;
                };
            try_connect(x, y - 1, component::North, component::South);
            try_connect(x, y + 1, component::South, component::North);
            try_connect(x - 1, y, component::West, component::East);
            try_connect(x + 1, y, component::East, component::West);

            if(merged == self.mask) continue;
            auto glyph = component::glyph_for_mask(
                component::junctions_for(self.style), merged);
            if(glyph != U'\0') m_back.at({x, y}).glyph = glyph;
        }
    }
}

void renderer::Renderer::set_clip(layout::Region region) {
    m_clip_stack.push_back({m_clip, m_current_modal});
    if(!m_clip) {
        m_clip = region;
        return;
    }

    auto a = m_clip->rect();
    auto b = region.rect();

    int x0 = std::max(a.position.x, b.position.x);
    int y0 = std::max(a.position.y, b.position.y);
    int x1 = std::min(a.position.x + a.size.width, b.position.x + b.size.width);
    int y1 =
        std::min(a.position.y + a.size.height, b.position.y + b.size.height);

    m_clip = layout::Region{
        {x0, y0},
        {std::max(0, x1 - x0), std::max(0, y1 - y0)}
    };
}

void renderer::Renderer::clear_clip() {
    if(m_clip_stack.empty()) {
        TRUX_WARN_ONCE("Renderer", "ClearClip without a matching SetClip");
        m_clip.reset();
        m_current_modal = false;
        return;
    }
    m_clip = std::move(m_clip_stack.back().clip);
    m_current_modal = m_clip_stack.back().modal;
    m_clip_stack.pop_back();
}

void renderer::Renderer::reset_clips() {
    m_clip.reset();
    m_clip_stack.clear();
    m_current_modal = false;
}
