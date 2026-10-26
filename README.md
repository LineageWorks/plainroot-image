# plainroot-image

`plainroot-image` 0.2.0 decodes PNG and JPEG files or core stream readers into
immutable, owned straight-alpha RGBA8 pixel buffers. It has no Wayland, Vulkan,
or UI dependency; callers can upload its pixels through any rendering backend.
The initial decoder accepts images up to 16384 pixels per side and 64 million
pixels total. It depends on `plainroot-core >= 0.6.0` for its sequential byte
reader.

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

The reader API takes an explicit PNG or JPEG format and consumes from the
reader's current position without seeking. Compressed input is read
incrementally; the decoded RGBA image is still fully owned in memory.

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

## License

Copyright © 2026 Alexei Nasra. This project is licensed under the GNU Lesser General Public License, version 3 or any later version. See [LICENSE](LICENSE) and [COPYING](COPYING).
