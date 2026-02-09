executorch_source_dir = get_option('executorch_source_dir')

executorch_sources = [
  'gstexecutorch.c',
  'gstexecutorchinference.cpp',
]

executorch_headers = [
  'gstexecutorchinference.h',
]

doc_sources = []
foreach s: executorch_sources + executorch_headers
  doc_sources += meson.current_source_dir() / s
endforeach

plugin_sources += {
  'executorch': pathsep.join(doc_sources)
}

if get_option('executorch').disabled()
  subdir_done()
endif

executorch_dep = dependency('ExecuTorch',
  required : get_option('executorch'),
  method : 'cmake',
  static : false,
)

if not executorch_dep.found()
  subdir_done()
endif

# Check that source directory exists before using it
fs = import('fs')
if not fs.is_dir(executorch_source_dir)
  if get_option('executorch').enabled()
    error('executorch_source_dir (@0@) does not exist'.format(executorch_source_dir))
  endif
  subdir_done()
endif

executorch_inc = include_directories(executorch_source_dir)

executorch_lib = cc.find_library('executorch', required : true)
executorch_core_lib = cc.find_library('executorch_core', required : true)

executorch_operator_deps = [
    cc.find_library('portable_ops_lib'),
    cc.find_library('portable_kernels'),
    cc.find_library('extension_data_loader'),
]

executorch_libdir = executorch_dep.get_variable(cmake : 'EXECUTORCH_ROOT', default_value : '/usr/local/lib')

gstexecutorch = library('gstexecutorch',
  executorch_sources,
  c_args : gst_plugins_bad_args,
  cpp_args : ['-std=c++17'],
  link_args : noseh_link_args + [
    '-Wl,--no-as-needed',
    '-L' + executorch_libdir,
    '-Wl,--whole-archive',
    '-lexecutorch',
    '-Wl,--no-whole-archive',
  ],
  include_directories : [
    configinc,
    libsinc,
    executorch_inc,
  ],
  dependencies : [
    gstbase_dep,
    gstvideo_dep,
    gstanalytics_dep,
    libm,
    executorch_dep.partial_dependency(compile_args: true),
    executorch_core_lib,
  ] + executorch_operator_deps,
  build_rpath : executorch_libdir,
  install_rpath : executorch_libdir,
  install : true,
  install_dir : plugins_install_dir
)
plugins += [gstexecutorch]
