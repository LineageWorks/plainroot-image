#include "internal.hpp"

#include <webp/decode.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace plainroot::image::internal {

namespace {

constexpr size_t kHeaderLimit = 1024U * 1024U;
constexpr size_t kInputChunkSize = 16U * 1024U;
constexpr uint64_t kMaxEncodedBytes = 1024ULL * 1024ULL * 1024ULL;

struct WebpDecoderDeleter {
  void operator()(WebPIDecoder* decoder) const noexcept {
    if (decoder != nullptr) WebPIDelete(decoder);
  }
};

struct WebpBuffer {
  WebPDecBuffer value{};
  bool initialized = false;

  ~WebpBuffer() {
    if (initialized) WebPFreeDecBuffer(&value);
  }
};

bool read_some(plainroot_core_stream_reader* reader, uint8_t* destination,
               size_t capacity, size_t* count,
               plainroot_core_stream_result_v1* result) {
  int32_t native_error = 0;
  *count = 0;
  *result = plainroot_core_stream_reader_read_v1(
      reader, destination, capacity, count, &native_error);
  return *result == PLAINROOT_CORE_STREAM_OK;
}

void set_input_error(plainroot_core_stream_result_v1 result,
                     std::string* error) {
  if (error == nullptr) return;
  if (result == PLAINROOT_CORE_STREAM_END_OF_STREAM)
    *error = "WebP decoding failed: unexpected end of stream";
  else
    *error = "unable to read image stream";
}

}  // namespace

bool load_webp(plainroot_core_stream_reader* reader, plainroot_image* image,
               std::string* error) {
  if (reader == nullptr || image == nullptr) {
    if (error != nullptr) *error = "image input or output is null";
    return false;
  }

  std::vector<uint8_t> header;
  header.reserve(kInputChunkSize);
  std::array<uint8_t, kInputChunkSize> chunk{};
  plainroot_core_stream_result_v1 read_result = PLAINROOT_CORE_STREAM_OK;
  WebPBitstreamFeatures features{};
  VP8StatusCode features_status = VP8_STATUS_NOT_ENOUGH_DATA;
  uint64_t encoded_bytes = 0;
  while (features_status == VP8_STATUS_NOT_ENOUGH_DATA) {
    if (header.size() >= kHeaderLimit) {
      if (error != nullptr) *error = "WebP header is too large";
      return false;
    }
    size_t count = 0;
    if (!read_some(reader, chunk.data(), chunk.size(), &count, &read_result)) {
      set_input_error(read_result, error);
      return false;
    }
    if (count == 0) {
      if (error != nullptr)
        *error = "WebP decoding failed: unexpected end of stream";
      return false;
    }
    if (count > kHeaderLimit - header.size()) {
      if (error != nullptr) *error = "WebP header is too large";
      return false;
    }
    header.insert(header.end(), chunk.begin(), chunk.begin() + count);
    encoded_bytes += count;
    if (header.size() < 12) continue;
    if (std::memcmp(header.data(), "RIFF", 4) != 0 ||
        std::memcmp(header.data() + 8, "WEBP", 4) != 0) {
      if (error != nullptr) *error = "image is not a WebP file";
      return false;
    }
    features_status = WebPGetFeatures(header.data(), header.size(), &features);
    if (features_status != VP8_STATUS_OK &&
        features_status != VP8_STATUS_NOT_ENOUGH_DATA) {
      if (error != nullptr) *error = "WebP decoding failed: invalid header";
      return false;
    }
    if (read_result == PLAINROOT_CORE_STREAM_END_OF_STREAM) break;
  }
  if (features_status != VP8_STATUS_OK) {
    if (error != nullptr)
      *error = "WebP decoding failed: incomplete image header";
    return false;
  }
  if (features.has_animation) {
    if (error != nullptr)
      *error = "animated WebP is not supported by the single-image API";
    return false;
  }
  if (features.width <= 0 || features.height <= 0) {
    if (error != nullptr) *error = "WebP dimensions are too large";
    return false;
  }
  size_t image_bytes = 0;
  if (!checked_image_byte_count(static_cast<uint32_t>(features.width),
                                static_cast<uint32_t>(features.height),
                                "WebP", &image_bytes, error))
    return false;

  image->width = static_cast<uint32_t>(features.width);
  image->height = static_cast<uint32_t>(features.height);
  image->rgba.resize(image_bytes);

  WebpBuffer output;
  if (!WebPInitDecBuffer(&output.value)) {
    if (error != nullptr) *error = "unable to initialize WebP output buffer";
    return false;
  }
  output.initialized = true;
  output.value.colorspace = MODE_RGBA;
  output.value.width = features.width;
  output.value.height = features.height;
  output.value.is_external_memory = 1;
  output.value.u.RGBA.rgba = image->rgba.data();
  output.value.u.RGBA.stride = static_cast<int>(image->width * 4);
  output.value.u.RGBA.size = image->rgba.size();

  std::unique_ptr<WebPIDecoder, WebpDecoderDeleter> decoder(
      WebPINewDecoder(&output.value));
  if (!decoder) {
    if (error != nullptr) *error = "unable to initialize WebP decoder";
    return false;
  }

  VP8StatusCode decode_status =
      WebPIAppend(decoder.get(), header.data(), header.size());
  if (decode_status != VP8_STATUS_OK && decode_status != VP8_STATUS_SUSPENDED) {
    if (error != nullptr) *error = "WebP decoding failed: invalid image data";
    return false;
  }
  header.clear();

  while (decode_status == VP8_STATUS_SUSPENDED) {
    size_t count = 0;
    if (!read_some(reader, chunk.data(), chunk.size(), &count, &read_result)) {
      set_input_error(read_result, error);
      return false;
    }
    if (count == 0) {
      if (error != nullptr)
        *error = "WebP decoding failed: unexpected end of stream";
      return false;
    }
    encoded_bytes += count;
    if (encoded_bytes > kMaxEncodedBytes) {
      if (error != nullptr) *error = "WebP encoded input is too large";
      return false;
    }
    decode_status = WebPIAppend(decoder.get(), chunk.data(), count);
    if (decode_status != VP8_STATUS_OK &&
        decode_status != VP8_STATUS_SUSPENDED) {
      if (error != nullptr)
        *error = "WebP decoding failed: invalid or unsupported image data";
      return false;
    }
  }
  return true;
}

}  // namespace plainroot::image::internal
