#pragma once

#include <plainroot/core/stream.hpp>
#include <plainroot/image/image.hpp>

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

namespace image_test {

inline constexpr uint32_t kWidth = 256;
inline constexpr uint32_t kHeight = 128;
inline const std::vector<uint8_t> kSmallRgba{
    255, 0, 0, 255, 0, 255, 0, 96, 0, 0, 255, 192, 0, 0, 0, 0,
};
inline const std::vector<uint8_t> kSmallOpaque{
    255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255,
};

inline std::vector<uint8_t> make_rgba() {
  std::vector<uint8_t> pixels(static_cast<size_t>(kWidth) * kHeight * 4);
  uint32_t value = 0x12345678;
  for (size_t index = 0; index < pixels.size(); index += 4) {
    value = value * 1664525u + 1013904223u;
    pixels[index] = static_cast<uint8_t>(value >> 24);
    pixels[index + 1] = static_cast<uint8_t>(value >> 16);
    pixels[index + 2] = static_cast<uint8_t>(value >> 8);
    pixels[index + 3] = 0xff;
  }
  return pixels;
}

inline std::vector<uint8_t> make_smooth_rgba(uint32_t width, uint32_t height) {
  std::vector<uint8_t> pixels(static_cast<size_t>(width) * height * 4);
  for (uint32_t y = 0; y < height; ++y) {
    for (uint32_t x = 0; x < width; ++x) {
      const size_t offset = (static_cast<size_t>(y) * width + x) * 4;
      pixels[offset] = static_cast<uint8_t>((x * 255U) / (width - 1));
      pixels[offset + 1] = static_cast<uint8_t>((y * 255U) / (height - 1));
      pixels[offset + 2] =
          static_cast<uint8_t>(((x + y) * 255U) / (width + height - 2));
      pixels[offset + 3] =
          static_cast<uint8_t>(128U + (x * 127U) / (width - 1));
    }
  }
  return pixels;
}

inline bool check(bool condition, const char *message) {
  if (!condition)
    std::fprintf(stderr, "plainroot-image test failed: %s\n", message);
  return condition;
}

inline std::span<const std::byte> as_bytes(const std::vector<uint8_t> &data) {
  return {reinterpret_cast<const std::byte *>(data.data()), data.size()};
}

inline bool write_all(int fd, const uint8_t *data, size_t size) {
  size_t written = 0;
  while (written < size) {
    const ssize_t count = write(fd, data + written, size - written);
    if (count < 0 && errno == EINTR)
      continue;
    if (count <= 0)
      return false;
    written += static_cast<size_t>(count);
  }
  return true;
}

inline bool verify_image(const plainroot::image::Image &image,
                         const std::vector<uint8_t> &expected, uint32_t width,
                         uint32_t height, const char *message) {
  if (!check(image.valid() && image.width() == width &&
                 image.height() == height &&
                 image.row_stride() == static_cast<size_t>(width) * 4 &&
                 image.byte_count() == expected.size(),
             message))
    return false;
  for (size_t index = 0; index < expected.size(); ++index) {
    if (image.rgba()[index] != expected[index]) {
      std::fprintf(stderr,
                   "plainroot-image test failed: %s at byte %zu "
                   "(expected %u, got %u)\n",
                   message, index, static_cast<unsigned>(expected[index]),
                   static_cast<unsigned>(image.rgba()[index]));
      return false;
    }
  }
  return true;
}

inline bool test_reader_format(const std::vector<uint8_t> &encoded,
                               plainroot::image::Format format,
                               const std::vector<uint8_t> &expected,
                               uint32_t width, uint32_t height,
                               bool seekable = false) {
  plainroot::core::stream::Reader reader;
  if (!check(plainroot::core::stream::Reader::open_memory(
                 as_bytes(encoded), reader) == PLAINROOT_CORE_STREAM_OK,
             "could not create format test reader"))
    return false;
  plainroot::image::Image image;
  std::string error;
  const bool loaded = seekable ? plainroot::image::Image::load_seekable_reader(
                                     reader, format, &image, &error)
                               : plainroot::image::Image::load_reader(
                                     reader, format, &image, &error);
  if (!check(loaded, error.c_str()))
    return false;
  return verify_image(image, expected, width, height,
                      "decoded pixels or RGBA8 layout differ from fixture");
}

inline bool test_lossy_reader_format(const std::vector<uint8_t> &encoded,
                                     plainroot::image::Format format,
                                     const std::vector<uint8_t> &expected,
                                     uint32_t width, uint32_t height,
                                     uint8_t maximum_channel_error) {
  plainroot::core::stream::Reader reader;
  if (!check(plainroot::core::stream::Reader::open_memory(
                 as_bytes(encoded), reader) == PLAINROOT_CORE_STREAM_OK,
             "could not create lossy format test reader"))
    return false;
  plainroot::image::Image image;
  std::string error;
  if (!check(
          plainroot::image::Image::load_reader(reader, format, &image, &error),
          error.c_str()))
    return false;
  if (!check(image.valid() && image.width() == width &&
                 image.height() == height &&
                 image.row_stride() == static_cast<size_t>(width) * 4 &&
                 image.byte_count() == expected.size(),
             "lossy decoder returned an invalid RGBA8 layout"))
    return false;
  for (size_t index = 0; index < expected.size(); ++index) {
    const int difference = static_cast<int>(image.rgba()[index]) -
                           static_cast<int>(expected[index]);
    if (std::abs(difference) > maximum_channel_error) {
      std::fprintf(stderr,
                   "plainroot-image test failed: lossy channel error %d "
                   "exceeds %u at byte %zu\n",
                   std::abs(difference),
                   static_cast<unsigned>(maximum_channel_error), index);
      return false;
    }
  }
  return true;
}

inline bool test_rejects_truncated(const std::vector<uint8_t> &encoded,
                                   plainroot::image::Format format,
                                   bool seekable = false) {
  if (encoded.size() < 2)
    return check(false, "encoded fixture is too small");
  const size_t remove =
      std::min<size_t>(16, std::max<size_t>(1, encoded.size() / 4));
  std::vector<uint8_t> truncated(encoded.begin(), encoded.end() - remove);
  plainroot::core::stream::Reader reader;
  if (!check(plainroot::core::stream::Reader::open_memory(
                 as_bytes(truncated), reader) == PLAINROOT_CORE_STREAM_OK,
             "could not create truncated-image reader"))
    return false;
  plainroot::image::Image image;
  std::string error;
  const bool loaded = seekable ? plainroot::image::Image::load_seekable_reader(
                                     reader, format, &image, &error)
                               : plainroot::image::Image::load_reader(
                                     reader, format, &image, &error);
  return check(!loaded, "decoder accepted truncated image data");
}

inline bool test_rejects_invalid(const std::vector<uint8_t> &encoded,
                                 plainroot::image::Format format,
                                 bool seekable = false) {
  plainroot::core::stream::Reader reader;
  if (!check(plainroot::core::stream::Reader::open_memory(
                 as_bytes(encoded), reader) == PLAINROOT_CORE_STREAM_OK,
             "could not create malformed-image reader"))
    return false;
  plainroot::image::Image image;
  std::string error;
  const bool loaded = seekable ? plainroot::image::Image::load_seekable_reader(
                                     reader, format, &image, &error)
                               : plainroot::image::Image::load_reader(
                                     reader, format, &image, &error);
  return check(!loaded, "decoder accepted malformed image data");
}

inline bool test_c_api_rejects(const std::vector<uint8_t> &encoded,
                               plainroot_image_format_v1 format,
                               plainroot_image_result_v1 expected_result,
                               bool seekable = false) {
  plainroot::core::stream::Reader reader;
  if (!check(plainroot::core::stream::Reader::open_memory(
                 as_bytes(encoded), reader) == PLAINROOT_CORE_STREAM_OK,
             "could not create C API result-check reader"))
    return false;
  plainroot_image *image = reinterpret_cast<plainroot_image *>(uintptr_t{1});
  std::array<char, 256> error{};
  const auto result =
      seekable
          ? plainroot_image_load_seekable_reader_v1(
                reader.c_handle(), format, &image, error.data(), error.size())
          : plainroot_image_load_reader_v1(reader.c_handle(), format, &image,
                                           error.data(), error.size());
  return check(result == expected_result && image == nullptr,
               error[0] == '\0' ? "C API returned an unexpected failure result"
                                : error.data());
}

inline bool test_file_api(const std::vector<uint8_t> &encoded,
                          const std::vector<uint8_t> &expected,
                          const char *extension, uint32_t width,
                          uint32_t height, bool should_load = true) {
  char directory_template[] = "/tmp/plainroot-image-stream-XXXXXX";
  char *directory_name = mkdtemp(directory_template);
  if (!check(directory_name != nullptr,
             "could not create temporary image directory"))
    return false;
  const std::filesystem::path directory(directory_name);
  const std::filesystem::path path =
      directory / (std::string("sample") + extension);
  const int fd =
      open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
  if (!check(fd >= 0, "could not create temporary image")) {
    std::filesystem::remove_all(directory);
    return false;
  }
  const bool written = write_all(fd, encoded.data(), encoded.size());
  const bool closed = close(fd) == 0;
  if (!check(written && closed, "could not write temporary image")) {
    std::filesystem::remove_all(directory);
    return false;
  }
  plainroot::image::Image image;
  std::string error;
  const bool decoded =
      plainroot::image::Image::load_file(path.native(), &image, &error);
  std::filesystem::remove_all(directory);
  if (!should_load)
    return check(!decoded,
                 "file loader accepted an extension/content mismatch");
  return check(decoded, error.c_str()) &&
         verify_image(image, expected, width, height,
                      "file API output differs from format fixture");
}

} // namespace image_test
