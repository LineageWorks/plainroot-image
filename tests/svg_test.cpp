#include "test_suites.hpp"
#include "test_support.hpp"

#include <png.h>

#include <array>
#include <string>
#include <string_view>

namespace {

using namespace image_test;

constexpr std::string_view kSvg =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"4\" height=\"2\" "
    "viewBox=\"0 0 4 2\"><rect width=\"4\" height=\"2\" "
    "fill=\"#ff0000\" fill-opacity=\"0.5\"/></svg>";

std::vector<uint8_t> bytes_of(std::string_view value) {
  return {value.begin(), value.end()};
}

std::vector<uint8_t> red_pixel_png() {
  const std::array<uint8_t, 4> pixel{255, 0, 0, 255};
  png_image png{};
  png.version = PNG_IMAGE_VERSION;
  png.width = 1;
  png.height = 1;
  png.format = PNG_FORMAT_RGBA;
  png_alloc_size_t size = 0;
  if (!png_image_write_to_memory(&png, nullptr, &size, 0, pixel.data(), 0,
                                 nullptr))
    return {};
  std::vector<uint8_t> encoded(static_cast<size_t>(size));
  if (!png_image_write_to_memory(&png, encoded.data(), &size, 0,
                                 pixel.data(), 0, nullptr))
    return {};
  encoded.resize(static_cast<size_t>(size));
  return encoded;
}

bool check_pixel(const plainroot::image::Image& image, uint32_t x, uint32_t y,
                 std::array<uint8_t, 4> expected, const char* message) {
  const size_t offset = (static_cast<size_t>(y) * image.width() + x) * 4;
  for (size_t channel = 0; channel < expected.size(); ++channel) {
    if (image.rgba()[offset + channel] != expected[channel])
      return check(false, message);
  }
  return true;
}

bool test_intrinsic_size_and_alpha() {
  const auto encoded = bytes_of(kSvg);
  plainroot::core::stream::Reader reader;
  if (!check(plainroot::core::stream::Reader::open_memory(as_bytes(encoded),
                                                          reader) ==
                 PLAINROOT_CORE_STREAM_OK,
             "could not create SVG reader"))
    return false;

  plainroot::image::Image image;
  std::string error;
  if (!check(plainroot::image::Image::load_reader(
                 reader, plainroot::image::Format::svg, &image, &error),
             error.c_str()))
    return false;
  return check(image.width() == 4 && image.height() == 2,
               "SVG intrinsic size was not preserved") &&
         check_pixel(image, 1, 1, {255, 0, 0, 128},
                     "SVG output was not converted to straight-alpha RGBA8");
}

bool test_target_size_file_load() {
  char directory_template[] = "/tmp/plainroot-image-svg-XXXXXX";
  char* directory_name = mkdtemp(directory_template);
  if (!check(directory_name != nullptr,
             "could not create temporary SVG directory"))
    return false;
  const std::filesystem::path directory(directory_name);
  const std::filesystem::path path = directory / "icon.svg";
  const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC,
                      0600);
  if (!check(fd >= 0, "could not create temporary SVG file")) {
    std::filesystem::remove_all(directory);
    return false;
  }
  const auto encoded = bytes_of(kSvg);
  const bool written = write_all(fd, encoded.data(), encoded.size());
  const bool closed = close(fd) == 0;
  if (!check(written && closed, "could not write temporary SVG")) {
    std::filesystem::remove_all(directory);
    return false;
  }

  plainroot::image::Image image;
  std::string error;
  const plainroot::image::DecodeOptions options{8, 8};
  const bool loaded =
      plainroot::image::Image::load_file(path.native(), options, &image, &error);
  std::filesystem::remove_all(directory);
  if (!check(loaded, error.c_str())) return false;
  return check(image.width() == 8 && image.height() == 8,
               "SVG did not use the requested output viewport") &&
         check_pixel(image, 4, 4, {255, 0, 0, 128},
                     "SVG target rendering changed its color or alpha") &&
         check_pixel(image, 4, 0, {0, 0, 0, 0},
                     "SVG target rendering did not preserve aspect ratio");
}

bool test_external_file_reference_is_not_loaded() {
  char directory_template[] = "/tmp/plainroot-image-svg-reference-XXXXXX";
  char* directory_name = mkdtemp(directory_template);
  if (!check(directory_name != nullptr,
             "could not create temporary SVG reference directory"))
    return false;
  const std::filesystem::path directory(directory_name);
  const std::filesystem::path image_path = directory / "external.png";
  const int fd = open(image_path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC,
                      0600);
  if (fd < 0) {
    std::filesystem::remove_all(directory);
    return check(false, "could not create external SVG reference fixture");
  }
  const auto png = red_pixel_png();
  const bool written = !png.empty() && write_all(fd, png.data(), png.size());
  const bool closed = close(fd) == 0;
  if (!written || !closed) {
    std::filesystem::remove_all(directory);
    return check(false, "could not write external reference fixture");
  }

  const std::string file_uri = "file://" + image_path.string();
  const std::string svg =
      "<svg xmlns=\"http://www.w3.org/2000/svg\" "
      "xmlns:xlink=\"http://www.w3.org/1999/xlink\" width=\"1\" "
      "height=\"1\"><image width=\"1\" height=\"1\" xlink:href=\"" +
      file_uri +
      "\"/></svg>";
  const auto encoded = bytes_of(svg);
  plainroot::core::stream::Reader reader;
  const bool reader_opened =
      plainroot::core::stream::Reader::open_memory(as_bytes(encoded), reader) ==
      PLAINROOT_CORE_STREAM_OK;
  if (!check(reader_opened,
             "could not create SVG external-reference reader")) {
    std::filesystem::remove_all(directory);
    return false;
  }

  plainroot::image::Image image;
  std::string error;
  const bool loaded = plainroot::image::Image::load_reader(
      reader, plainroot::image::Format::svg, &image, &error);
  std::filesystem::remove_all(directory);
  if (!check(loaded, error.c_str())) return false;
  return check(image.width() == 1 && image.height() == 1,
               "external-reference SVG has incorrect dimensions") &&
         check_pixel(image, 0, 0, {0, 0, 0, 0},
                     "SVG decoder loaded a local external file");
}

bool test_rejects_invalid_and_oversized() {
  if (!test_rejects_invalid(bytes_of("<svg>"),
                            plainroot::image::Format::svg))
    return false;
  constexpr std::string_view oversized =
      "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"16385\" "
      "height=\"1\"><rect width=\"1\" height=\"1\"/></svg>";
  return test_c_api_rejects(bytes_of(oversized), PLAINROOT_IMAGE_FORMAT_SVG,
                            PLAINROOT_IMAGE_RESULT_TOO_LARGE);
}

bool test_rejects_partial_target() {
  char directory_template[] = "/tmp/plainroot-image-svg-options-XXXXXX";
  char* directory_name = mkdtemp(directory_template);
  if (!check(directory_name != nullptr,
             "could not create temporary SVG options directory"))
    return false;
  const std::filesystem::path directory(directory_name);
  const std::filesystem::path path = directory / "icon.svg";
  const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC,
                      0600);
  if (fd < 0) {
    std::filesystem::remove_all(directory);
    return check(false, "could not create SVG options fixture");
  }
  const auto encoded = bytes_of(kSvg);
  const bool written = write_all(fd, encoded.data(), encoded.size());
  const bool closed = close(fd) == 0;
  if (!written || !closed) {
    std::filesystem::remove_all(directory);
    return check(false, "could not write SVG options fixture");
  }

  const plainroot_image_decode_options_v1 options{
      sizeof(plainroot_image_decode_options_v1), 24, 0};
  plainroot_image* image = reinterpret_cast<plainroot_image*>(uintptr_t{1});
  std::array<char, 256> error{};
  const auto result = plainroot_image_load_file_with_options_v1(
      path.c_str(), &options, &image, error.data(), error.size());
  std::filesystem::remove_all(directory);
  return check(result == PLAINROOT_IMAGE_RESULT_INVALID_ARGUMENT &&
                   image == nullptr,
               "C API accepted a partial SVG target size");
}

}  // namespace

bool test_svg() {
  return test_intrinsic_size_and_alpha() && test_target_size_file_load() &&
         test_external_file_reference_is_not_loaded() &&
         test_rejects_invalid_and_oversized() &&
         test_rejects_partial_target();
}
