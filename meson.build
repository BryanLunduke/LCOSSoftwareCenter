project(
  'lcos-software-center',
  'cpp',
  version: '1.1.0',
  license: 'GPL-3.0-or-later',
  meson_version: '>=0.56.0',
  default_options: [
    'cpp_std=c++17',
    'warning_level=2',
    'werror=false',
  ],
)

gtkmm_dep = dependency('gtkmm-3.0', version: '>=3.24')
giomm_dep = dependency('giomm-2.4')
glib_dep = dependency('glib-2.0')

datadir = get_option('prefix') / get_option('datadir') / 'lcos-software-center'
add_project_arguments(
  '-DLCOS_SC_DATADIR="' + datadir + '"',
  '-DLCOS_SC_SOURCE_DATADIR="' + meson.current_source_dir() / 'data' + '"',
  '-DLCOS_SC_LIBEXECDIR="' + get_option('prefix') / get_option('libexecdir') + '"',
  '-DLCOS_SC_VERSION="' + meson.project_version() + '"',
  language: 'cpp',
)

sc_inc = include_directories('src')

thread_dep = dependency('threads')

core_lib = static_library(
  'lcos_sc_core',
  files(
    'src/catalog.cpp',
    'src/plan.cpp',
    'src/safety.cpp',
    'src/process.cpp',
    'src/installed.cpp',
    'src/aptinfo.cpp',
    'src/aptstamp.cpp',
    'src/aptcache.cpp',
    'src/aptrate.cpp',
    'src/navhistory.cpp',
    'src/txqueue.cpp',
    'src/media.cpp',
    'src/banner.cpp',
    'src/style.cpp',
  ),
  include_directories: sc_inc,
  dependencies: [glib_dep, thread_dep],
)

executable(
  'lcos-software-center',
  files('src/main.cpp', 'src/main_window.cpp', 'src/widgets.cpp', 'src/helper_client.cpp',
        'src/apt_worker.cpp'),
  link_with: core_lib,
  include_directories: sc_inc,
  dependencies: [gtkmm_dep, giomm_dep, glib_dep, thread_dep],
  install: true,
)

executable(
  'lcos-software-center-priv',
  files('src/privileged/lcos-software-center-priv.cpp'),
  link_with: core_lib,
  include_directories: sc_inc,
  dependencies: [glib_dep, thread_dep],
  install: true,
  install_dir: get_option('libexecdir'),
)

catalog_tests = executable(
  'lcos-software-center-catalog-tests',
  files('tests/catalog_tests.cpp'),
  link_with: core_lib,
  include_directories: sc_inc,
  dependencies: glib_dep,
)
test('catalog', catalog_tests)

safety_tests = executable(
  'lcos-software-center-safety-tests',
  files('tests/safety_tests.cpp'),
  link_with: core_lib,
  include_directories: sc_inc,
  dependencies: glib_dep,
)
test('safety', safety_tests)

responsive_tests = executable(
  'lcos-software-center-responsive-tests',
  files('tests/responsive_tests.cpp'),
  link_with: core_lib,
  include_directories: sc_inc,
  dependencies: [glib_dep, thread_dep],
)
test('responsive', responsive_tests)

gui_tests = executable(
  'lcos-software-center-gui-tests',
  files('tests/gui_tests.cpp', 'src/main_window.cpp', 'src/widgets.cpp', 'src/helper_client.cpp',
        'src/apt_worker.cpp'),
  link_with: core_lib,
  include_directories: sc_inc,
  dependencies: [gtkmm_dep, giomm_dep, glib_dep, thread_dep],
)
# Skips with exit 77 when there is no display. The CSS check still runs first.
test('gui', gui_tests, timeout: 60, is_parallel: false)

visual_tests = executable(
  'lcos-software-center-visual-tests',
  files('tests/visual_tests.cpp'),
  link_with: core_lib,
  include_directories: sc_inc,
  dependencies: glib_dep,
)
test('visual', visual_tests)

worker_tests = executable(
  'lcos-software-center-worker-tests',
  files('tests/worker_tests.cpp', 'src/apt_worker.cpp'),
  link_with: core_lib,
  include_directories: sc_inc,
  dependencies: [glib_dep, thread_dep],
)
test('worker', worker_tests)

install_data('data/catalog.ini', install_dir: datadir)
install_subdir('data/media', install_dir: datadir)
install_data('data/org.lunduke.LcosSoftwareCenter.desktop',
             install_dir: get_option('datadir') / 'applications')
install_data('data/org.lunduke.LcosSoftwareCenter.metainfo.xml',
             install_dir: get_option('datadir') / 'metainfo')

# Hand-tuned hicolor PNGs. There is deliberately no scalable SVG: GTK would prefer it
# over the pixel-aligned small sizes. The SVG sources live in data/icons/source/.
foreach size : ['16', '22', '24', '32', '48', '64', '128', '256', '512']
  dim = size + 'x' + size
  install_data(
    'data/icons/hicolor' / dim / 'apps' / 'org.lunduke.LcosSoftwareCenter.png',
    install_dir: get_option('datadir') / 'icons' / 'hicolor' / dim / 'apps',
  )
endforeach
configure_file(
  input: 'data/org.lunduke.lcos-software-center.policy.in',
  output: 'org.lunduke.lcos-software-center.policy',
  configuration: {'LIBEXECDIR': get_option('prefix') / get_option('libexecdir')},
  install_dir: get_option('datadir') / 'polkit-1' / 'actions',
)
