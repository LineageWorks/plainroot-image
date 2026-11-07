#include "test_support.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

using namespace image_test;

namespace {

std::vector<uint8_t> make_tga() {
  std::vector<uint8_t> bytes(18, 0);
  bytes[2] = 2;
  bytes[12] = 2;
  bytes[14] = 2;
  bytes[16] = 24;
  bytes[17] = 0x20;
  const std::array<uint8_t, 12> bgr{
      0, 0, 255, 0, 255, 0,
      255, 0, 0, 255, 255, 255,
  };
  bytes.insert(bytes.end(), bgr.begin(), bgr.end());
  return bytes;
}

std::vector<uint8_t> make_tga_rle() {
  std::vector<uint8_t> bytes(18, 0);
  bytes[2] = 10;
  bytes[12] = 2;
  bytes[14] = 2;
  bytes[16] = 24;
  bytes[17] = 0x20;
  // A two-pixel red run followed by two literal pixels: green and blue.
  const std::array<uint8_t, 11> rle{
      0x81, 0, 0, 255,
      0x01, 0, 255, 0, 255, 0, 0,
  };
  bytes.insert(bytes.end(), rle.begin(), rle.end());
  return bytes;
}

std::vector<uint8_t> make_hdr() {
  const std::string header =
      "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 1 +X 2\n";
  std::vector<uint8_t> bytes(header.begin(), header.end());
  const std::array<uint8_t, 8> pixels{
      128, 64, 0, 129,
      0, 0, 0, 0,
  };
  bytes.insert(bytes.end(), pixels.begin(), pixels.end());
  return bytes;
}

std::vector<uint8_t> make_hdr_rle() {
  const std::string header =
      "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 1 +X 8\n";
  std::vector<uint8_t> bytes(header.begin(), header.end());
  const std::array<uint8_t, 4> scanline_header{2, 2, 0, 8};
  bytes.insert(bytes.end(), scanline_header.begin(), scanline_header.end());
  // Four planar channels, each represented as a run of eight samples.
  bytes.insert(bytes.end(), {136, 128, 136, 64, 136, 0, 136, 129});
  return bytes;
}

std::vector<uint8_t> make_oversized_p6() {
  const std::string header = "P6\n16385 1\n255\n";
  return std::vector<uint8_t>(header.begin(), header.end());
}

}  // namespace

bool test_simple_raster_formats() {
  const std::vector<uint8_t> tga_expected{
      255, 0, 0, 255, 0, 255, 0, 255,
      0, 0, 255, 255, 255, 255, 255, 255,
  };
  const auto tga = make_tga();
  if (!test_reader_format(tga, plainroot::image::Format::tga, tga_expected, 2,
                          2) ||
      !test_file_api(tga, tga_expected, ".tga", 2, 2) ||
      !test_rejects_truncated(tga, plainroot::image::Format::tga))
    return false;

  const std::vector<uint8_t> rle_expected{
      255, 0, 0, 255, 255, 0, 0, 255,
      0, 255, 0, 255, 0, 0, 255, 255,
  };
  if (!test_reader_format(make_tga_rle(), plainroot::image::Format::tga,
                          rle_expected, 2, 2) ||
      !test_rejects_invalid(std::vector<uint8_t>(tga.begin(), tga.begin() + 18),
          plainroot::image::Format::tga))
    return false;

  const std::string p3 = "P3\n# RGB fixture\n2 1\n15\n15 0 0 0 8 15\n";
  const std::vector<uint8_t> p3_bytes(p3.begin(), p3.end());
  const std::vector<uint8_t> p3_expected{
      255, 0, 0, 255, 0, 136, 255, 255,
  };
  if (!test_reader_format(p3_bytes, plainroot::image::Format::netpbm,
                          p3_expected, 2, 1) ||
      !test_file_api(p3_bytes, p3_expected, ".ppm", 2, 1))
    return false;

  const std::string p2 = "P2\n2 1\n65535\n0 65535\n";
  const std::vector<uint8_t> p2_bytes(p2.begin(), p2.end());
  const std::vector<uint8_t> p2_expected{
      0, 0, 0, 255, 255, 255, 255, 255,
  };
  if (!test_reader_format(p2_bytes, plainroot::image::Format::netpbm,
                          p2_expected, 2, 1))
    return false;

  const std::array<uint8_t, 10> p6{'P', '6', '\n', '2', ' ', '1', '\n', '2',
                                    '5', '5'};
  std::vector<uint8_t> p6_bytes(p6.begin(), p6.end());
  p6_bytes.push_back('\n');
  p6_bytes.insert(p6_bytes.end(), {255, 0, 0, 0, 255, 0});
  const std::vector<uint8_t> p6_expected{
      255, 0, 0, 255, 0, 255, 0, 255,
  };
  if (!test_reader_format(p6_bytes, plainroot::image::Format::netpbm,
                          p6_expected, 2, 1) ||
      !test_rejects_truncated(p6_bytes, plainroot::image::Format::netpbm) ||
      !test_c_api_rejects(make_oversized_p6(), PLAINROOT_IMAGE_FORMAT_NETPBM,
                          PLAINROOT_IMAGE_RESULT_TOO_LARGE))
    return false;

  const std::vector<uint8_t> hdr = make_hdr();
  plainroot::core::stream::Reader reader;
  if (!check(plainroot::core::stream::Reader::open_memory(as_bytes(hdr), reader) ==
                 PLAINROOT_CORE_STREAM_OK,
             "could not create HDR reader"))
    return false;
  plainroot::image::Image hdr_image;
  std::string error;
  if (!check(plainroot::image::Image::load_reader(
                 reader, plainroot::image::Format::radiance_hdr, &hdr_image,
                 &error),
             error.c_str()) ||
      !check(hdr_image.valid() && hdr_image.width() == 2 &&
                 hdr_image.height() == 1 && hdr_image.rgba()[3] == 255 &&
                 hdr_image.rgba()[7] == 255 && hdr_image.rgba()[0] > 180 &&
                 hdr_image.rgba()[0] < 200 && hdr_image.rgba()[1] > 145 &&
                 hdr_image.rgba()[1] < 170 && hdr_image.rgba()[2] < 20 &&
                 hdr_image.rgba()[4] == 0 && hdr_image.rgba()[5] == 0 &&
                 hdr_image.rgba()[6] == 0,
             "Radiance HDR tone mapping or pixel layout is incorrect"))
    return false;
  if (!test_file_api(hdr, std::vector<uint8_t>(hdr_image.rgba(),
                                              hdr_image.rgba() + 8),
                     ".hdr", 2, 1))
    return false;

  const auto hdr_rle = make_hdr_rle();
  plainroot::core::stream::Reader rle_reader;
  if (!check(plainroot::core::stream::Reader::open_memory(as_bytes(hdr_rle),
                                                          rle_reader) ==
                 PLAINROOT_CORE_STREAM_OK,
             "could not create RLE HDR reader"))
    return false;
  plainroot::image::Image rle_image;
  error.clear();
  if (!check(plainroot::image::Image::load_reader(
                 rle_reader, plainroot::image::Format::radiance_hdr,
                 &rle_image, &error),
             error.c_str()) ||
      !check(rle_image.valid() && rle_image.width() == 8 &&
                 rle_image.height() == 1 && rle_image.rgba()[0] > 180,
             "Radiance HDR RLE scanline was decoded incorrectly") ||
      !test_rejects_truncated(hdr, plainroot::image::Format::radiance_hdr))
    return false;

  const std::string invalid_hdr_header =
      "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n?Y 1 +X 2\n";
  const std::vector<uint8_t> invalid_hdr(invalid_hdr_header.begin(),
                                         invalid_hdr_header.end());
  if (!test_rejects_invalid(invalid_hdr,
                            plainroot::image::Format::radiance_hdr))
    return false;
  return true;
}
