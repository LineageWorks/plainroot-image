/**
 * @file
 * @brief C++ ownership and access helpers for decoded images.
 */

#ifndef PLAINROOT_IMAGE_IMAGE_HPP
#define PLAINROOT_IMAGE_IMAGE_HPP

#include <plainroot/image/image.h>
#include <plainroot/core/stream.hpp>

#include <string>
#include <string_view>
#include <utility>

namespace plainroot::image {

enum class Format : uint32_t {
  png = PLAINROOT_IMAGE_FORMAT_PNG,
  jpeg = PLAINROOT_IMAGE_FORMAT_JPEG,
  gif = PLAINROOT_IMAGE_FORMAT_GIF,
  bmp = PLAINROOT_IMAGE_FORMAT_BMP,
  webp = PLAINROOT_IMAGE_FORMAT_WEBP,
  jpeg_xl = PLAINROOT_IMAGE_FORMAT_JPEG_XL,
  tiff = PLAINROOT_IMAGE_FORMAT_TIFF,
  svg = PLAINROOT_IMAGE_FORMAT_SVG,
  ico = PLAINROOT_IMAGE_FORMAT_ICO,
  icns = PLAINROOT_IMAGE_FORMAT_ICNS,
  avif = PLAINROOT_IMAGE_FORMAT_AVIF,
  heif = PLAINROOT_IMAGE_FORMAT_HEIF,
  camera_raw = PLAINROOT_IMAGE_FORMAT_CAMERA_RAW,
  jpeg_2000 = PLAINROOT_IMAGE_FORMAT_JPEG_2000,
  tga = PLAINROOT_IMAGE_FORMAT_TGA,
  netpbm = PLAINROOT_IMAGE_FORMAT_NETPBM,
  openexr = PLAINROOT_IMAGE_FORMAT_OPENEXR,
  radiance_hdr = PLAINROOT_IMAGE_FORMAT_RADIANCE_HDR,
};

struct DecodeOptions {
  uint32_t target_width_px = 0;
  uint32_t target_height_px = 0;
};

class PLAINROOT_IMAGE_API Image final {
 public:
  Image() noexcept = default;
  ~Image() { ::plainroot_image_destroy(handle_); }

  Image(const Image&) = delete;
  Image& operator=(const Image&) = delete;

  Image(Image&& other) noexcept
      : handle_(std::exchange(other.handle_, nullptr)),
        data_(std::exchange(other.data_, plainroot_image_data_v1{})) {}
  Image& operator=(Image&& other) noexcept {
    if (this == &other) return *this;
    ::plainroot_image_destroy(handle_);
    handle_ = std::exchange(other.handle_, nullptr);
    data_ = std::exchange(other.data_, plainroot_image_data_v1{});
    return *this;
  }

  static bool load_file(std::string_view path, Image* output,
                        std::string* error = nullptr);
  static bool load_file(std::string_view path, const DecodeOptions& options,
                        Image* output, std::string* error = nullptr);
  static bool load_reader(plainroot::core::stream::Reader& reader,
                          Format format, Image* output,
                          std::string* error = nullptr);
  /* TIFF and icon containers need a seekable, sized reader. This overload
   * also accepts the sequential formats above. */
  static bool load_seekable_reader(plainroot::core::stream::Reader& reader,
                                   Format format, Image* output,
                                   std::string* error = nullptr);

  bool valid() const noexcept { return handle_ != nullptr; }
  uint32_t width() const noexcept { return data_.width; }
  uint32_t height() const noexcept { return data_.height; }
  size_t row_stride() const noexcept { return data_.row_stride; }
  const uint8_t* rgba() const noexcept { return data_.rgba; }
  size_t byte_count() const noexcept { return data_.byte_count; }

 private:
  explicit Image(plainroot_image* handle) noexcept : handle_(handle) {
    data_.struct_size = sizeof(data_);
    if (::plainroot_image_get_data_v1(handle_, &data_) !=
        PLAINROOT_IMAGE_RESULT_OK) {
      ::plainroot_image_destroy(handle_);
      handle_ = nullptr;
      data_ = {};
    }
  }

  plainroot_image* handle_ = nullptr;
  plainroot_image_data_v1 data_{};
};

}  // namespace plainroot::image

#endif
