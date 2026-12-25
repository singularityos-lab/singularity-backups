project('singularity-backups', 'c',
  version: '0.1.0',
  meson_version: '>= 0.59.0'
)

i18n = import('i18n')
add_project_arguments('-DGETTEXT_PACKAGE="singularity-backups"', language: 'c')
subdir('po')

foundation_binaries = get_option('foundation_binaries')

if get_option('legacy_vala')
  add_languages('vala', native: false)

  glib_dep = dependency('glib-2.0')
  gio_dep = dependency('gio-2.0')
  gio_unix_dep = dependency('gio-unix-2.0')
  gee_dep = dependency('gee-0.8')
  json_dep = dependency('json-glib-1.0')
  posix_dep = meson.get_compiler('vala').find_library('posix')
  secret_dep = dependency('libsecret-1')
  sodium_dep = declare_dependency(dependencies: [meson.get_compiler('c').find_library('sodium')])

  conf = configuration_data()
  conf.set_quoted('DATADIR', get_option('prefix') / get_option('datadir'))
  conf.set_quoted('SYSCONFDIR', get_option('prefix') / get_option('sysconfdir'))
  conf.set_quoted('LOCALEDIR', get_option('prefix') / get_option('localedir'))
  conf.set_quoted('HELPER', get_option('prefix') / get_option('libexecdir') / 'singularity-backups-system-helper')
  conf.set_quoted('VERSION', meson.project_version())
  configure_file(output: 'config.h', configuration: conf)
  config_inc = include_directories('.')
  config_vapi = files('legacy/src/common/config.vapi')

  libsingularity_dep = dependency('singularity-1.0',
    fallback: ['libsingularity', 'libsingularity_dep']
  )

  if not meson.is_subproject() and libsingularity_dep.type_name() == 'internal'
    libsingularity_vapi_dir = join_paths(meson.project_build_root(), 'subprojects', 'libsingularity')
    add_project_arguments(['--vapidir=' + libsingularity_vapi_dir], language: 'vala')
  endif

  engine_deps = [glib_dep, gio_dep, gio_unix_dep, gee_dep, json_dep, posix_dep, sodium_dep]

  engine_sources = files(
    'legacy/src/engine/types.vala',
    'legacy/src/engine/index.vala',
    'legacy/src/engine/references.vala',
    'legacy/src/engine/exclusions.vala',
    'legacy/src/engine/backend.vala',
    'legacy/src/engine/providers.vala',
    'legacy/src/engine/local_backend.vala',
    'legacy/src/engine/exec_backend.vala',
    'legacy/src/engine/restorer.vala',
    'legacy/src/engine/schedule.vala',
    'legacy/src/engine/retention.vala',
    'legacy/src/engine/xattrs.vala',
    'legacy/src/engine/sodium.vapi',
    'legacy/src/engine/sealing.vala',
    'legacy/src/engine/remote_store.vala',
    'legacy/src/engine/remote_backend.vala',
    'legacy/src/engine/plugins.vala',
  )

  engine_lib = static_library('singularity-backups-engine',
    engine_sources,
    pic: true,
    dependencies: engine_deps,
    vala_header: 'singularity-backups-engine.h',
    vala_vapi: 'singularity-backups-engine.vapi',
  )
  engine_dep = declare_dependency(
    link_with: engine_lib,
    dependencies: engine_deps,
    include_directories: include_directories('.'),
  )

  engine_test = executable('backups-engine-test',
    ['legacy/tests/engine_test.vala', 'legacy/tests/remote_test.vala'],
    dependencies: [engine_dep],
    vala_args: ['--vapidir', meson.current_build_dir()],
  )

  executable('backups-perf',
    ['legacy/tests/perf.vala'],
    dependencies: [engine_dep],
    build_by_default: false,
  )

  gtk_dep = dependency('sit-1')
  m_dep = meson.get_compiler('c').find_library('m', required: false)
  executable('singularity-backups-daemon',
    [
      'legacy/src/daemon/main.vala',
      'legacy/src/daemon/service.vala',
      'legacy/src/daemon/support.vala',
      'legacy/src/daemon/destinations.vala',
      'legacy/src/daemon/power.vala',
      config_vapi,
    ],
    dependencies: [engine_dep, secret_dep, libsingularity_dep],
    include_directories: config_inc,
    install: true,
    install_dir: get_option('libexecdir'),
  )

  executable('singularity-backups',
    [
      'legacy/src/app/main.vala',
      'legacy/src/app/agent_intents.vala',
      'legacy/src/app/window.vala',
      'legacy/src/app/model.vala',
      'legacy/src/app/style.vala',
      'legacy/src/app/setup_page.vala',
      'legacy/src/app/overview_page.vala',
      'legacy/src/app/exclusions_page.vala',
      'legacy/src/app/time_travel.vala',
      'legacy/src/app/timeline.vala',
      'legacy/src/app/snapshot_browser.vala',
      'legacy/src/app/quick_look.vala',
      'legacy/src/common/client.vala',
      config_vapi,
    ],
    dependencies: [engine_dep, gtk_dep, m_dep, libsingularity_dep],
    include_directories: config_inc,
    install: true,
  )

  executable('singularity-backups-cpak',
    ['legacy/src/plugins/cpak.vala'],
    dependencies: [glib_dep, gio_dep, gee_dep, json_dep],
    install: true,
    install_dir: get_option('libexecdir'),
  )

  executable('singularity-backups-cloud',
    ['legacy/src/plugins/cloud.vala'],
    dependencies: [glib_dep, gio_dep, gio_unix_dep, gee_dep, json_dep, libsingularity_dep],
    install: true,
    install_dir: get_option('libexecdir'),
  )

  system_helper = executable('singularity-backups-system-helper',
    ['legacy/src/helper/main.vala'],
    dependencies: [glib_dep, gio_dep, posix_dep],
    install: true,
    install_dir: get_option('libexecdir'),
  )
  test('engine', engine_test,
    env: [
      'TEST_ADAPTER=' + meson.current_source_dir() / 'engine' / 'tests' / 'fake-adapter.py',
      'TEST_SYSTEM_HELPER=' + system_helper.full_path(),
      'TEST_DESTINATION=' + meson.current_source_dir() / 'engine' / 'tests' / 'fake-destination.py',
      'TEST_SOURCE=' + meson.current_source_dir() / 'engine' / 'tests' / 'fake-source.sh',
    ],
    depends: [system_helper],
    timeout: 300,
  )
else
  programs = {
    'singularity-backups': get_option('bindir'),
    'singularity-backups-daemon': get_option('libexecdir'),
    'singularity-backups-system-helper': get_option('libexecdir'),
    'singularity-backups-cpak': get_option('libexecdir'),
    'singularity-backups-cloud': get_option('libexecdir'),
  }
  foreach name, folder : programs
    if foundation_binaries == ''
      run_command('foundation', 'package', 'prepare', meson.current_source_dir(), check: true)
      custom_target(name,
        output: name,
        command: [find_program('foundationc'), 'build', meson.current_source_dir() / name,
                  '--backend', 'llvm', '-o', '@OUTPUT@'],
        build_always_stale: true,
        build_by_default: true,
        install: true,
        install_dir: folder
      )
    else
      install_data(foundation_binaries / name,
        install_mode: 'rwxr-xr-x',
        install_dir: folder
      )
    endif
  endforeach
endif

service_conf = configuration_data()
service_conf.set('bindir', get_option('prefix') / get_option('bindir'))
service_conf.set('libexecdir', get_option('prefix') / get_option('libexecdir'))
configure_file(
  input: 'data/dev.sinty.backups.Daemon.service.in',
  output: 'dev.sinty.backups.Daemon.service',
  configuration: service_conf,
  install: true,
  install_dir: get_option('datadir') / 'dbus-1' / 'services'
)
configure_file(
  input: 'data/dev.sinty.backups.daemon.desktop.in',
  output: 'dev.sinty.backups.daemon.desktop',
  configuration: service_conf,
  install: true,
  install_dir: get_option('sysconfdir') / 'xdg' / 'autostart'
)

install_data('data/dev.sinty.backups.gschema.xml',
  install_dir: get_option('datadir') / 'glib-2.0' / 'schemas'
)
install_data('data/backups.conf',
  install_dir: get_option('datadir') / 'singularity'
)

configure_file(
  input: 'data/dev.sinty.backups.service.in',
  output: 'dev.sinty.backups.service',
  configuration: service_conf,
  install: true,
  install_dir: get_option('datadir') / 'dbus-1' / 'services'
)
install_data('data/dev.sinty.backups.desktop',
  install_dir: get_option('datadir') / 'applications'
)
install_data('data/dev.sinty.backups.json',
  install_dir: get_option('datadir') / 'singularity' / 'app-settings'
)
install_data('data/dev.sinty.backups.browse.ini', 'data/dev.sinty.backups.versions.ini',
  install_dir: get_option('datadir') / 'singularity' / 'files-actions'
)
install_data('data/icons/dev.sinty.backups.svg',
  install_dir: get_option('datadir') / 'icons' / 'hicolor' / 'scalable' / 'apps'
)

iride = find_program('iride', required: get_option('iride'))
if iride.found()
  custom_target('iride-icon',
    input: 'data/icons/iride/iride.json',
    output: 'dev.sinty.backups.iride',
    depend_files: files(
      'data/icons/iride/layers/000.svg',
      'data/icons/iride/layers/001.svg',
      'data/icons/iride/layers/002.svg',
      'data/icons/iride/layers/003.svg',
      'data/icons/iride/layers/004.svg',
      'data/icons/iride/layers/005.svg',
      'data/icons/iride/layers/006.svg',
      'data/icons/iride/layers/007.svg',
      'data/icons/iride/layers/008.svg',
      'data/icons/iride/layers/009.svg',
      'data/icons/iride/layers/010.svg',
      'data/icons/iride/layers/011.svg',
      'data/icons/iride/layers/012.svg',
      'data/icons/iride/layers/013.svg',
      'data/icons/iride/layers/014.svg',
      'data/icons/iride/layers/015.svg',
      'data/icons/iride/layers/016.svg',
      'data/icons/iride/layers/017.svg',
      'data/icons/iride/layers/018.svg',
      'data/icons/iride/layers/019.svg',
      'data/icons/iride/layers/020.svg',
      'data/icons/iride/layers/021.svg',
      'data/icons/iride/layers/022.svg',
    ),
    command: [iride, 'build', meson.current_source_dir() / 'data' / 'icons' / 'iride', '@OUTPUT@'],
    install: true,
    install_dir: get_option('datadir') / 'icons' / 'hicolor' / 'scalable' / 'apps'
  )
endif

plugin_conf = configuration_data()
plugin_conf.set('LIBEXECDIR', get_option('prefix') / get_option('libexecdir'))
configure_file(
  input: 'data/sources/cpak.backup-source.in',
  output: 'cpak.backup-source',
  configuration: plugin_conf,
  install: true,
  install_dir: get_option('datadir') / 'singularity' / 'backups' / 'sources',
)
configure_file(
  input: 'data/destinations/cloud.backup-destination.in',
  output: 'cloud.backup-destination',
  configuration: plugin_conf,
  install: true,
  install_dir: get_option('datadir') / 'singularity' / 'backups' / 'destinations',
)

policy_conf = configuration_data()
policy_conf.set('LIBEXECDIR', get_option('prefix') / get_option('libexecdir'))
configure_file(
  input: 'data/dev.sinty.backups.policy.in',
  output: 'dev.sinty.backups.policy',
  configuration: policy_conf,
  install: true,
  install_dir: get_option('datadir') / 'polkit-1' / 'actions',
)

install_subdir('guide/C',
  install_dir: get_option('datadir') / 'singularity' / 'help'
)
