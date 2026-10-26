#include <plainroot/core/stream.hpp>
#include <plainroot/image/image.h>
#include <plainroot/image/image.hpp>

#include <jpeglib.h>
#include <png.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

#include <unistd.h>

namespace {

constexpr uint32_t kWidth = 256;
constexpr uint32_t kHeight = 128;

bool check(bool condition, const char* message) {
  if (!condition)
    std::fprintf(stderr, "plainroot-image stream test failed: %s\n", message);
  return condition;
}

std::vector<uint8_t> make_rgba() {
  std::vector<uint8_t> pixels(static_cast<size_t>(kWidth) * kHeight * 4);
  uint32_t value = 0x12345678;
  for (size_t index = 0; index < pixels.size(); index += 4) {
    value = value * 1664525u + 1013904223u;
    pixels[index + 0] = static_cast<uint8_t>(value >> 24);
    pixels[index + 1] = static_cast<uint8_t>(value >> 16);
    pixels[index + 2] = static_cast<uint8_t>(value >> 8);
    pixels[index + 3] = 0xff;
  }
  return pixels;
}

std::vector<uint8_t> encode_png(const std::vector<uint8_t>& pixels) {
  png_image image{};
  image.version = PNG_IMAGE_VERSION;
  image.width = kWidth;
  image.height = kHeight;
  image.format = PNG_FORMAT_RGBA;
  png_alloc_size_t encoded_size = 0;
  if (!png_image_write_to_memory(&image, nullptr, &encoded_size, 0,
                                 pixels.data(), 0, nullptr))
    return {};
  std::vector<uint8_t> encoded(static_cast<size_t>(encoded_size));
  if (!png_image_write_to_memory(&image, encoded.data(), &encoded_size, 0,
                                 pixels.data(), 0, nullptr))
    return {};
  encoded.resize(static_cast<size_t>(encoded_size));
  return encoded;
}

std::vector<uint8_t> encode_jpeg(const std::vector<uint8_t>& rgba) {
  std::vector<uint8_t> rgb(static_cast<size_t>(kWidth) * kHeight * 3);
  for (size_t pixel = 0; pixel < static_cast<size_t>(kWidth) * kHeight; ++pixel)
    std::memcpy(rgb.data() + pixel * 3, rgba.data() + pixel * 4, 3);

  jpeg_compress_struct encoder{};
  jpeg_error_mgr error{};
  encoder.err = jpeg_std_error(&error);
  jpeg_create_compress(&encoder);
  unsigned char* output = nullptr;
  unsigned long output_size = 0;
  jpeg_mem_dest(&encoder, &output, &output_size);
  encoder.image_width = kWidth;
  encoder.image_height = kHeight;
  encoder.input_components = 3;
  encoder.in_color_space = JCS_RGB;
  jpeg_set_defaults(&encoder);
  jpeg_set_quality(&encoder, 90, TRUE);
  jpeg_start_compress(&encoder, TRUE);
  while (encoder.next_scanline < encoder.image_height) {
    JSAMPROW row = rgb.data() +
        static_cast<size_t>(encoder.next_scanline) * kWidth * 3;
    jpeg_write_scanlines(&encoder, &row, 1);
  }
  jpeg_finish_compress(&encoder);
  std::vector<uint8_t> encoded(output, output + output_size);
  std::free(output);
  jpeg_destroy_compress(&encoder);
  return encoded;
}

std::span<const std::byte> as_bytes(const std::vector<uint8_t>& data) {
  return {reinterpret_cast<const std::byte*>(data.data()), data.size()};
}

bool write_all(int fd, const uint8_t* data, size_t size) {
  size_t written = 0;
  while (written < size) {
    const ssize_t count = write(fd, data + written, size - written);
    if (count < 0 && errno == EINTR) continue;
    if (count <= 0) return false;
    written += static_cast<size_t>(count);
  }
  return true;
}

bool test_png_reader(const std::vector<uint8_t>& encoded,
                     const std::vector<uint8_t>& expected) {
  constexpr size_t prefix_size = 7;
  std::vector<uint8_t> prefixed(prefix_size + encoded.size());
  std::fill_n(prefixed.begin(), prefix_size, 0xa5);
  std::copy(encoded.begin(), encoded.end(), prefixed.begin() + prefix_size);
  plainroot::core::stream::Reader reader;
  if (!check(plainroot::core::stream::Reader::open_memory(as_bytes(prefixed),
                                                          reader) ==
                     PLAINROOT_CORE_STREAM_OK,
             "could not create PNG stream reader"))
    return false;
  uint64_t position = 0;
  if (!check(reader.seek(prefix_size,
                        plainroot::core::stream::SeekOrigin::begin,
                        position) == PLAINROOT_CORE_STREAM_OK &&
                 position == prefix_size,
             "could not position PNG reader before encoded data"))
    return false;
  plainroot::image::Image image;
  std::string error;
  const bool loaded = plainroot::image::Image::load_reader(
      reader, plainroot::image::Format::png, &image, &error);
  if (!check(loaded, error.c_str()))
    return false;
  return check(image.width() == kWidth && image.height() == kHeight &&
                   image.byte_count() == expected.size() &&
                   std::memcmp(image.rgba(), expected.data(), expected.size()) ==
                       0,
               "PNG output differs from the original RGBA pixels");
}

bool test_jpeg_reader_c_api(const std::vector<uint8_t>& encoded) {
  plainroot::core::stream::Reader reader;
  if (!check(plainroot::core::stream::Reader::open_memory(as_bytes(encoded),
                                                          reader) ==
                     PLAINROOT_CORE_STREAM_OK,
             "could not create JPEG stream reader"))
    return false;

  plainroot_image* image = nullptr;
  std::array<char, 256> error{};
  const auto result = plainroot_image_load_reader_v1(
      reader.c_handle(), PLAINROOT_IMAGE_FORMAT_JPEG, &image, error.data(),
      error.size());
  if (!check(result == PLAINROOT_IMAGE_RESULT_OK, error.data())) return false;

  plainroot_image_data_v1 data{};
  data.struct_size = sizeof(data);
  const bool valid = plainroot_image_get_data_v1(image, &data) ==
                         PLAINROOT_IMAGE_RESULT_OK &&
                     data.width == kWidth && data.height == kHeight &&
                     data.row_stride == static_cast<size_t>(kWidth) * 4 &&
                     data.byte_count ==
                         static_cast<size_t>(kWidth) * kHeight * 4;
  bool opaque = valid;
  for (size_t index = 3; opaque && index < data.byte_count; index += 4)
    opaque = data.rgba[index] == 0xff;
  plainroot_image_destroy(image);
  return check(valid && opaque, "JPEG output shape or alpha channel is wrong");
}

bool test_file_api(const std::vector<uint8_t>& encoded,
                   const std::vector<uint8_t>& expected) {
  char directory_template[] = "/tmp/plainroot-image-stream-XXXXXX";
  char* directory_name = mkdtemp(directory_template);
  if (!check(directory_name != nullptr,
             "could not create temporary image directory"))
    return false;
  const std::filesystem::path directory(directory_name);
  const std::filesystem::path path = directory / "sample.png";
  const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC,
                      0600);
  if (!check(fd >= 0, "could not create temporary PNG")) {
    std::filesystem::remove_all(directory);
    return false;
  }
  const bool written = write_all(fd, encoded.data(), encoded.size());
  const bool closed = close(fd) == 0;
  if (!check(written && closed, "could not write temporary PNG")) {
    std::filesystem::remove_all(directory);
    return false;
  }

  plainroot::image::Image image;
  std::string error;
  const bool decoded = plainroot::image::Image::load_file(
      path.native(), &image, &error);
  std::filesystem::remove_all(directory);
  return check(decoded, error.c_str()) &&
         check(image.width() == kWidth && image.height() == kHeight &&
                   image.byte_count() == expected.size() &&
                   std::memcmp(image.rgba(), expected.data(), expected.size()) ==
                       0,
               "file API output differs from the original PNG pixels");
}

}  // namespace

int main() {
  const auto rgba = make_rgba();
  const auto png = encode_png(rgba);
  const auto jpeg = encode_jpeg(rgba);
  if (!check(png.size() > 16384 && jpeg.size() > 16384,
             "test images are too small to exercise multiple reader chunks"))
    return 1;
  if (!test_png_reader(png, rgba)) return 2;
  if (!test_jpeg_reader_c_api(jpeg)) return 3;
  if (!test_file_api(png, rgba)) return 4;
  return 0;
}
