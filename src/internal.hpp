#pragma once

#include <plainroot/image/image.h>

#include <cstdint>
#include <string>
#include <vector>

struct plainroot_image {
  uint32_t width = 0;
  uint32_t height = 0;
  std::vector<uint8_t> rgba;
};

namespace plainroot::image::internal {

bool load_png(plainroot_core_stream_reader* reader, plainroot_image* image,
              std::string* error);
bool load_jpeg(plainroot_core_stream_reader* reader, plainroot_image* image,
               std::string* error);
bool load_gif(plainroot_core_stream_reader* reader, plainroot_image* image,
              std::string* error);
bool load_reader(plainroot_core_stream_reader* reader,
                 plainroot_image_format_v1 format, plainroot_image* image,
                 std::string* error);
bool load_file(const std::string& path, plainroot_image* image,
               std::string* error);

}  // namespace plainroot::image::internal
