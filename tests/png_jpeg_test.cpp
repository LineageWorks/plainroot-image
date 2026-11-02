#include "test_suites.hpp"
#include "test_support.hpp"

#include <jpeglib.h>
#include <png.h>

#include <array>
#include <cstdlib>
#include <cstring>

namespace {

using namespace image_test;

std::vector<uint8_t> encode_png(const std::vector<uint8_t> &pixels,
                                uint32_t width = kWidth,
                                uint32_t height = kHeight) {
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

std::vector<uint8_t> encode_jpeg(const std::vector<uint8_t> &rgba,
                                 uint32_t width = kWidth,
                                 uint32_t height = kHeight) {
  std::vector<uint8_t> rgb(static_cast<size_t>(width) * height * 3);
  for (size_t pixel = 0; pixel < static_cast<size_t>(width) * height; ++pixel)
    std::memcpy(rgb.data() + pixel * 3, rgba.data() + pixel * 4, 3);

  jpeg_compress_struct encoder{};
  jpeg_error_mgr error{};
  encoder.err = jpeg_std_error(&error);
  jpeg_create_compress(&encoder);
  unsigned char *output = nullptr;
  unsigned long output_size = 0;
  jpeg_mem_dest(&encoder, &output, &output_size);
  encoder.image_width = width;
  encoder.image_height = height;
  encoder.input_components = 3;
  encoder.in_color_space = JCS_RGB;
  jpeg_set_defaults(&encoder);
  jpeg_set_quality(&encoder, 90, TRUE);
  jpeg_start_compress(&encoder, TRUE);
  while (encoder.next_scanline < encoder.image_height) {
    JSAMPROW row =
        rgb.data() + static_cast<size_t>(encoder.next_scanline) * width * 3;
    jpeg_write_scanlines(&encoder, &row, 1);
  }
  jpeg_finish_compress(&encoder);
  std::vector<uint8_t> encoded(output, output + output_size);
  std::free(output);
  jpeg_destroy_compress(&encoder);
  return encoded;
}

bool test_png_reader(const std::vector<uint8_t> &encoded,
                     const std::vector<uint8_t> &expected) {
  constexpr size_t prefix_size = 7;
  std::vector<uint8_t> prefixed(prefix_size + encoded.size());
  std::fill_n(prefixed.begin(), prefix_size, 0xa5);
  std::copy(encoded.begin(), encoded.end(), prefixed.begin() + prefix_size);
  plainroot::core::stream::Reader reader;
  if (!check(plainroot::core::stream::Reader::open_memory(
                 as_bytes(prefixed), reader) == PLAINROOT_CORE_STREAM_OK,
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
  if (!check(plainroot::image::Image::load_reader(
                 reader, plainroot::image::Format::png, &image, &error),
             error.c_str()))
    return false;
  return verify_image(image, expected, kWidth, kHeight,
                      "PNG output differs from the original RGBA pixels");
}

bool test_jpeg_reader_c_api(const std::vector<uint8_t> &encoded) {
  plainroot::core::stream::Reader reader;
  if (!check(plainroot::core::stream::Reader::open_memory(
                 as_bytes(encoded), reader) == PLAINROOT_CORE_STREAM_OK,
             "could not create JPEG stream reader"))
    return false;

  plainroot_image *image = nullptr;
  std::array<char, 256> error{};
  const auto result = plainroot_image_load_reader_v1(
      reader.c_handle(), PLAINROOT_IMAGE_FORMAT_JPEG, &image, error.data(),
      error.size());
  if (!check(result == PLAINROOT_IMAGE_RESULT_OK, error.data()))
    return false;

  plainroot_image_data_v1 data{};
  data.struct_size = sizeof(data);
  const bool valid =
      plainroot_image_get_data_v1(image, &data) == PLAINROOT_IMAGE_RESULT_OK &&
      data.width == kWidth && data.height == kHeight &&
      data.row_stride == static_cast<size_t>(kWidth) * 4 &&
      data.byte_count == static_cast<size_t>(kWidth) * kHeight * 4;
  bool opaque = valid;
  for (size_t index = 3; opaque && index < data.byte_count; index += 4)
    opaque = data.rgba[index] == 0xff;
  plainroot_image_destroy(image);
  return check(valid && opaque, "JPEG output shape or alpha channel is wrong");
}

} // namespace

bool test_png_jpeg() {
  const auto rgba = make_rgba();
  const auto png = encode_png(rgba);
  const auto jpeg = encode_jpeg(rgba);
  if (!check(png.size() > 16384 && jpeg.size() > 16384,
             "PNG and JPEG fixtures must cross the stream read chunk"))
    return false;
  constexpr uint32_t oversized_width = 16385;
  std::vector<uint8_t> oversized_rgba(oversized_width * 4, 0xff);
  const auto oversized_png = encode_png(oversized_rgba, oversized_width, 1);
  const auto oversized_jpeg = encode_jpeg(oversized_rgba, oversized_width, 1);
  auto malformed_png = png;
  malformed_png[0] ^= 0xff;
  auto malformed_jpeg = jpeg;
  malformed_jpeg[0] ^= 0xff;
  if (!check(!oversized_png.empty() && !oversized_jpeg.empty(),
             "could not construct oversized PNG/JPEG fixtures") ||
      !test_c_api_rejects(malformed_png, PLAINROOT_IMAGE_FORMAT_PNG,
                          PLAINROOT_IMAGE_RESULT_DECODE_ERROR) ||
      !test_c_api_rejects(malformed_jpeg, PLAINROOT_IMAGE_FORMAT_JPEG,
                          PLAINROOT_IMAGE_RESULT_DECODE_ERROR) ||
      !test_c_api_rejects(oversized_png, PLAINROOT_IMAGE_FORMAT_PNG,
                          PLAINROOT_IMAGE_RESULT_TOO_LARGE) ||
      !test_c_api_rejects(oversized_jpeg, PLAINROOT_IMAGE_FORMAT_JPEG,
                          PLAINROOT_IMAGE_RESULT_TOO_LARGE) ||
      !test_rejects_truncated(png, plainroot::image::Format::png) ||
      !test_rejects_truncated(jpeg, plainroot::image::Format::jpeg))
    return false;
  return test_png_reader(png, rgba) && test_jpeg_reader_c_api(jpeg) &&
         test_file_api(png, rgba, ".png", kWidth, kHeight);
}
