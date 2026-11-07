#include "encoded_input.hpp"
#include "internal.hpp"

#include <libraw/libraw.h>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace plainroot::image::internal {
namespace {

constexpr uint64_t kMaxRawPixels = 32ULL * 1024ULL * 1024ULL;

struct ProcessedImageDeleter {
  void operator()(libraw_processed_image_t* value) const noexcept {
    if (value != nullptr) LibRaw::dcraw_clear_mem(value);
  }
};

std::string raw_error(int code) {
  const char* message = libraw_strerror(code);
  return message == nullptr || message[0] == '\0' ? "unknown decoder error"
                                                   : message;
}

bool load_camera_raw_bytes(const std::vector<uint8_t>& encoded,
                           plainroot_image* image, std::string* error) {
  if (encoded.empty()) {
    if (error != nullptr) *error = "Camera RAW decoding failed: empty input";
    return false;
  }

  LibRaw decoder;
  int status = decoder.open_buffer(encoded.data(), encoded.size());
  if (status != LIBRAW_SUCCESS) {
    if (error != nullptr)
      *error = "Camera RAW decoding failed: " + raw_error(status);
    return false;
  }

  const auto& sizes = decoder.imgdata.sizes;
  const uint64_t raw_width = sizes.raw_width;
  const uint64_t raw_height = sizes.raw_height;
  if (raw_width == 0 || raw_height == 0 ||
      raw_width > kMaxImageDimension || raw_height > kMaxImageDimension ||
      raw_width * raw_height > kMaxRawPixels) {
    if (error != nullptr)
      *error = "Camera RAW dimensions are too large";
    return false;
  }

  auto& params = decoder.imgdata.params;
  params.output_bps = 8;
  params.output_color = 1;  // LibRaw output colorspace 1 is sRGB.
  params.use_camera_wb = 1;
  params.use_auto_wb = 0;
  params.no_auto_bright = 1;
  params.bright = 1.0F;
  params.user_flip = -1;  // Apply the orientation recorded by the camera.
  params.half_size = 0;
  // LibRaw defaults this to 2048 MiB. Keep RAW decoding within the image
  // library's documented bounded-memory profile.
  decoder.imgdata.rawparams.max_raw_memory_mb = 512;

  status = decoder.unpack();
  if (status != LIBRAW_SUCCESS) {
    if (error != nullptr)
      *error = "Camera RAW decoding failed while unpacking: " + raw_error(status);
    return false;
  }
  status = decoder.dcraw_process();
  if (status != LIBRAW_SUCCESS) {
    if (error != nullptr)
      *error = "Camera RAW processing failed: " + raw_error(status);
    return false;
  }

  int image_error = LIBRAW_SUCCESS;
  std::unique_ptr<libraw_processed_image_t, ProcessedImageDeleter> processed(
      decoder.dcraw_make_mem_image(&image_error));
  if (!processed) {
    if (error != nullptr)
      *error = "Camera RAW output failed: " + raw_error(image_error);
    return false;
  }
  if (processed->type != LIBRAW_IMAGE_BITMAP || processed->colors != 3 ||
      processed->bits != 8 || processed->width == 0 || processed->height == 0 ||
      processed->width > kMaxImageDimension ||
      processed->height > kMaxImageDimension ||
      static_cast<uint64_t>(processed->width) * processed->height >
          kMaxRawPixels) {
    if (error != nullptr)
      *error = "Camera RAW output has an unsupported bitmap layout";
    return false;
  }

  size_t output_size = 0;
  if (!checked_image_byte_count(processed->width, processed->height,
                                "Camera RAW", &output_size, error))
    return false;
  const uint64_t source_size = static_cast<uint64_t>(processed->width) *
                               processed->height * processed->colors;
  if (source_size > processed->data_size ||
      source_size > std::numeric_limits<size_t>::max()) {
    if (error != nullptr)
      *error = "Camera RAW output has a truncated bitmap buffer";
    return false;
  }

  const auto* source = reinterpret_cast<const uint8_t*>(processed->data);
  image->rgba.resize(output_size);
  const size_t pixels = static_cast<size_t>(processed->width) * processed->height;
  for (size_t i = 0; i < pixels; ++i) {
    image->rgba[i * 4U] = source[i * 3U];
    image->rgba[i * 4U + 1U] = source[i * 3U + 1U];
    image->rgba[i * 4U + 2U] = source[i * 3U + 2U];
    image->rgba[i * 4U + 3U] = 255;
  }
  image->width = processed->width;
  image->height = processed->height;
  return true;
}

}  // namespace

bool load_camera_raw(plainroot_core_stream_reader* reader,
                     plainroot_image* image, std::string* error) {
  std::vector<uint8_t> encoded;
  if (!read_encoded_input(reader, &encoded, "Camera RAW", error)) return false;
  return load_camera_raw_bytes(encoded, image, error);
}

}  // namespace plainroot::image::internal
