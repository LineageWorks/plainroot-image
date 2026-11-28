project(
  'plainroot-image',
  'cpp',
  version: '0.5.0',
  license: 'LGPL-3.0-or-later',
  license_files: ['LICENSE', 'COPYING'],
  meson_version: '>= 1.3.0',
  default_options: [
    'warning_level=3',
    'cpp_std=c++23',
    'default_library=shared',
  ],
)

png_dep = dependency('libpng', version: '>= 1.6')
jpeg_dep = dependency('libjpeg', version: '>= 3.0')
webp_dep = dependency('libwebp', version: '>= 1.2.0')
jxl_dep = dependency('libjxl', version: '>= 0.7.0')
tiff_dep = dependency('libtiff-4', version: '>= 4.5.0')
rsvg_dep = dependency('librsvg-2.0', version: '>= 2.52.0')
avif_dep = dependency('libavif', version: '>= 1.0.0')
heif_dep = dependency('libheif', version: '>= 1.20.0')
openjpeg_dep = dependency('libopenjp2', version: '>= 2.5.0')
libraw_dep = dependency('libraw_r', version: '>= 0.21.0', required: false)
if not libraw_dep.found()
  libraw_dep = dependency('libraw', version: '>= 0.21.0', required: false)
endif
if not libraw_dep.found()
  libraw_dep = dependency('LibRaw', version: '>= 0.21.0', method: 'cmake',
                          required: false)
endif
if not libraw_dep.found()
  error('LibRaw >= 0.21.0 is required for Camera RAW image support')
endif
openexr_dep = dependency('OpenEXR', version: '>= 3.1.0')
core_dep = dependency('plainroot-core', version: '>= 0.6.0')
cpp = meson.get_compiler('cpp')

gif_dep = declare_dependency()
gif_dep_found = false
cmake_program = find_program('cmake', required: false)
if cmake_program.found()
  cmake_gif_dep = dependency('GIF', method: 'cmake', required: false)
  if cmake_gif_dep.found()
    gif_dep = cmake_gif_dep
    gif_dep_found = true
    message('Using giflib found through CMake')
  endif
endif

if not gif_dep_found
  if not cpp.has_header('gif_lib.h')
    error('giflib development header gif_lib.h is required')
  endif
  gif_library = cpp.find_library('gif', required: false)
  if not gif_library.found()
    error('giflib library libgif is required')
  endif
  gif_dep = declare_dependency(dependencies: [gif_library])
  message('Using giflib found through the compiler')
endif

image_library = library(
  'plainroot-image',
  'src/image.cpp',
  'src/image_cpp.cpp',
  'src/png_decoder.cpp',
  'src/jpeg_decoder.cpp',
  'src/gif_decoder.cpp',
  'src/bmp_decoder.cpp',
  'src/webp_decoder.cpp',
  'src/jxl_decoder.cpp',
  'src/tiff_decoder.cpp',
  'src/simple_raster_decoders.cpp',
  'src/modern_raster_decoders.cpp',
  'src/raw_decoder.cpp',
  'src/openexr_decoder.cpp',
  'src/svg_decoder.cpp',
  'src/icon_container_decoder.cpp',
  dependencies: [core_dep, png_dep, jpeg_dep, gif_dep, webp_dep, jxl_dep,
                 tiff_dep, rsvg_dep, avif_dep, heif_dep, openjpeg_dep,
                 libraw_dep, openexr_dep],
  include_directories: include_directories('include'),
  cpp_args: ['-DPLAINROOT_IMAGE_BUILD', '-fvisibility-inlines-hidden'],
  version: meson.project_version(),
  soversion: '0',
  gnu_symbol_visibility: 'hidden',
  install: true,
)

install_headers(
  'include/plainroot/image/image.h',
  'include/plainroot/image/image.hpp',
  subdir: 'plainroot/image',
)

pkg = import('pkgconfig')
pkg.generate(
  image_library,
  name: 'plainroot-image',
  description: 'Common raster, vector, and icon image decoding to owned RGBA8 images ' +
              'for PlainrootDE',
  version: meson.project_version(),
  subdirs: '.',
  requires: ['plainroot-core >= 0.6.0'],
)

image_stream_test = executable(
  'plainroot-image-stream-test',
  'tests/stream_reader_test.cpp',
  'tests/png_jpeg_test.cpp',
  'tests/bmp_gif_test.cpp',
  'tests/webp_jpeg_xl_test.cpp',
  'tests/tiff_test.cpp',
  'tests/svg_test.cpp',
  'tests/icon_containers_test.cpp',
  'tests/simple_raster_formats_test.cpp',
  'tests/modern_raster_formats_test.cpp',
  link_with: image_library,
  dependencies: [core_dep, png_dep, jpeg_dep, gif_dep, webp_dep, jxl_dep,
                 tiff_dep, avif_dep, heif_dep, openjpeg_dep, libraw_dep,
                 openexr_dep],
  include_directories: include_directories('include'),
  install: false,
  build_by_default: get_option('build_tests'),
)
test('plainroot-image PNG and JPEG', image_stream_test, args: ['png-jpeg'])
test('plainroot-image BMP and GIF', image_stream_test, args: ['bmp-gif'])
test('plainroot-image WebP and JPEG XL', image_stream_test,
     args: ['webp-jxl'])
test('plainroot-image TIFF', image_stream_test, args: ['tiff'])
test('plainroot-image SVG', image_stream_test, args: ['svg'])
test('plainroot-image icon containers', image_stream_test, args: ['icons'])
test('plainroot-image TGA, Netpbm, and Radiance HDR', image_stream_test,
     args: ['simple-raster'])
test('plainroot-image AVIF, HEIF, and JPEG 2000', image_stream_test,
     args: ['modern-raster'])
