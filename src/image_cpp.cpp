#include <plainroot/image/image.hpp>

#include <array>

namespace plainroot::image {

bool Image::load_file(std::string_view path, Image* output,
                      std::string* error) {
  return load_file(path, DecodeOptions{}, output, error);
}

bool Image::load_file(std::string_view path, const DecodeOptions& options,
                      Image* output, std::string* error) {
  if (output == nullptr || path.empty()) {
    if (error != nullptr) *error = "image output and path are required";
    return false;
  }
  try {
    const std::string path_copy(path);
    std::array<char, 512> message{};
    plainroot_image* handle = nullptr;
    const plainroot_image_decode_options_v1 c_options{
        sizeof(plainroot_image_decode_options_v1), options.target_width_px,
        options.target_height_px};
    const auto result = ::plainroot_image_load_file_with_options_v1(
        path_copy.c_str(), &c_options, &handle, message.data(), message.size());
    if (result != PLAINROOT_IMAGE_RESULT_OK) {
      if (error != nullptr)
        *error = message[0] == '\0' ? "unable to load image" : message.data();
      return false;
    }
    Image loaded(handle);
    if (!loaded.valid()) {
      if (error != nullptr) *error = "image decoder returned invalid pixel data";
      return false;
    }
    *output = std::move(loaded);
    if (error != nullptr) error->clear();
    return true;
  } catch (const std::bad_alloc&) {
    if (error != nullptr) *error = "out of memory while loading image";
    return false;
  } catch (...) {
    if (error != nullptr) *error = "unexpected error while loading image";
    return false;
  }
}

bool Image::load_reader(plainroot::core::stream::Reader& reader,
                        Format format, Image* output, std::string* error) {
  if (output == nullptr || !reader) {
    if (error != nullptr) *error = "image reader and output are required";
    return false;
  }
  try {
    std::array<char, 512> message{};
    plainroot_image* handle = nullptr;
    const auto result = ::plainroot_image_load_reader_v1(
        reader.c_handle(), static_cast<plainroot_image_format_v1>(format),
        &handle, message.data(), message.size());
    if (result != PLAINROOT_IMAGE_RESULT_OK) {
      if (error != nullptr)
        *error = message[0] == '\0' ? "unable to decode image reader"
                                     : message.data();
      return false;
    }
    Image loaded(handle);
    if (!loaded.valid()) {
      if (error != nullptr) *error = "image decoder returned invalid pixel data";
      return false;
    }
    *output = std::move(loaded);
    if (error != nullptr) error->clear();
    return true;
  } catch (const std::bad_alloc&) {
    if (error != nullptr) *error = "out of memory while decoding image";
    return false;
  } catch (...) {
    if (error != nullptr) *error = "unexpected error while decoding image";
    return false;
  }
}

bool Image::load_seekable_reader(plainroot::core::stream::Reader& reader,
                                 Format format, Image* output,
                                 std::string* error) {
  if (output == nullptr || !reader) {
    if (error != nullptr) *error = "image reader and output are required";
    return false;
  }
  try {
    std::array<char, 512> message{};
    plainroot_image* handle = nullptr;
    const auto result = ::plainroot_image_load_seekable_reader_v1(
        reader.c_handle(), static_cast<plainroot_image_format_v1>(format),
        &handle, message.data(), message.size());
    if (result != PLAINROOT_IMAGE_RESULT_OK) {
      if (error != nullptr)
        *error = message[0] == '\0' ? "unable to decode image reader"
                                     : message.data();
      return false;
    }
    Image loaded(handle);
    if (!loaded.valid()) {
      if (error != nullptr) *error = "image decoder returned invalid pixel data";
      return false;
    }
    *output = std::move(loaded);
    if (error != nullptr) error->clear();
    return true;
  } catch (const std::bad_alloc&) {
    if (error != nullptr) *error = "out of memory while decoding image";
    return false;
  } catch (...) {
    if (error != nullptr) *error = "unexpected error while decoding image";
    return false;
  }
}

}  // namespace plainroot::image
