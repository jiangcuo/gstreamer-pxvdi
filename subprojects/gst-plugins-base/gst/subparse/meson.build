subparse_sources = [
  'gstcssparse.c',
  'gstssaparse.c',
  'gstsubparse.c',
  'gstsubparseelement.c',
  'gstsubparseplugin.c',
  'samiparse.c',
  'tmplayerparse.c',
  'mpl2parse.c',
  'qttextparse.c',
]

subparse_headers = [
  'gstcssparse.h',
  'qttextparse.h',
  'samiparse.h',
  'gstsubparseelements.h',
  'gstssaparse.h',
  'mpl2parse.h',
  'tmplayerparse.h',
  'gstsubparse.h',
]

doc_sources = []
foreach s: subparse_sources + subparse_headers
  doc_sources += meson.current_source_dir() / s
endforeach

plugin_sources += {
  'subparse': pathsep.join(doc_sources)
}

if get_option('subparse').disabled()
  subdir_done()
endif

libcss_option = get_option('libcss')
message('libcss_option: @0@'.format(libcss_option))

# Force subproject when libcss is enabled
if libcss_option.enabled()
  libcss_dep = subproject('libcss').get_variable('libcss_dep')
  message('Using libcss subproject')
else
  libcss_dep = dependency(
    'libcss',
    version: '>=0.9.2',
    required: libcss_option,
    fallback: ['libcss', 'libcss_dep']
  )
  message('Using pkg-config or fallback for libcss')
endif

have_libcss = libcss_dep.found()
message('libcss found: @0@'.format(have_libcss))
message('libcss include dirs: @0@'.format(libcss_dep.get_variable('include_directories', default_value: 'none')))

pango_dep = disabler()
xml2_dep = disabler()
if have_libcss
  pango_dep = dependency('pango', version: '>=1.22.0', required: false)
  xml2_dep = dependency('libxml-2.0', version: '>=2.8', required: false, allow_fallback: true)
  if not pango_dep.found() or not xml2_dep.found()
    warning('Pango or libxml2 not found; WebVTT CSS parsing will be disabled without Pango markup support')
    have_libcss = false
    subparse_c_args = gst_plugins_base_args
  else
    message('Pango found: @0@'.format(pango_dep.found()))
    message('libxml2 found: @0@'.format(xml2_dep.found()))
  endif
endif

subparse_c_args = gst_plugins_base_args
if have_libcss
  subparse_c_args += ['-DHAVE_LIBCSS']
  message('HAVE_LIBCSS defined')
else
  message('HAVE_LIBCSS not defined')
endif

gstsubparse = library('gstsubparse',
  subparse_sources,
  c_args: subparse_c_args,
  include_directories: [configinc, libsinc],
  dependencies: [gst_base_dep, have_libcss ? [libcss_dep, pango_dep, xml2_dep] : []],
  install: true,
  install_dir: plugins_install_dir
)
plugins += [gstsubparse]