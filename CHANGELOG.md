# Changelog

All notable changes to trux are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the project uses
[Semantic Versioning](https://semver.org/) (pre-1.0: a minor bump may break the API).

## [0.2.0] - 2026-11-19

This release reworks the component API (look and title styling, N-way splits,
text popups), adds a canvas component, and adds a diagnostics layer so a bug in
an app no longer wrecks the terminal. It contains breaking changes; see
**Changed** before upgrading.

### Added

#### Components
- **`Canvas`**: a display-only pane that owns a grid of cells and blits it, for
  apps that rasterize their own content (plots, braille graphics, 3D). It has a
  per-frame callback with the elapsed time (`on_frame`), `fit(region)` to match
  the pane, and never takes focus or keys.
- **`Look`**: one aggregate describing a component's border, text colour, title
  and selection style (`selection_style` for the selected row in `Menu`,
  `Dropdown` and `Checkbox`). `Menu`, `Dropdown`, `Checkbox`, `TextInput`,
  `Canvas` and `Dialog` accept a `Look` in their constructors, and `Look::titled(...)`
  makes a titled copy.
- **`Title`**: a styled title with left/centre/right alignment, top or bottom
  edge, and separate resting and focused colours and attributes. `TextInput` and
  `TextArea` gain a `title` member.
- **Text dialogs.** `Dialog` can now be a static popup that shows word-wrapped,
  Up/Down-scrollable text, for notifications and status messages, with
  `dismissable` and an `on_key` hook. Every setting lives in the new
  `DialogFields` aggregate, so a dialog can be configured with one designated-init
  expression.

#### Layout and rendering
- **N-way splits.** `v_split<N>(percent)`, `h_split<N>(...)` and the `_fixed`
  variants split a region into `N` children (default 2), so
  `auto [a, b, c] = region.v_split<3>(30);` works. A sizes table accepts `kAuto`
  (equal share of the leftover space), and `kFill` asks for every available cell.
- **Components can request a size** from the split they live in (`SizeRequest`).
- **Overlay layer.** `OverlayScope` draws a component over the whole frame,
  clipped to a region on an opaque background, regardless of build order.
  `Dropdown` uses it, so an open list now sizes to its content and draws over
  its siblings. `Region::root_rect()` gives the space a component may overlay.
- **Focus control.** A component can opt out of Tab order and click-to-focus with
  a `focusable` member set to false. Split traversal only visits focusable panes.
- **Renderer queries.** `Renderer::is_focused(component)` and
  `Renderer::focused_as<T>()` replace manual focus-ID handling, and components may
  define `prepare(area)` to run before building.
- **Animation ticks.** Components can request a frame interval
  (`frame_interval_ms()`), and `Input::set_tick_interval` controls the idle tick
  (default stays 100 ms).
- `DrawCommandBuffer` gains an overlay layer, `checkpoint()` / `rollback()`, and
  `own(std::string)` for text built during a frame.
- `Alt+Backspace` is recognised by the input parser.

#### Diagnostics
- **`trux::diag`**: errors go to a log (a file by default, `/tmp/trux-<pid>.log`)
  instead of the terminal. Includes `diag::warn()`, `diag::error()`,
  `TRUX_ASSERT` and `TRUX_WARN_ONCE`. Set `TRUX_LOG=/path` to choose the file, or
  `TRUX_STDERR=tty` to keep stderr on the terminal.
- **Crash handling.** A terminate handler and fatal-signal handlers restore the
  terminal first (cursor, mouse reporting, bracketed paste, alternate screen,
  raw mode), then print a short report and write the full backtrace to the log.
- **Error boundary.** If a component's `build()` throws, it is replaced by a box
  naming the failing component and the reason, and anything it half-drew is
  rolled back. The app keeps running.
- **Readable compile-time errors.** Common misuse now fails with a short,
  coded message instead of a template wall: `T0001` to `T0003` for binding a
  non-container, a non-indexable container, or a non-text projection to a list
  widget, and `T0004` / `T0005` for pushing something that is not a component to
  the renderer. Define `TRUX_PLAIN_ERRORS` to turn the ANSI colours off.
- On exit, trux prints one line if the session logged errors or warnings.

#### Tooling and packaging
- **gdb support** (`tools/gdb/trux.py`): one-line pretty-printers for `Renderer`,
  `CellBuffer` and `DrawCommandBuffer`, plus `trux-screen` to dump the screen as
  text, and `trux-limit` / `trux-quiet` to tune output.
- **Nix flake** (`flake.nix`) for `x86_64-linux` and `aarch64-linux`: a package,
  an overlay, a check and a dev shell.
- **Install rules** for the library, headers and a generated pkg-config file.
- New `canvas` test; the widget and split-pane tests are expanded.

### Changed

#### Breaking
- **C++26 and CMake 3.25 are now required** (previously C++23 and CMake 3.14).
  The headers use constexpr `static_assert` messages, so projects that include
  them must also compile as C++26 (`-std=c++26` / `-std=c++2c`).
- **Split functions are templates.** `v_split`, `h_split`, `v_split_fixed` and
  `h_split_fixed` now return `SplitN<N>&` (derived from `Split`) instead of
  `Split&`. Code that uses `auto&` is unaffected; code that spells out `Split&`
  still binds.
- **`Dialog` is restructured.** Its members now live in `DialogFields`, and
  `title` is a `Title` rather than a `std::string`. `dialog.title = "x"` still
  works, but code that reads the title as a string needs `title.text`.
- **`FocusManager::register_focusable` takes a rectangle** as well as the id.
  Tab order now follows the screen, top to bottom and then left to right,
  instead of build order.
- **Key repeats are reported as `KeyState::Repeat`.** Key-event type 2 (a held
  key) used to arrive as `Press`; handlers that only look for `Press` will miss
  held keys.
- **stderr is redirected while a `Terminal` is active.** Output that apps print
  to stderr now lands in the diagnostics log. Set `TRUX_STDERR=tty` to opt out.
- A `Container` pushed without both children now throws a `std::logic_error`
  that names the missing child (the error boundary reports it in place).

#### Other
- A new split pane becomes the active one only if it can take focus.
- `Renderer` ignores and logs an unbalanced clip pop instead of corrupting state.
- `trux.pc` is now generated from `trux.pc.in`, so it carries the real install
  prefix and version instead of a hard-coded `/usr`.
- `make install` no longer builds the documentation as a side effect; run
  `make docs` first.

### Fixed
- `TextInput` no longer reacts to key-release events.

### Known issues
- `README.md` and `docs/` have not been updated for the API changes above.
  `docs/getting_started.md` still describes `Dialog<T>` as a template and says
  `h_split` returns a plain `Split`.

[0.2.0]: https://github.com/Jlesster/trux/compare/v0.1.0...v0.2.0
[0.1.0]: https://github.com/Jlesster/trux/releases/tag/v0.1.0
