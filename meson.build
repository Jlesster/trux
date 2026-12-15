project(
  'trux',
  'cpp',
  version: '0.2.0',
  default_options: [
    'cpp_std=c++26',
    'warning_level=2',
    'default_library=static',
  ],
)

fs = import('fs')
pkg = import('pkgconfig')

inc = include_directories('include')
thread_dep = dependency('threads')

sources = files(
  'src/input/event_parser.cpp',
  'src/input/input.cpp',
  'src/layout/region.cpp',
  'src/renderer/cell_buffer.cpp',
  'src/renderer/renderer.cpp',
  'src/terminal/ansi.cpp',
  'src/terminal/terminal.cpp',
  'src/util/util.cpp',
)

trux_lib = static_library(
  'trux_lib',
  sources,
  include_directories: inc,
  dependencies: thread_dep,
  install: true,
)

trux_dep = declare_dependency(
  link_with: trux_lib,
  include_directories: inc,
  dependencies: thread_dep,
)

meson.override_dependency('trux', trux_dep)

install_subdir('include/trux', install_dir: get_option('includedir'))

pkg.generate(
  trux_lib,
  name: 'trux',
  description: 'Double-buffered TUI framework',
  version: meson.project_version(),
)

# Examples: only built standalone, and only if the dir exists
if not meson.is_subproject() and fs.is_dir('examples')
  foreach ex : ['target_api', 'keymap_example', 'example']
    executable(ex, 'examples' / ex + '.cpp', dependencies: trux_dep)
  endforeach
endif

# Tests: put a tests/meson.build in place and this picks it up
if not meson.is_subproject() and fs.is_dir('tests') and fs.exists('tests/meson.build')
  subdir('tests')
endif
