# plainroot-image

`plainroot-image` 0.5.0 decodes PNG, JPEG, GIF, BMP, WebP, JPEG XL, TIFF, static
SVG, ICO, and ICNS into immutable, owned straight-alpha RGBA8 pixel buffers.
File loading detects formats from content and rejects recognized
extension/content mismatches. Images are limited to 16384 pixels per side and
64 million pixels total. The library has no Wayland, Vulkan, or UI dependency;
callers upload its pixels through any rendering backend.

The single-image API returns the first GIF frame, the first TIFF directory, or
the single still image for other formats. Animated GIF, WebP, and JPEG XL are
not played by this API. JPEG EXIF orientation is applied to the decoded pixels.
GIF preserves transparency and interlaced rows. WebP supports static lossy and
lossless images with alpha. JPEG XL is converted to sRGB, applies encoded
orientation, and supports SDR integer samples; HDR and floating-point samples
are rejected. BMP supports common Windows DIB headers,
indexed and RGB pixels, bitfields, top-down and bottom-up rows, and row padding.
TIFF uses libtiff's RGBA conversion for common RGB, grayscale, and palette
profiles in striped or tiled files; it requires a seekable reader with a known
size. TIFF orientations that rotate axes, unusual sample layouts, and ICC
profile conversion are not supported.

SVG input is rendered through librsvg at 96 DPI. It supports static artwork;
scripts, animation, and external document references are not loaded. SVG source
is limited to 16 MiB. The default loader uses intrinsic pixel dimensions or the
viewBox dimensions. Callers can provide a target viewport through the
size-aware file API; the SVG keeps its aspect ratio inside that viewport.
ICO supports PNG entries and uncompressed DIB entries with 1, 4, 8, 16, 24, or
32 bits per pixel in 40-, 52-, 56-, 108-, or 124-byte information headers.
ICNS supports PNG-backed representations. Both icon-container formats select
the largest representation by default and the closest suitable representation
when a target size is supplied. Unsupported ICO compression and non-PNG ICNS
payloads are skipped; an ICNS file without a supported PNG-backed entry is
rejected.

The public API depends on `plainroot-core >= 0.6.0` for stream readers. Codec
libraries are implementation dependencies and are not exposed in the public
headers.

The canonical public API is a versioned C ABI with opaque image handles. C++
consumers can use the move-only `plainroot::image::Image` wrapper from
`<plainroot/image/image.hpp>`.

## Build

```sh
meson setup builddir --prefix=/usr
meson compile -C builddir
meson install -C builddir
```

Consumers can depend on the `plainroot-image` Meson/pkg-config module and include
`<plainroot/image/image.h>` or `<plainroot/image/image.hpp>`.

The build requires libpng, libjpeg, giflib, libwebp, libjxl, libtiff 4.5 or
newer, and librsvg 2.52 or newer development files. Meson uses CMake's `GIF`
dependency when CMake is available; otherwise it checks for `gif_lib.h` and
`libgif` through the C++ compiler. Decoder libraries are private implementation
dependencies.

`Image::load_reader` takes an explicit format and consumes from the reader's
current position without seeking. It supports PNG, JPEG, GIF, BMP, WebP, JPEG
XL, and SVG; compressed WebP and JPEG XL input is processed incrementally. TIFF,
ICO, and ICNS use `Image::load_seekable_reader`, which requires a seekable
reader with a known size. File loading opens its own seekable core reader and
selects the decoder from file content. The decoded RGBA image is fully owned in
memory.

Use `DecodeOptions` when a vector or icon-container asset should be rasterized
or selected for a known pixel size:

```cpp
plainroot::image::Image image;
plainroot::image::DecodeOptions options{32, 32};
if (!plainroot::image::Image::load_file(path, options, &image, &error)) {
  // Handle the decode error.
}
```

For raster formats, the size hint leaves the original dimensions unchanged.

### C++ example

```cpp
#include <plainroot/image/image.hpp>

plainroot::image::Image image;
std::string error;
if (!plainroot::image::Image::load_file(path, &image, &error)) {
  // Handle the decode error.
}

// The C++ wrapper exposes the decoded data without transferring ownership:
const auto width = image.width();
const auto height = image.height();
const auto* rgba = image.rgba();
const auto byte_count = image.byte_count();
```

The pixel pointer is valid until the image handle is destroyed. Loading is
synchronous; applications that need to keep disk I/O off their UI thread can
decode before starting the event loop and upload the pixels when their window
renderer is ready.

```cpp
#include <plainroot/core/stream.hpp>
#include <plainroot/image/image.hpp>

plainroot::core::stream::Reader source;
plainroot::image::Image image;
std::string error;
const auto open_result =
    plainroot::core::stream::Reader::open_file(path, source);
if (open_result == PLAINROOT_CORE_STREAM_OK) {
  if (!plainroot::image::Image::load_reader(
          source, plainroot::image::Format::png, &image, &error)) {
    // Handle the decode error.
  }
}
```

For TIFF, call `Image::load_seekable_reader` with
`plainroot::image::Format::tiff`.

## License

Copyright © 2026 Alexei Nasra. This project is licensed under the GNU Lesser General Public License, version 3 or any later version. See [LICENSE](LICENSE) and [COPYING](COPYING).
