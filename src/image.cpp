#include "internal.hpp"

#include <plainroot/core/stream.hpp>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>

namespace plainroot::image::internal {

bool load_reader(plainroot_core_stream_reader* reader,
                 plainroot_image_format_v1 format, plainroot_image* image,
                 std::string* error) {
  switch (format) {
    case PLAINROOT_IMAGE_FORMAT_PNG:
      return load_png(reader, image, error);
    case PLAINROOT_IMAGE_FORMAT_JPEG:
      return load_jpeg(reader, image, error);
    case PLAINROOT_IMAGE_FORMAT_GIF:
      return load_gif(reader, image, error);
    default:
      if (error != nullptr)
        *error = "unsupported image format (use PNG, JPEG, or GIF)";
      return false;
  }
}

bool load_file(const std::string& path, plainroot_image* image,
               std::string* error) {
  std::string extension = std::filesystem::path(path).extension().string();
  std::transform(extension.begin(), extension.end(), extension.begin(),
                 [](unsigned char ch) {
                   return static_cast<char>(std::tolower(ch));
                 });
  plainroot_image_format_v1 format;
  if (extension == ".png") {
    format = PLAINROOT_IMAGE_FORMAT_PNG;
  } else if (extension == ".jpg" || extension == ".jpeg") {
    format = PLAINROOT_IMAGE_FORMAT_JPEG;
  } else if (extension == ".gif") {
    format = PLAINROOT_IMAGE_FORMAT_GIF;
  } else {
    if (error != nullptr)
      *error = "unsupported image format (use PNG, JPEG, or GIF): " + path;
    return false;
  }

  plainroot::core::stream::Reader reader;
  const auto result =
      plainroot::core::stream::Reader::open_file(path, reader);
  if (result != PLAINROOT_CORE_STREAM_OK) {
    if (error != nullptr) *error = "unable to open image: " + path;
    return false;
  }
  return load_reader(reader.c_handle(), format, image, error);
}

}  // namespace plainroot::image::internal

namespace {

void set_error(char* output, size_t size, const std::string& message) {
  if (output == nullptr || size == 0) return;
  const size_t length = std::min(size - 1, message.size());
  std::memcpy(output, message.data(), length);
  output[length] = '\0';
}

plainroot_image_result_v1 classify_error(const std::string& message) {
  if (message.starts_with("unable to open image:") ||
      message.starts_with("unable to read image stream"))
    return PLAINROOT_IMAGE_RESULT_IO_ERROR;
  if (message.starts_with("unsupported image format"))
    return PLAINROOT_IMAGE_RESULT_UNSUPPORTED_FORMAT;
  if (message.find("dimensions are too large") != std::string::npos)
    return PLAINROOT_IMAGE_RESULT_TOO_LARGE;
  return PLAINROOT_IMAGE_RESULT_DECODE_ERROR;
}

plainroot_image_result_v1 load_reader(
    plainroot_core_stream_reader* reader, plainroot_image_format_v1 format,
    plainroot_image** output, char* error_buffer, size_t error_buffer_size) {
  if (output != nullptr) *output = nullptr;
  if (reader == nullptr || output == nullptr) {
    set_error(error_buffer, error_buffer_size,
              "a stream reader and image output are required");
    return PLAINROOT_IMAGE_RESULT_INVALID_ARGUMENT;
  }
  try {
    auto image = std::make_unique<plainroot_image>();
    std::string error;
    if (!plainroot::image::internal::load_reader(reader, format, image.get(),
                                                  &error)) {
      set_error(error_buffer, error_buffer_size, error);
      return classify_error(error);
    }
    *output = image.release();
    if (error_buffer != nullptr && error_buffer_size != 0)
      error_buffer[0] = '\0';
    return PLAINROOT_IMAGE_RESULT_OK;
  } catch (const std::bad_alloc&) {
    set_error(error_buffer, error_buffer_size,
              "out of memory while decoding image");
    return PLAINROOT_IMAGE_RESULT_OUT_OF_MEMORY;
  } catch (...) {
    set_error(error_buffer, error_buffer_size,
              "unexpected image decoder failure");
    return PLAINROOT_IMAGE_RESULT_INTERNAL_ERROR;
  }
}

}  // namespace

extern "C" uint32_t plainroot_image_abi_version(void) {
  return PLAINROOT_IMAGE_ABI_VERSION;
}

extern "C" plainroot_image_result_v1 plainroot_image_load_file_v1(
    const char* path, plainroot_image** output, char* error_buffer,
    size_t error_buffer_size) {
  if (output != nullptr) *output = nullptr;
  if (path == nullptr || output == nullptr || path[0] == '\0') {
    set_error(error_buffer, error_buffer_size,
              "a non-empty image path is required");
    return PLAINROOT_IMAGE_RESULT_INVALID_ARGUMENT;
  }
  try {
    auto image = std::make_unique<plainroot_image>();
    std::string error;
    if (!plainroot::image::internal::load_file(path, image.get(), &error)) {
      set_error(error_buffer, error_buffer_size, error);
      return classify_error(error);
    }
    *output = image.release();
    if (error_buffer != nullptr && error_buffer_size != 0)
      error_buffer[0] = '\0';
    return PLAINROOT_IMAGE_RESULT_OK;
  } catch (const std::bad_alloc&) {
    set_error(error_buffer, error_buffer_size,
              "out of memory while decoding image");
    return PLAINROOT_IMAGE_RESULT_OUT_OF_MEMORY;
  } catch (...) {
    set_error(error_buffer, error_buffer_size,
              "unexpected image decoder failure");
    return PLAINROOT_IMAGE_RESULT_INTERNAL_ERROR;
  }
}

extern "C" plainroot_image_result_v1 plainroot_image_load_reader_v1(
    plainroot_core_stream_reader* reader, plainroot_image_format_v1 format,
    plainroot_image** output, char* error_buffer, size_t error_buffer_size) {
  return load_reader(reader, format, output, error_buffer, error_buffer_size);
}

extern "C" plainroot_image_result_v1 plainroot_image_get_data_v1(
    const plainroot_image* image, plainroot_image_data_v1* data) {
  if (image == nullptr || data == nullptr ||
      data->struct_size < sizeof(*data))
    return PLAINROOT_IMAGE_RESULT_INVALID_ARGUMENT;
  data->width = image->width;
  data->height = image->height;
  data->row_stride = static_cast<size_t>(image->width) * 4;
  data->rgba = image->rgba.data();
  data->byte_count = image->rgba.size();
  return PLAINROOT_IMAGE_RESULT_OK;
}

extern "C" void plainroot_image_destroy(plainroot_image* image) {
  delete image;
}
