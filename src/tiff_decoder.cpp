#include "internal.hpp"

#include <tiffio.h>

#include <algorithm>
#include <array>
#include <cstdarg>
#include <cstdio>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace plainroot::image::internal {

namespace {


struct TiffStream {
  plainroot_core_stream_reader* reader = nullptr;
  uint64_t start = 0;
  uint64_t size = 0;
  bool size_known = false;
  plainroot_core_stream_result_v1 result = PLAINROOT_CORE_STREAM_OK;
  int32_t native_error = 0;
  std::string message;
};

struct TiffHandle {
  TIFF* value = nullptr;
  ~TiffHandle() {
    if (value != nullptr) TIFFClose(value);
  }
};

void set_tiff_message(TiffStream* stream, const char* module,
                      const char* format, va_list args) {
  if (stream == nullptr) return;
  std::array<char, 512> message{};
  va_list copy;
  va_copy(copy, args);
  std::vsnprintf(message.data(), message.size(), format, copy);
  va_end(copy);
  stream->message = module == nullptr ? message.data()
                                      : std::string(module) + ": " +
                                            message.data();
}

int tiff_error(TIFF*, void* user_data, const char* module,
               const char* format, va_list args) {
  try {
    set_tiff_message(static_cast<TiffStream*>(user_data), module, format, args);
  } catch (...) {
  }
  return 1;
}

int tiff_warning(TIFF*, void*, const char*, const char*, va_list) { return 1; }

tmsize_t tiff_read(thandle_t handle, void* destination, tmsize_t capacity) {
  auto* stream = static_cast<TiffStream*>(handle);
  if (stream == nullptr || destination == nullptr || capacity < 0) return -1;
  if (capacity == 0) return 0;
  size_t count = 0;
  stream->result = plainroot_core_stream_reader_read_v1(
      stream->reader, destination, static_cast<size_t>(capacity), &count,
      &stream->native_error);
  if (stream->result == PLAINROOT_CORE_STREAM_OK)
    return static_cast<tmsize_t>(count);
  if (stream->result == PLAINROOT_CORE_STREAM_END_OF_STREAM) return 0;
  return -1;
}

tmsize_t tiff_write(thandle_t, void*, tmsize_t) { return -1; }

toff_t tiff_seek(thandle_t handle, toff_t offset, int whence) {
  auto* stream = static_cast<TiffStream*>(handle);
  if (stream == nullptr) return static_cast<toff_t>(-1);
  uint64_t current_absolute = 0;
  if (plainroot_core_stream_reader_tell_v1(stream->reader,
                                            &current_absolute,
                                            &stream->native_error) !=
          PLAINROOT_CORE_STREAM_OK ||
      current_absolute < stream->start)
    return static_cast<toff_t>(-1);

  const uint64_t current = current_absolute - stream->start;
  const int64_t signed_offset = static_cast<int64_t>(offset);
  uint64_t target = 0;
  if (whence == SEEK_SET) {
    if (signed_offset < 0) return static_cast<toff_t>(-1);
    target = static_cast<uint64_t>(signed_offset);
  } else if (whence == SEEK_CUR) {
    if (signed_offset < 0) {
      const uint64_t distance = static_cast<uint64_t>(-(signed_offset + 1)) + 1;
      if (distance > current) return static_cast<toff_t>(-1);
      target = current - distance;
    } else {
      if (static_cast<uint64_t>(signed_offset) >
          std::numeric_limits<uint64_t>::max() - current)
        return static_cast<toff_t>(-1);
      target = current + static_cast<uint64_t>(signed_offset);
    }
  } else if (whence == SEEK_END) {
    if (!stream->size_known) return static_cast<toff_t>(-1);
    if (signed_offset < 0) {
      const uint64_t distance = static_cast<uint64_t>(-(signed_offset + 1)) + 1;
      if (distance > stream->size) return static_cast<toff_t>(-1);
      target = stream->size - distance;
    } else {
      if (static_cast<uint64_t>(signed_offset) >
          std::numeric_limits<uint64_t>::max() - stream->size)
        return static_cast<toff_t>(-1);
      target = stream->size + static_cast<uint64_t>(signed_offset);
    }
  } else {
    return static_cast<toff_t>(-1);
  }

  if (target > static_cast<uint64_t>(std::numeric_limits<int64_t>::max()) -
                   stream->start)
    return static_cast<toff_t>(-1);
  uint64_t ignored = 0;
  if (plainroot_core_stream_reader_seek_v1(
          stream->reader, static_cast<int64_t>(stream->start + target),
          PLAINROOT_CORE_STREAM_SEEK_BEGIN, &ignored,
          &stream->native_error) != PLAINROOT_CORE_STREAM_OK)
    return static_cast<toff_t>(-1);
  return static_cast<toff_t>(target);
}

int tiff_close(thandle_t) { return 0; }

toff_t tiff_size(thandle_t handle) {
  const auto* stream = static_cast<const TiffStream*>(handle);
  if (stream == nullptr || !stream->size_known)
    return static_cast<toff_t>(0);
  return static_cast<toff_t>(stream->size);
}

int tiff_map(thandle_t, void**, toff_t*) { return 0; }
void tiff_unmap(thandle_t, void*, toff_t) {}

bool set_failure(const TiffStream& stream, std::string* error,
                 const char* fallback) {
  if (error == nullptr) return false;
  if (stream.result == PLAINROOT_CORE_STREAM_END_OF_STREAM)
    *error = "TIFF decoding failed: unexpected end of stream";
  else if (stream.result != PLAINROOT_CORE_STREAM_OK)
    *error = "unable to read image stream";
  else if (!stream.message.empty())
    *error = "TIFF decoding failed: " + stream.message;
  else
    *error = fallback;
  return false;
}

}  // namespace

bool load_tiff(plainroot_core_stream_reader* reader, plainroot_image* image,
               std::string* error) {
  if (reader == nullptr || image == nullptr) {
    if (error != nullptr) *error = "image input or output is null";
    return false;
  }

  TiffStream stream{};
  stream.reader = reader;
  plainroot_core_stream_info_v1 info{};
  info.struct_size = sizeof(info);
  if (plainroot_core_stream_reader_get_info_v1(reader, &info,
                                               &stream.native_error) !=
          PLAINROOT_CORE_STREAM_OK ||
      (info.capabilities & PLAINROOT_CORE_STREAM_CAPABILITY_SEEKABLE) == 0 ||
      plainroot_core_stream_reader_tell_v1(reader, &stream.start,
                                            &stream.native_error) !=
          PLAINROOT_CORE_STREAM_OK) {
    if (error != nullptr) *error = "TIFF decoding requires a seekable reader";
    return false;
  }
  stream.size_known =
      (info.capabilities & PLAINROOT_CORE_STREAM_CAPABILITY_SIZE_KNOWN) != 0 &&
      info.size_bytes >= stream.start;
  if (stream.size_known) stream.size = info.size_bytes - stream.start;

  TIFFOpenOptions* options = TIFFOpenOptionsAlloc();
  if (options == nullptr) {
    if (error != nullptr) *error = "unable to initialize TIFF decoder";
    return false;
  }
  TIFFOpenOptionsSetMaxSingleMemAlloc(options,
      static_cast<tmsize_t>(256ULL * 1024ULL * 1024ULL));
  TIFFOpenOptionsSetMaxCumulatedMemAlloc(options,
      static_cast<tmsize_t>(512ULL * 1024ULL * 1024ULL));
  TIFFOpenOptionsSetErrorHandlerExtR(options, tiff_error, &stream);
  TIFFOpenOptionsSetWarningHandlerExtR(options, tiff_warning, &stream);
  TiffHandle tiff;
  tiff.value = TIFFClientOpenExt("image-stream", "r", &stream, tiff_read,
                                 tiff_write, tiff_seek, tiff_close, tiff_size,
                                 tiff_map, tiff_unmap, options);
  TIFFOpenOptionsFree(options);
  if (tiff.value == nullptr) {
    if (error != nullptr)
      *error = stream.message.empty() ? "TIFF decoding failed: invalid header"
                                      : "TIFF decoding failed: " + stream.message;
    return false;
  }

  uint32_t width = 0;
  uint32_t height = 0;
  if (TIFFGetField(tiff.value, TIFFTAG_IMAGEWIDTH, &width) != 1 ||
      TIFFGetField(tiff.value, TIFFTAG_IMAGELENGTH, &height) != 1 ||
      width == 0 || height == 0) {
    return set_failure(stream, error,
                       "TIFF decoding failed: missing image dimensions");
  }
  size_t image_bytes = 0;
  if (!checked_image_byte_count(width, height, "TIFF", &image_bytes, error))
    return false;
  uint16_t orientation = ORIENTATION_TOPLEFT;
  TIFFGetFieldDefaulted(tiff.value, TIFFTAG_ORIENTATION, &orientation);
  if (orientation < ORIENTATION_TOPLEFT || orientation > ORIENTATION_LEFTBOT) {
    if (error != nullptr)
      *error = "TIFF has an invalid orientation value";
    return false;
  }
  if (orientation >= ORIENTATION_LEFTTOP) {
    if (error != nullptr)
      *error = "rotated TIFF orientations are not supported";
    return false;
  }
  if (!stream.size_known) {
    if (error != nullptr)
      *error = "TIFF decoding requires a reader with a known size";
    return false;
  }
  char rgba_error[1024]{};
  if (TIFFRGBAImageOK(tiff.value, rgba_error) != 1) {
    if (error != nullptr)
      *error = std::string("TIFF uses an unsupported pixel layout: ") +
               rgba_error;
    return false;
  }

  std::vector<uint32_t> raster(static_cast<size_t>(width) * height);
  if (TIFFReadRGBAImageOriented(tiff.value, width, height, raster.data(),
                                ORIENTATION_TOPLEFT, 0) != 1)
    return set_failure(stream, error,
                       "TIFF decoding failed: unable to decode first image");

  image->width = width;
  image->height = height;
  image->rgba.resize(image_bytes);
  for (size_t i = 0; i < raster.size(); ++i) {
    const uint32_t pixel = raster[i];
    const uint32_t alpha = TIFFGetA(pixel);
    image->rgba[i * 4] = alpha == 0
                             ? 0
                             : static_cast<uint8_t>(std::min<uint32_t>(
                                   255, (TIFFGetR(pixel) * 255U + alpha / 2U) /
                                            alpha));
    image->rgba[i * 4 + 1] = alpha == 0
                                 ? 0
                                 : static_cast<uint8_t>(std::min<uint32_t>(
                                       255, (TIFFGetG(pixel) * 255U +
                                             alpha / 2U) /
                                                alpha));
    image->rgba[i * 4 + 2] = alpha == 0
                                 ? 0
                                 : static_cast<uint8_t>(std::min<uint32_t>(
                                       255, (TIFFGetB(pixel) * 255U +
                                             alpha / 2U) /
                                                alpha));
    image->rgba[i * 4 + 3] = static_cast<uint8_t>(alpha);
  }
  return true;
}

}  // namespace plainroot::image::internal
