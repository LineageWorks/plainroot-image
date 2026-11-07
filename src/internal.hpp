#pragma once

#include <plainroot/image/image.h>

#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

struct plainroot_image {
  uint32_t width = 0;
  uint32_t height = 0;
  std::vector<uint8_t> rgba;
};

namespace plainroot::image::internal {

inline constexpr uint32_t kMaxImageDimension = 16384;
inline constexpr uint64_t kMaxImagePixels = 64ULL * 1024ULL * 1024ULL;

inline bool checked_image_byte_count(uint32_t width, uint32_t height,
                                     std::string_view format,
                                     size_t* byte_count,
                                     std::string* error) {
  if (width == 0 || height == 0 || width > kMaxImageDimension ||
      height > kMaxImageDimension ||
      static_cast<uint64_t>(width) * height > kMaxImagePixels) {
    if (error != nullptr)
      *error = std::string(format) + " dimensions are too large";
    return false;
  }
  const uint64_t bytes = static_cast<uint64_t>(width) * height * 4;
  if (bytes > std::numeric_limits<size_t>::max()) {
    if (error != nullptr)
      *error = std::string(format) + " decoded image is too large";
    return false;
  }
  if (byte_count != nullptr) *byte_count = static_cast<size_t>(bytes);
  return true;
}

bool load_png(plainroot_core_stream_reader* reader, plainroot_image* image,
              std::string* error);
bool load_jpeg(plainroot_core_stream_reader* reader, plainroot_image* image,
               std::string* error);
bool load_gif(plainroot_core_stream_reader* reader, plainroot_image* image,
              std::string* error);
bool load_bmp(plainroot_core_stream_reader* reader, plainroot_image* image,
              std::string* error);
bool load_webp(plainroot_core_stream_reader* reader, plainroot_image* image,
               std::string* error);
bool load_jxl(plainroot_core_stream_reader* reader, plainroot_image* image,
              std::string* error);
bool load_tiff(plainroot_core_stream_reader* reader, plainroot_image* image,
               std::string* error);
bool load_tga(plainroot_core_stream_reader* reader, plainroot_image* image,
              std::string* error);
bool load_netpbm(plainroot_core_stream_reader* reader, plainroot_image* image,
                 std::string* error);
bool load_radiance_hdr(plainroot_core_stream_reader* reader,
                       plainroot_image* image, std::string* error);
bool load_camera_raw(plainroot_core_stream_reader* reader,
                     plainroot_image* image, std::string* error);
bool load_openexr(plainroot_core_stream_reader* reader,
                  plainroot_image* image, std::string* error);
bool load_avif(plainroot_core_stream_reader* reader, plainroot_image* image,
               std::string* error);
bool load_heif(plainroot_core_stream_reader* reader, plainroot_image* image,
               std::string* error);
bool load_jpeg2000(plainroot_core_stream_reader* reader, plainroot_image* image,
                   std::string* error);
bool load_svg(plainroot_core_stream_reader* reader, plainroot_image* image,
              uint32_t target_width_px, uint32_t target_height_px,
              std::string* error);
bool load_icon_container(plainroot_core_stream_reader* reader,
                         plainroot_image_format_v1 format,
                         plainroot_image* image, uint32_t target_width_px,
                         uint32_t target_height_px, std::string* error);
bool load_reader(plainroot_core_stream_reader* reader,
                 plainroot_image_format_v1 format, plainroot_image* image,
                 std::string* error);
bool load_seekable_reader(plainroot_core_stream_reader* reader,
                          plainroot_image_format_v1 format,
                          plainroot_image* image, std::string* error,
                          uint32_t target_width_px = 0,
                          uint32_t target_height_px = 0);
bool load_file(const std::string& path, plainroot_image* image,
               uint32_t target_width_px, uint32_t target_height_px,
               std::string* error);

}  // namespace plainroot::image::internal
