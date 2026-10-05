project(
  'lattice-image',
  'cpp',
  version: '0.1.0',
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

image_library = library(
  'lattice-image',
  'src/image.cpp',
  'src/image_cpp.cpp',
  dependencies: [png_dep, jpeg_dep],
  include_directories: include_directories('include'),
  cpp_args: ['-DLATTICE_IMAGE_BUILD', '-fvisibility-inlines-hidden'],
  version: meson.project_version(),
  soversion: '0',
  gnu_symbol_visibility: 'hidden',
  install: true,
)

install_headers(
  'include/lattice/image/image.h',
  'include/lattice/image/image.hpp',
  subdir: 'lattice/image',
)

pkg = import('pkgconfig')
pkg.generate(
  image_library,
  name: 'lattice-image',
  description: 'PNG and JPEG decoding to owned RGBA8 images for LatticeDesktop',
  version: meson.project_version(),
  subdirs: '.',
)
