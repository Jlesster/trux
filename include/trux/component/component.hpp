/// @file component.hpp
/// @brief Core component machinery: the `|`-based FlagModifier syntax
///        for styling components inline, the ComponentBase/
///        ComponentWrapper type-erasure used to store heterogeneous
///        components (e.g. in Split), and the generic two-way
///        Container split.

#pragma once

#include "trux/component/component_flags.hpp"
#include "trux/input/event.hpp"
#include "trux/layout/region.hpp"
#include "trux/renderer/draw_command_buffer.hpp"
#include "trux/style/color.hpp"

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>

/// Color enum to be passed as the index in color functions, matches ANSI
/// coloring, indexed from 0-15. 0-7 are dark while 8-15 are bright counterparts
enum class AnsiColor {
    BLACK,
    RED,
    GREEN,
    YELLOW,
    BLUE,
    MAGENTA,
    CYAN,
    WHITE,
    GRAY,
    B_RED,
    B_GREEN,
    B_YELLOW,
    B_BLUE,
    B_MAGENTA,
    B_CYAN,
    B_WHITE,
};

namespace trux::component {

struct OptColor : std::optional<style::Color> {
    using Base = std::optional<style::Color>;
    using Base::Base;       // keeps Color / nullopt construction
    using Base::operator=;  // keeps = Color, = nullopt

    constexpr OptColor() = default;
    constexpr OptColor(AnsiColor c) noexcept
        : Base(style::Color::Ansi(
              static_cast<uint8_t>(std::clamp(static_cast<int>(c), 0, 255)))) {}
    constexpr OptColor& operator=(AnsiColor c) noexcept {
        Base::operator=(OptColor{c}.value());
        return *this;
    }
};

/// Satisfied by any component exposing a `border_color` member that
/// can be assigned a style::Color. Renderer::push() uses this to
/// automatically recolor a component's border on focus change.
template <typename T>
concept HasBorderColor = requires(T& t, style::Color c) { t.border_color = c; };

/// A single Flag wrapped for use with the `|`/`|=` operators below,
/// letting components be styled inline, e.g. `Label{"hi"} |
/// BorderRounded | Bold`. See the predefined constants (BorderRounded,
/// Bold, etc.) below.
struct FlagModifier {
    Flag flag;

    /// Sets this modifier's flag on `target.flags`.
    template <ComponentType T> constexpr void apply(T& target) const {
        target.flags.add(flag);
    }

    /// Clears this modifier's flag on `target.flags`.
    template <ComponentType T> constexpr void clear(T& target) const {
        target.flags.remove(flag);
    }
};

/// Applies `modifier` to a temporary `component` and returns it,
/// enabling the `Label{"hi"} | Bold` construction idiom.
template <ComponentType T>
[[nodiscard]]
constexpr T operator|(T&& component, FlagModifier modifier)
    requires(!std::is_lvalue_reference_v<T>)
{
    modifier.apply(component);
    return component;
}

/// Applies `modifier` to an lvalue `component` in place and returns
/// it by reference.
template <ComponentType T>
[[nodiscard]]
constexpr T& operator|(T& component, FlagModifier modifier) {
    modifier.apply(component);
    return component;
}

/// Applies `modifier` to `component` in place.
template <ComponentType T>
constexpr T& operator|=(T& component, FlagModifier modifier) {
    modifier.apply(component);
    return component;
}

/// Combines two FlagModifiers into one carrying both flags, so chains
/// like `BorderRounded | Bold` compose before being applied to a component.
[[nodiscard]]
constexpr FlagModifier operator|(FlagModifier lhs, FlagModifier rhs) {
    return FlagModifier{lhs.flag | rhs.flag};
}

/// @name Predefined flag modifiers
/// Ready-to-use FlagModifier constants for each Flag, for the
/// `component | Modifier` styling idiom.
/// @{
inline constexpr FlagModifier BorderRounded{Flag::BorderRounded};
inline constexpr FlagModifier BorderSingle{Flag::BorderSingle};
inline constexpr FlagModifier BorderDouble{Flag::BorderDouble};
inline constexpr FlagModifier BorderBlock{Flag::BorderBlock};

inline constexpr FlagModifier Bold{Flag::Bold};
inline constexpr FlagModifier Italic{Flag::Italic};
inline constexpr FlagModifier Underline{Flag::Underline};
/// @}

/// A general modifier for the `component | Modifier` idiom: optional
/// style flags plus an optional foreground color. Produced by Color()
/// below and by combining a FlagModifier with one (`BorderRounded |
/// Color(2)`). Fields a component doesn't have are silently skipped.
struct Modifier {
    Flag flag{Flag::None};
    std::optional<style::Color> text_fg;
    std::optional<style::Color> selection_fg;
    std::optional<style::Color> border_fg;
    std::optional<style::Color> border_active_fg;

    constexpr Modifier() = default;
    /// Implicit, so a FlagModifier combines with a Modifier via `|`.
    constexpr Modifier(FlagModifier m)  // NOLINT(google-explicit-constructor)
        : flag(m.flag) {}

    /// Lets Color(...) / BorderColor(...) stand in for a plain style::Color,
    /// e.g. `title.fg = component::Color(AnsiColor::MAGENTA)`.
    constexpr
    operator style::Color() const {  // NOLINT(google-explicit-constructor)
        if(text_fg) return *text_fg;
        if(border_fg) return *border_fg;
        return style::Color{255, 255, 255, 255};
    }

    /// Sets the flag, and any color fields the component exposes:
    /// `text_color` and/or `selection_color` (std::optional<style::Color>).
    template <ComponentType T> constexpr void apply(T& target) const {
        target.flags.add(flag);
        if constexpr(requires { target.text_color = *text_fg; })
            if(text_fg) target.text_color = *text_fg;
        if constexpr(requires { target.selection_color = *selection_fg; })
            if(selection_fg) target.selection_color = *selection_fg;
        if(border_fg) {
            if constexpr(requires { target.border_color = *border_fg; })
                target.border_color = *border_fg;
            if constexpr(requires { target.border_color_fixed = *border_fg; })
                target.border_color_fixed = *border_fg;
        }
        if constexpr(requires {
                         target.border_color_active = *border_active_fg;
                     })
            if(border_active_fg) target.border_color_active = *border_active_fg;
    }
};

/// Merges two modifiers: flags are OR'd, and colors set on `rhs` win.
[[nodiscard]]
constexpr Modifier operator|(Modifier lhs, Modifier rhs) {
    Modifier out = lhs;
    out.flag = lhs.flag | rhs.flag;
    if(rhs.text_fg) out.text_fg = rhs.text_fg;
    if(rhs.selection_fg) out.selection_fg = rhs.selection_fg;
    if(rhs.border_fg) out.border_fg = rhs.border_fg;
    if(rhs.border_active_fg) out.border_active_fg = rhs.border_active_fg;
    return out;
}

template <ComponentType T>
[[nodiscard]]
constexpr T operator|(T&& component, Modifier modifier)
    requires(!std::is_lvalue_reference_v<T>)
{
    modifier.apply(component);
    return component;
}

template <ComponentType T>
[[nodiscard]]
constexpr T& operator|(T& component, Modifier modifier) {
    modifier.apply(component);
    return component;
}

template <ComponentType T>
constexpr T& operator|=(T& component, Modifier modifier) {
    modifier.apply(component);
    return component;
}

namespace detail {
/// Braced truecolor argument for Color({r, g, b}) / Color({r, g, b, a}).
/// Plain ints, so `Color({r, g, b})` with int variables doesn't narrow.
struct Rgb {
    int r{}, g{}, b{};
    int a{255};
};

constexpr uint8_t channel(int v) {
    return static_cast<uint8_t>(std::clamp(v, 0, 255));
}
}  // namespace detail

/// Sets a component's text and selection foreground to a terminal
/// palette color (0-15 follow the terminal theme, 16-255 are the
/// color cube / grayscale): `component::Color(2)`.
[[nodiscard]] constexpr Modifier Color(AnsiColor color) {
    auto c = style::Color::Ansi(detail::channel(static_cast<int>(color)));
    Modifier m;
    m.text_fg = m.selection_fg = c;
    return m;
}

/// Truecolor form: `component::Color({160, 0, 160})` or `{r, g, b, a}`.
[[nodiscard]] constexpr Modifier Color(detail::Rgb rgb) {
    style::Color c{detail::channel(rgb.r),
                   detail::channel(rgb.g),
                   detail::channel(rgb.b),
                   detail::channel(rgb.a)};
    Modifier m;
    m.text_fg = m.selection_fg = c;
    return m;
}

/// Convenience form: `component::Color(160, 0, 160)`.
[[nodiscard]] constexpr Modifier Color(int r, int g, int b, int a = 255) {
    return Color(detail::Rgb{r, g, b, a});
}

/// Border-only counterparts of Color():
/// `component::BorderColor(AnsiColor::RED)`,
/// `component::BorderColor({160, 0, 160})`, `BorderColor(160, 0, 160)`. Unlike
/// assigning `border_color` directly, this survives the focus recolor in
/// Renderer::push().
///
/// The optional `active` argument sets the color used while the component
/// has focus; one-argument calls use `color` for both states.
[[nodiscard]] constexpr Modifier BorderColor(AnsiColor color,
                                             AnsiColor active) {
    Modifier m;
    m.border_fg = style::Color::Ansi(detail::channel(static_cast<int>(color)));
    m.border_active_fg =
        style::Color::Ansi(detail::channel(static_cast<int>(active)));
    return m;
}
[[nodiscard]] constexpr Modifier BorderColor(AnsiColor color) {
    return BorderColor(color, color);
}
[[nodiscard]] constexpr Modifier BorderColor(detail::Rgb rgb,
                                             detail::Rgb active) {
    Modifier m;
    m.border_fg = style::Color{detail::channel(rgb.r),
                               detail::channel(rgb.g),
                               detail::channel(rgb.b),
                               detail::channel(rgb.a)};
    m.border_active_fg = style::Color{detail::channel(active.r),
                                      detail::channel(active.g),
                                      detail::channel(active.b),
                                      detail::channel(active.a)};
    return m;
}
[[nodiscard]] constexpr Modifier BorderColor(detail::Rgb rgb) {
    return BorderColor(rgb, rgb);
}
[[nodiscard]] constexpr Modifier BorderColor(int r, int g, int b, int a = 255) {
    return BorderColor(detail::Rgb{r, g, b, a});
}

namespace detail {
/// Tells `c` whether it is the active (focused) panel: calls its
/// `set_active(bool)` member if it has one (e.g. Split, which also has
/// to update its leaves), otherwise just sets `c.flags.active`.
template <ComponentType T> void set_active(T& c, bool active) {
    if constexpr(requires { c.set_active(active); }) c.set_active(active);
    else c.flags.active = active;
}
}  // namespace detail

/// Type-erased base class for components, used wherever heterogeneous
/// components must be stored behind a single pointer type (e.g.
/// Split's tree, Container). Prefer working with concrete component
/// types and the ComponentType concept directly when type erasure
/// isn't needed. See ComponentWrapper for the concrete-to-base bridge.
struct ComponentBase {
    virtual ~ComponentBase() = default;
    /// Builds this component's draw commands into `area`.
    virtual void build(layout::Region area,
                       renderer::DrawCommandBuffer& cmd) = 0;
    /// Handles an input event; returns whether it was consumed.
    /// Default implementation never consumes (see handleable()).
    virtual bool handle(const input::Event&) { return false; }
    /// Whether this component actually wants input dispatched to it
    /// (i.e. whether the wrapped type satisfies input::Handleable).
    virtual bool handleable() const { return false; }
    /// Whether this component participates in focus: it is a Tab stop,
    /// and a mouse press on it moves focus to it. Defaults to
    /// handleable(); a handleable component can opt out by exposing a
    /// `focusable` member (see ComponentWrapper::focusable()).
    virtual bool focusable() const { return handleable(); }
    /// Whether Tab/Shift+Tab should be offered to this component's
    /// handle() before the renderer uses them for focus traversal.
    /// Only components that define `captures_tab() const` opt in.
    virtual bool captures_tab() const { return false; }

    virtual bool captures_enter() const { return false; }

    /// Returns this component as a layout::Split if it is one,
    /// otherwise nullptr. Lets callers special-case splits without a
    /// full type-erased visitor.
    virtual const layout::Split* as_split() const { return nullptr; }

    /// The component's current style/border flags.
    virtual const ComponentFlags& flags() const = 0;

    /// Whether this component is the currently focused (active) panel,
    /// as last reported by Renderer through set_active().
    virtual bool is_active() const { return flags().active; }
    /// Called by Renderer whenever this component gains or loses focus.
    /// ComponentWrapper implements it; a class deriving ComponentBase
    /// directly must override it (and is_active()) to track focus.
    virtual void set_active(bool /*active*/) {}

    /// @name Type-erased inspection
    /// What you can read from a component without knowing its concrete
    /// type, e.g. through Renderer::focused_component(). Each returns
    /// std::nullopt when the component has no such notion, so
    /// `base->index()` on a TextInput is nullopt rather than garbage.
    /// ComponentWrapper fills these in from the wrapped type's members;
    /// a class deriving ComponentBase directly can override them.
    /// @{

    /// Number of bound items (Menu, Dropdown, List, Checkbox).
    virtual std::optional<size_t> item_count() const { return std::nullopt; }
    /// The selected item (Menu, Dropdown) or the cursor row (Checkbox).
    virtual std::optional<size_t> index() const { return std::nullopt; }
    /// Projected text of item `i`; nullopt if `i` is out of range.
    virtual std::optional<std::string> item_text(size_t /*i*/) const {
        return std::nullopt;
    }
    /// The component's current value as text: the selected item
    /// (Menu, Dropdown), the contents (TextInput, TextArea), or the
    /// text shown (Paragraph, Label).
    virtual std::optional<std::string> value() const { return std::nullopt; }
    /// Whether item `i` is checked (Checkbox); nullopt for anything else
    /// or if `i` is out of range.
    virtual std::optional<bool> checked(size_t /*i*/) const {
        return std::nullopt;
    }
    /// Index of the first visible item or line, for scrollable components.
    virtual std::optional<size_t> scroll_offset() const { return std::nullopt; }
    /// @}
};

namespace detail {
// Duck-typed inspection of a concrete component `c`, shared by
// ComponentWrapper and inspector_for(). Anything with
// active_component() (component::Split) forwards to its active pane.
template <typename T> std::optional<size_t> item_count(const T& c) {
    if constexpr(requires { c.active_component(); }) {
        auto* a = c.active_component();
        return a ? a->item_count() : std::nullopt;
    } else if constexpr(requires { c.view.size(); }) {
        return static_cast<size_t>(c.view.size());
    } else return std::nullopt;
}
template <typename T> std::optional<size_t> index(const T& c) {
    if constexpr(requires { c.active_component(); }) {
        auto* a = c.active_component();
        return a ? a->index() : std::nullopt;
    } else if constexpr(requires {
                            c.view;
                            c.selection;
                        }) {
        return static_cast<size_t>(
            std::max<long long>(0, static_cast<long long>(c.selection)));
    } else if constexpr(requires {
                            c.view;
                            c.cursor;
                        }) {
        return static_cast<size_t>(
            std::max<long long>(0, static_cast<long long>(c.cursor)));
    } else return std::nullopt;
}
template <typename T>
std::optional<std::string> item_text(const T& c, size_t i) {
    if constexpr(requires { c.active_component(); }) {
        auto* a = c.active_component();
        return a ? a->item_text(i) : std::nullopt;
    } else if constexpr(requires { c.view.text(i); }) {
        if(i >= c.view.size()) return std::nullopt;
        return c.view.text(i);
    } else return std::nullopt;
}
template <typename T> std::optional<std::string> value(const T& c) {
    if constexpr(requires { c.active_component(); }) {
        auto* a = c.active_component();
        return a ? a->value() : std::nullopt;
    } else if constexpr(requires { std::string(c.value()); }) {
        return std::string(c.value());  // Dropdown
    } else if constexpr(requires { std::string(c.text()); }) {
        return std::string(c.text());  // TextArea
    } else if constexpr(requires { std::string(c.value); }) {
        return std::string(c.value);  // TextInput
    } else if constexpr(requires { std::string(c.text); }) {
        return std::string(c.text);  // Paragraph, Label
    } else if constexpr(requires {
                            c.view.text(size_t{});
                            c.selection;
                        }) {
        const auto sel = static_cast<size_t>(
            std::max<long long>(0, static_cast<long long>(c.selection)));
        if(sel >= c.view.size()) return std::nullopt;  // Menu
        return c.view.text(sel);
    } else return std::nullopt;
}
template <typename T> std::optional<bool> checked(const T& c, size_t i) {
    if constexpr(requires { c.active_component(); }) {
        auto* a = c.active_component();
        return a ? a->checked(i) : std::nullopt;
    } else if constexpr(requires {
                            c.is_checked(i);
                            c.view.size();
                        }) {
        if(i >= c.view.size()) return std::nullopt;
        return static_cast<bool>(c.is_checked(i));
    } else return std::nullopt;
}
template <typename T> std::optional<size_t> scroll_offset(const T& c) {
    if constexpr(requires { c.active_component(); }) {
        auto* a = c.active_component();
        return a ? a->scroll_offset() : std::nullopt;
    } else if constexpr(requires { static_cast<long long>(c.offset); }) {
        return static_cast<size_t>(
            std::max<long long>(0, static_cast<long long>(c.offset)));
    } else return std::nullopt;
}
}  // namespace detail

/// The ComponentBase inspection accessors for a component that has no
/// ComponentBase: one static table of function pointers per type, so
/// Renderer can answer index()/value()/... for `push(menu, area)`
/// without allocating. Each takes the component's address.
struct Inspector {
    std::optional<size_t> (*item_count)(const void*);
    std::optional<size_t> (*index)(const void*);
    std::optional<std::string> (*item_text)(const void*, size_t);
    std::optional<std::string> (*value)(const void*);
    std::optional<bool> (*checked)(const void*, size_t);
    std::optional<size_t> (*scroll_offset)(const void*);
};

template <ComponentType T>
inline constexpr Inspector inspector_v{
    [](const void* p) { return detail::item_count(*static_cast<const T*>(p)); },
    [](const void* p) { return detail::index(*static_cast<const T*>(p)); },
    [](const void* p, size_t i) {
        return detail::item_text(*static_cast<const T*>(p), i);
    },
    [](const void* p) { return detail::value(*static_cast<const T*>(p)); },
    [](const void* p, size_t i) {
        return detail::checked(*static_cast<const T*>(p), i);
    },
    [](const void* p) {
        return detail::scroll_offset(*static_cast<const T*>(p));
    },
};

/// Type-erasing adapter that stores a concrete component `T` behind
/// the ComponentBase interface, dispatching each virtual to `T`'s
/// corresponding method (or a no-op default when `T` doesn't support
/// it, e.g. isn't input::Handleable).
template <ComponentType T> struct ComponentWrapper : ComponentBase {
    T inner;
    /// Wraps `c`, taking ownership by move.
    explicit ComponentWrapper(T c) : inner(std::move(c)) {}
    void build(layout::Region area, renderer::DrawCommandBuffer& cmd) override {
        inner.build(area, cmd);
    }
    bool handle(const input::Event& e) override {
        if constexpr(input::Handleable<T>) return inner.handle(e);
        else return false;
    }
    bool handleable() const override {
        if constexpr(input::Handleable<T>) return true;
        else return false;
    }
    bool focusable() const override {
        // A `focusable` member (if any) can opt a handleable component
        // out of the Tab order; components without one follow handleable().
        if constexpr(requires { static_cast<bool>(inner.focusable); })
            return handleable() && static_cast<bool>(inner.focusable);
        else return handleable();
    }
    bool captures_tab() const override {
        if constexpr(requires {
                         { inner.captures_tab() } -> std::same_as<bool>;
                     })
            return inner.captures_tab();
        else return false;
    }
    bool captures_enter() const override {
        if constexpr(requires {
                         { inner.captures_enter() } -> std::same_as<bool>;
                     })
            return inner.captures_enter();
        else return false;
    }
    const layout::Split* as_split() const override {
        if constexpr(std::is_same_v<T, layout::Split>) return &inner;
        else return nullptr;
    }
    const ComponentFlags& flags() const override { return inner.flags; }
    void set_active(bool active) override { detail::set_active(inner, active); }

    std::optional<size_t> item_count() const override {
        return detail::item_count(inner);
    }
    std::optional<size_t> index() const override {
        return detail::index(inner);
    }
    std::optional<std::string> item_text(size_t i) const override {
        return detail::item_text(inner, i);
    }
    std::optional<std::string> value() const override {
        return detail::value(inner);
    }
    std::optional<bool> checked(size_t i) const override {
        return detail::checked(inner, i);
    }
    std::optional<size_t> scroll_offset() const override {
        return detail::scroll_offset(inner);
    }
};

/// Recovers the concrete `T` behind a type-erased component.
///
/// @tparam T  Either the type that was wrapped (the ComponentWrapper<T>
///            inner object is returned), or a class derived from
///            ComponentBase (a checked downcast).
/// @return Pointer to the component, or nullptr if `base` is null or
///         isn't a `T`.
template <typename T>
[[nodiscard]]
T* component_as(ComponentBase* base) noexcept {
    if(!base) return nullptr;
    if constexpr(std::derived_from<T, ComponentBase>) {
        return dynamic_cast<T*>(base);
    } else if constexpr(ComponentType<T>) {
        if(auto* w = dynamic_cast<ComponentWrapper<T>*>(base)) return &w->inner;
        return nullptr;
    } else {
        return nullptr;
    }
}

/// A simple, type-erased two-way split of two owned ComponentBase
/// children. Unlike layout::Split, this is a fixed one-shot layout
/// (no runtime re-splitting/closing) and holds its children via
/// unique_ptr, so it can combine any two already-erased components.
struct Container {
    /// Percentage of the area given to `first` (0-100).
    int percent = 50;
    /// If true, splits left/right; if false, splits top/bottom.
    bool horizontal = true;
    ComponentFlags flags{};

    std::unique_ptr<ComponentBase> first;
    std::unique_ptr<ComponentBase> second;

    /// Splits `area` per percent/horizontal and builds `first` and
    /// `second` into their respective halves.
    void build(layout::Region area, renderer::DrawCommandBuffer& cmd) const {
        if(!first || !second)
            throw std::logic_error(std::string("Container has no ") +
                                   (!first ? "`first`" : "`second`") +
                                   " child: assign both before pushing it");
        auto split = horizontal ? area.h_split(percent) : area.v_split(percent);
        first->build(split[0], cmd);
        second->build(split[1], cmd);
    }
};

}  // namespace trux::component
