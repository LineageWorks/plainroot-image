#pragma once

#include <lattice/image/image.h>

#include <cstdint>
#include <string>
#include <vector>

struct lattice_image {
  uint32_t width = 0;
  uint32_t height = 0;
  std::vector<uint8_t> rgba;
};

namespace lattice::image::internal {

bool load_file(const std::string& path, lattice_image* image,
               std::string* error);

}  // namespace lattice::image::internal
