#include "test_suites.hpp"
#include "test_support.hpp"

#include <png.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace {

using namespace image_test;

bool check_pixel(const plainroot::image::Image& image, uint32_t x, uint32_t y,
                 std::array<uint8_t, 4> expected, const char* message) {
  const size_t offset = (static_cast<size_t>(y) * image.width() + x) * 4U;
  for (size_t channel = 0; channel < expected.size(); ++channel) {
    if (image.rgba()[offset + channel] != expected[channel])
      return check(false, message);
  }
  return true;
}

struct IcoEntry {
  uint8_t width = 0;
  uint8_t height = 0;
  uint16_t bit_depth = 32;
  std::vector<uint8_t> payload;
};

void append_le16(std::vector<uint8_t>& output, uint16_t value) {
  output.push_back(static_cast<uint8_t>(value));
  output.push_back(static_cast<uint8_t>(value >> 8));
}

void append_le32(std::vector<uint8_t>& output, uint32_t value) {
  output.push_back(static_cast<uint8_t>(value));
  output.push_back(static_cast<uint8_t>(value >> 8));
  output.push_back(static_cast<uint8_t>(value >> 16));
  output.push_back(static_cast<uint8_t>(value >> 24));
}

void set_le32(std::vector<uint8_t>& output, size_t offset, uint32_t value) {
  for (size_t index = 0; index < 4; ++index)
    output[offset + index] = static_cast<uint8_t>(value >> (index * 8));
}

void append_be32(std::vector<uint8_t>& output, uint32_t value) {
  output.push_back(static_cast<uint8_t>(value >> 24));
  output.push_back(static_cast<uint8_t>(value >> 16));
  output.push_back(static_cast<uint8_t>(value >> 8));
  output.push_back(static_cast<uint8_t>(value));
}

void set_be32(std::vector<uint8_t>& output, size_t offset, uint32_t value) {
  for (size_t index = 0; index < 4; ++index)
    output[offset + index] =
        static_cast<uint8_t>(value >> ((3U - index) * 8U));
}

std::vector<uint8_t> encode_png(uint32_t width, uint32_t height,
                               std::array<uint8_t, 4> color) {
  std::vector<uint8_t> pixels(static_cast<size_t>(width) * height * 4U);
  for (size_t index = 0; index < pixels.size(); index += 4) {
    std::copy(color.begin(), color.end(), pixels.begin() + index);
  }
  png_image image{};
  image.version = PNG_IMAGE_VERSION;
  image.width = width;
  image.height = height;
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

std::vector<uint8_t> make_ico(const std::vector<IcoEntry>& entries) {
  if (entries.empty() || entries.size() > 255) return {};
  std::vector<uint8_t> output{0, 0, 1, 0};
  append_le16(output, static_cast<uint16_t>(entries.size()));
  const size_t directory_start = output.size();
  output.resize(output.size() + entries.size() * 16U, 0);
  size_t payload_offset = output.size();
  for (size_t index = 0; index < entries.size(); ++index) {
    const IcoEntry& entry = entries[index];
    const size_t directory = directory_start + index * 16U;
    output[directory] = entry.width;
    output[directory + 1U] = entry.height;
    output[directory + 2U] = 0;
    output[directory + 3U] = 0;
    output[directory + 4U] = 1;
    output[directory + 5U] = 0;
    output[directory + 6U] = static_cast<uint8_t>(entry.bit_depth);
    output[directory + 7U] = static_cast<uint8_t>(entry.bit_depth >> 8);
    set_le32(output, directory + 8U,
             static_cast<uint32_t>(entry.payload.size()));
    set_le32(output, directory + 12U,
             static_cast<uint32_t>(payload_offset));
    output.insert(output.end(), entry.payload.begin(), entry.payload.end());
    payload_offset += entry.payload.size();
  }
  return output;
}

std::vector<uint8_t> make_one_pixel_dib() {
  std::vector<uint8_t> dib;
  append_le32(dib, 40);  // BITMAPINFOHEADER
  append_le32(dib, 1);   // width
  append_le32(dib, 2);   // XOR plus AND-mask height
  append_le16(dib, 1);   // planes
  append_le16(dib, 32);  // BGRA
  append_le32(dib, 0);   // BI_RGB
  append_le32(dib, 4);   // XOR bitmap bytes
  append_le32(dib, 0);
  append_le32(dib, 0);
  append_le32(dib, 0);
  append_le32(dib, 0);
  dib.insert(dib.end(), {0, 0, 255, 255});  // bottom-up opaque red pixel
  dib.insert(dib.end(), {0, 0, 0, 0});     // AND mask: opaque
  return dib;
}

std::vector<uint8_t> make_icns(
    const std::vector<std::pair<std::array<char, 4>, std::vector<uint8_t>>>&
        entries) {
  std::vector<uint8_t> output{'i', 'c', 'n', 's', 0, 0, 0, 0};
  for (const auto& [type, payload] : entries) {
    output.insert(output.end(), type.begin(), type.end());
    append_be32(output, static_cast<uint32_t>(8U + payload.size()));
    output.insert(output.end(), payload.begin(), payload.end());
  }
  set_be32(output, 4, static_cast<uint32_t>(output.size()));
  return output;
}

bool load_seekable(const std::vector<uint8_t>& encoded,
                   plainroot::image::Format format,
                   plainroot::image::Image* image, std::string* error) {
  plainroot::core::stream::Reader reader;
  if (plainroot::core::stream::Reader::open_memory(as_bytes(encoded), reader) !=
      PLAINROOT_CORE_STREAM_OK)
    return false;
  return plainroot::image::Image::load_seekable_reader(reader, format, image,
                                                        error);
}

bool test_ico_png_and_dib_entries() {
  const auto small_png = encode_png(1, 1, {0, 255, 0, 255});
  const auto large_png = encode_png(32, 32, {0, 0, 255, 255});
  if (!check(!small_png.empty() && !large_png.empty(),
             "could not create ICO PNG fixtures"))
    return false;
  const auto ico = make_ico({
      IcoEntry{1, 1, 32, make_one_pixel_dib()},
      IcoEntry{32, 32, 32, large_png},
  });

  plainroot::image::Image largest;
  std::string error;
  if (!check(load_seekable(ico, plainroot::image::Format::ico, &largest,
                           &error),
             error.c_str()))
    return false;
  if (!check(largest.width() == 32 && largest.height() == 32,
             "ICO did not select its largest representation"))
    return false;
  const size_t blue_pixel = (16U * 32U + 16U) * 4U;
  if (!check(largest.rgba()[blue_pixel] == 0 &&
                 largest.rgba()[blue_pixel + 1U] == 0 &&
                 largest.rgba()[blue_pixel + 2U] == 255,
             "ICO PNG representation decoded incorrectly"))
    return false;

  char directory_template[] = "/tmp/plainroot-image-ico-XXXXXX";
  char* directory_name = mkdtemp(directory_template);
  if (!check(directory_name != nullptr,
             "could not create temporary ICO directory"))
    return false;
  const std::filesystem::path directory(directory_name);
  const std::filesystem::path path = directory / "app.ico";
  const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC,
                      0600);
  if (fd < 0) {
    std::filesystem::remove_all(directory);
    return check(false, "could not create temporary ICO file");
  }
  const bool written = write_all(fd, ico.data(), ico.size());
  const bool closed = close(fd) == 0;
  if (!written || !closed) {
    std::filesystem::remove_all(directory);
    return check(false, "could not write temporary ICO file");
  }
  plainroot::image::Image small;
  const plainroot::image::DecodeOptions options{1, 1};
  const bool loaded = plainroot::image::Image::load_file(
      path.native(), options, &small, &error);
  std::filesystem::remove_all(directory);
  return check(loaded, error.c_str()) &&
         check(small.width() == 1 && small.height() == 1,
               "ICO target size did not select the closest entry") &&
         check_pixel(small, 0, 0, {255, 0, 0, 255},
                     "ICO DIB pixels or transparency mask decoded incorrectly");
}

bool test_icns_png_entries() {
  const auto small_png = encode_png(16, 16, {255, 0, 0, 255});
  const auto large_png = encode_png(32, 32, {0, 255, 0, 255});
  if (!check(!small_png.empty() && !large_png.empty(),
             "could not create ICNS PNG fixtures"))
    return false;
  const auto icns = make_icns({
      {{{'i', 'c', 'p', '4'}}, small_png},
      {{{'i', 'c', 'p', '5'}}, large_png},
  });
  plainroot::image::Image image;
  std::string error;
  if (!check(load_seekable(icns, plainroot::image::Format::icns, &image,
                           &error),
             error.c_str()))
    return false;
  if (!check(image.width() == 32 && image.height() == 32,
             "ICNS did not choose the largest PNG-backed representation"))
    return false;
  const size_t pixel = (16U * 32U + 16U) * 4U;
  if (!check(image.rgba()[pixel] == 0 && image.rgba()[pixel + 1U] == 255 &&
                 image.rgba()[pixel + 2U] == 0,
             "ICNS PNG representation decoded incorrectly"))
    return false;

  char directory_template[] = "/tmp/plainroot-image-icns-XXXXXX";
  char* directory_name = mkdtemp(directory_template);
  if (!check(directory_name != nullptr,
             "could not create temporary ICNS directory"))
    return false;
  const std::filesystem::path directory(directory_name);
  const std::filesystem::path path = directory / "app.icns";
  const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC,
                      0600);
  if (fd < 0) {
    std::filesystem::remove_all(directory);
    return check(false, "could not create temporary ICNS file");
  }
  const bool written = write_all(fd, icns.data(), icns.size());
  const bool closed = close(fd) == 0;
  if (!written || !closed) {
    std::filesystem::remove_all(directory);
    return check(false, "could not write temporary ICNS file");
  }
  plainroot::image::Image selected;
  const plainroot::image::DecodeOptions options{16, 16};
  const bool selected_ok = plainroot::image::Image::load_file(
      path.native(), options, &selected, &error);
  std::filesystem::remove_all(directory);
  if (!check(selected_ok, error.c_str())) return false;
  return check(selected.width() == 16 && selected.height() == 16,
               "ICNS target size did not select the closest representation") &&
         check_pixel(selected, 0, 0, {255, 0, 0, 255},
                     "ICNS target-size selection chose the wrong representation");
}

bool test_rejects_malformed_containers() {
  const auto png = encode_png(2, 2, {1, 2, 3, 255});
  auto ico = make_ico({IcoEntry{2, 2, 32, png}});
  if (ico.size() < 22) return check(false, "could not create malformed ICO fixture");
  set_le32(ico, 18, 0xfffffff0U);
  if (!test_rejects_invalid(ico, plainroot::image::Format::ico, true))
    return false;

  auto icns = make_icns({{{{'i', 'c', 'p', '4'}}, png}});
  if (icns.size() < 8)
    return check(false, "could not create malformed ICNS fixture");
  set_be32(icns, 4, static_cast<uint32_t>(icns.size() + 1U));
  return test_rejects_invalid(icns, plainroot::image::Format::icns, true);
}

}  // namespace

bool test_icon_containers() {
  return test_ico_png_and_dib_entries() && test_icns_png_entries() &&
         test_rejects_malformed_containers();
}
