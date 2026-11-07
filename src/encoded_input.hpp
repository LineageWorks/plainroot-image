#pragma once

#include <plainroot/core/stream.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace plainroot::image::internal {

inline constexpr uint64_t kMaxEncodedImageBytes = 512ULL * 1024ULL * 1024ULL;

inline bool read_encoded_input(plainroot_core_stream_reader* reader,
                               std::vector<uint8_t>* output,
                               std::string_view format,
                               std::string* error) {
  if (reader == nullptr || output == nullptr) {
    if (error != nullptr) *error = "image input or output is null";
    return false;
  }
  constexpr size_t kChunkSize = 64U * 1024U;
  std::vector<uint8_t> chunk(kChunkSize);
  for (;;) {
    size_t count = 0;
    int32_t native_error = 0;
    const auto result = plainroot_core_stream_reader_read_v1(
        reader, chunk.data(), chunk.size(), &count, &native_error);
    if (result == PLAINROOT_CORE_STREAM_END_OF_STREAM) return true;
    if (result != PLAINROOT_CORE_STREAM_OK || count > chunk.size()) {
      if (error != nullptr) *error = "unable to read image stream";
      return false;
    }
    if (count == 0) {
      if (error != nullptr) *error = "unable to read image stream";
      return false;
    }
    if (count > kMaxEncodedImageBytes - output->size()) {
      if (error != nullptr)
        *error = std::string(format) + " encoded input exceeds 512 MiB limit";
      return false;
    }
    output->insert(output->end(), chunk.data(), chunk.data() + count);
  }
}

}  // namespace plainroot::image::internal
