#include "test_suites.hpp"
#include "test_support.hpp"

#include <jxl/encode.h>
#include <webp/encode.h>

#include <cstring>
#include <memory>

using namespace image_test;

namespace {
using namespace image_test;
std::vector<uint8_t> webp_with_canvas(const std::vector<uint8_t> &encoded,
                                      uint32_t width, uint32_t height) {
  if (encoded.size() < 12 || std::memcmp(encoded.data(), "RIFF", 4) != 0 ||
      std::memcmp(encoded.data() + 8, "WEBP", 4) != 0 || width == 0 ||
      height == 0 || width > 0x1000000U || height > 0x1000000U)
    return {};

  std::vector<uint8_t> frame = encoded;
  bool changed_vp8l_dimensions = false;
  for (size_t offset = 12; offset + 8 <= frame.size();) {
    const uint32_t chunk_size =
        static_cast<uint32_t>(frame[offset + 4]) |
        (static_cast<uint32_t>(frame[offset + 5]) << 8) |
        (static_cast<uint32_t>(frame[offset + 6]) << 16) |
        (static_cast<uint32_t>(frame[offset + 7]) << 24);
    if (std::memcmp(frame.data() + offset, "VP8L", 4) == 0) {
      if (chunk_size < 5 || offset + 8 + chunk_size > frame.size() ||
          frame[offset + 8] != 0x2f)
        return {};
      const size_t bits_offset = offset + 9;
      uint32_t bits = static_cast<uint32_t>(frame[bits_offset]) |
                      (static_cast<uint32_t>(frame[bits_offset + 1]) << 8) |
                      (static_cast<uint32_t>(frame[bits_offset + 2]) << 16) |
                      (static_cast<uint32_t>(frame[bits_offset + 3]) << 24);
      bits = (bits & 0xf0000000U) | (width - 1) | ((height - 1) << 14);
      for (size_t index = 0; index < 4; ++index)
        frame[bits_offset + index] = static_cast<uint8_t>(bits >> (index * 8));
      changed_vp8l_dimensions = true;
      break;
    }
    const size_t padded_chunk_size = chunk_size + (chunk_size & 1U);
    if (padded_chunk_size > frame.size() - offset - 8)
      return {};
    offset += 8 + padded_chunk_size;
  }
  if (!changed_vp8l_dimensions)
    return {};

  std::vector<uint8_t> result(encoded.begin(), encoded.begin() + 12);
  result.reserve(encoded.size() + 18);
  const std::array<uint8_t, 8> chunk_header{'V', 'P', '8', 'X', 10, 0, 0, 0};
  result.insert(result.end(), chunk_header.begin(), chunk_header.end());
  result.push_back(0x10); // Alpha channel is present in the wrapped fixture.
  result.insert(result.end(), 3, 0);
  const auto append_u24 = [&result](uint32_t value) {
    result.push_back(static_cast<uint8_t>(value));
    result.push_back(static_cast<uint8_t>(value >> 8));
    result.push_back(static_cast<uint8_t>(value >> 16));
  };
  append_u24(width - 1);
  append_u24(height - 1);
  result.insert(result.end(), frame.begin() + 12, frame.end());
  const uint32_t riff_size = static_cast<uint32_t>(result.size() - 8);
  for (size_t index = 0; index < 4; ++index)
    result[4 + index] = static_cast<uint8_t>(riff_size >> (index * 8));
  return result;
}

std::vector<uint8_t> encode_webp(const std::vector<uint8_t> &rgba,
                                 uint32_t width, uint32_t height) {
  uint8_t *output = nullptr;
  const size_t size = WebPEncodeLosslessRGBA(
      rgba.data(), static_cast<int>(width), static_cast<int>(height),
      static_cast<int>(width * 4), &output);
  if (size == 0 || output == nullptr)
    return {};
  std::vector<uint8_t> encoded(output, output + size);
  WebPFree(output);
  return encoded;
}

std::vector<uint8_t> encode_webp_lossy(const std::vector<uint8_t> &rgba,
                                       uint32_t width, uint32_t height) {
  uint8_t *output = nullptr;
  const size_t size = WebPEncodeRGBA(
      rgba.data(), static_cast<int>(width), static_cast<int>(height),
      static_cast<int>(width * 4), 90.0f, &output);
  if (size == 0 || output == nullptr)
    return {};
  std::vector<uint8_t> encoded(output, output + size);
  WebPFree(output);
  return encoded;
}

std::vector<uint8_t> encode_jxl(const std::vector<uint8_t> &rgba,
                                uint32_t width, uint32_t height,
                                bool use_container, bool lossless = true) {
  JxlEncoder *encoder = JxlEncoderCreate(nullptr);
  if (encoder == nullptr)
    return {};
  auto destroy_encoder = [](JxlEncoder *value) { JxlEncoderDestroy(value); };
  std::unique_ptr<JxlEncoder, decltype(destroy_encoder)> guard(encoder,
                                                               destroy_encoder);

  if (JxlEncoderUseContainer(encoder, use_container ? JXL_TRUE : JXL_FALSE) !=
      JXL_ENC_SUCCESS) {
    std::fprintf(stderr, "JXL fixture: could not set container mode\n");
    return {};
  }
  JxlBasicInfo basic_info{};
  JxlEncoderInitBasicInfo(&basic_info);
  basic_info.xsize = width;
  basic_info.ysize = height;
  basic_info.bits_per_sample = 8;
  basic_info.num_color_channels = 3;
  basic_info.num_extra_channels = 1;
  basic_info.alpha_bits = 8;
  basic_info.alpha_premultiplied = JXL_FALSE;
  basic_info.uses_original_profile = lossless ? JXL_TRUE : JXL_FALSE;
  if (JxlEncoderSetBasicInfo(encoder, &basic_info) != JXL_ENC_SUCCESS) {
    std::fprintf(stderr, "JXL fixture: could not set basic info\n");
    return {};
  }
  JxlExtraChannelInfo alpha{};
  JxlEncoderInitExtraChannelInfo(JXL_CHANNEL_ALPHA, &alpha);
  alpha.bits_per_sample = 8;
  if (JxlEncoderSetExtraChannelInfo(encoder, 0, &alpha) != JXL_ENC_SUCCESS) {
    std::fprintf(stderr, "JXL fixture: could not set alpha info\n");
    return {};
  }
  JxlColorEncoding color{};
  JxlColorEncodingSetToSRGB(&color, JXL_FALSE);
  if (JxlEncoderSetColorEncoding(encoder, &color) != JXL_ENC_SUCCESS) {
    std::fprintf(stderr, "JXL fixture: could not set color info\n");
    return {};
  }
  JxlEncoderFrameSettings *settings =
      JxlEncoderFrameSettingsCreate(encoder, nullptr);
  if (settings == nullptr) {
    std::fprintf(stderr, "JXL fixture: could not create frame settings\n");
    return {};
  }
  if (JxlEncoderSetFrameLossless(settings, lossless ? JXL_TRUE : JXL_FALSE) !=
      JXL_ENC_SUCCESS) {
    std::fprintf(stderr, "JXL fixture: could not set lossless mode (%d)\n",
                 static_cast<int>(JxlEncoderGetError(encoder)));
    return {};
  }
  // Use a high-quality lossy fixture so encoder defaults do not determine
  // whether the decoded gradient meets this test's channel-error bound.
  if (!lossless && JxlEncoderSetFrameDistance(settings, 0.1F) != JXL_ENC_SUCCESS)
    return {};
  JxlPixelFormat pixel_format{4, JXL_TYPE_UINT8, JXL_NATIVE_ENDIAN, 0};
  if (JxlEncoderAddImageFrame(settings, &pixel_format, rgba.data(),
                              rgba.size()) != JXL_ENC_SUCCESS) {
    std::fprintf(stderr, "JXL fixture: could not add frame\n");
    return {};
  }
  JxlEncoderCloseInput(encoder);

  std::vector<uint8_t> encoded(1024);
  uint8_t *next = encoded.data();
  size_t available = encoded.size();
  for (;;) {
    const JxlEncoderStatus status =
        JxlEncoderProcessOutput(encoder, &next, &available);
    if (status == JXL_ENC_SUCCESS)
      break;
    if (status != JXL_ENC_NEED_MORE_OUTPUT) {
      std::fprintf(stderr, "JXL fixture: output failed status=%d error=%d\n",
                   static_cast<int>(status),
                   static_cast<int>(JxlEncoderGetError(encoder)));
      return {};
    }
    const size_t used = static_cast<size_t>(next - encoded.data());
    encoded.resize(encoded.size() * 2);
    next = encoded.data() + used;
    available = encoded.size() - used;
  }
  encoded.resize(static_cast<size_t>(next - encoded.data()));
  return encoded;
}

} // namespace

bool test_webp_jpeg_xl() {
  const auto webp = encode_webp(kSmallRgba, 2, 2);
  const auto smooth_rgba = make_smooth_rgba(64, 32);
  const auto webp_lossy = encode_webp_lossy(smooth_rgba, 64, 32);
  const auto large_rgba = make_rgba();
  const auto webp_large = encode_webp(large_rgba, kWidth, kHeight);
  // Keep each axis legal while crossing the shared 64-megapixel output cap.
  const auto webp_oversized = webp_with_canvas(webp, 8192, 8193);
  constexpr uint32_t oversized_width = 16385;
  const std::vector<uint8_t> oversized_rgba(oversized_width * 4, 0xff);
  const auto jxl_codestream = encode_jxl(kSmallRgba, 2, 2, false);
  const auto jxl_container = encode_jxl(kSmallRgba, 2, 2, true);
  const auto jxl_lossy = encode_jxl(smooth_rgba, 64, 32, true, false);
  const auto jxl_large = encode_jxl(large_rgba, kWidth, kHeight, true);
  const auto jxl_oversized =
      encode_jxl(oversized_rgba, oversized_width, 1, true);
  auto malformed_webp = webp;
  malformed_webp[0] ^= 0xff;
  auto malformed_jxl = jxl_codestream;
  malformed_jxl[0] ^= 0xff;
  if (!check(!webp.empty() && !webp_lossy.empty() && !webp_large.empty() &&
                 !webp_oversized.empty(),
             "could not construct WebP fixtures") ||
      !check(!jxl_codestream.empty() && !jxl_container.empty() &&
                 !jxl_lossy.empty() && !jxl_large.empty() &&
                 !jxl_oversized.empty(),
             "could not construct JPEG XL fixtures"))
    return false;
  if (!check(jxl_codestream.size() >= 2 && jxl_codestream[0] == 0xff &&
                 jxl_codestream[1] == 0x0a,
             "raw JPEG XL fixture does not have a codestream signature") ||
      !check(jxl_container.size() >= 12 &&
                 std::memcmp(jxl_container.data() + 4, "JXL \r\n\x87\n", 8) ==
                     0,
             "JPEG XL container fixture has no container signature"))
    return false;

  if (!test_reader_format(webp, plainroot::image::Format::webp, kSmallRgba, 2,
                          2) ||
      !test_file_api(webp, kSmallRgba, ".webp", 2, 2) ||
      !test_file_api(webp, kSmallRgba, ".bmp", 2, 2, false) ||
      !test_rejects_truncated(webp, plainroot::image::Format::webp) ||
      !test_lossy_reader_format(webp_lossy, plainroot::image::Format::webp,
                                smooth_rgba, 64, 32, 24) ||
      !check(webp_large.size() > 16384,
             "large WebP fixture did not cross the decoder input chunk") ||
      !test_reader_format(webp_large, plainroot::image::Format::webp,
                          large_rgba, kWidth, kHeight) ||
      !test_c_api_rejects(webp_oversized, PLAINROOT_IMAGE_FORMAT_WEBP,
                          PLAINROOT_IMAGE_RESULT_TOO_LARGE) ||
      !test_c_api_rejects(malformed_webp, PLAINROOT_IMAGE_FORMAT_WEBP,
                          PLAINROOT_IMAGE_RESULT_DECODE_ERROR))
    return false;

  if (!test_reader_format(jxl_codestream, plainroot::image::Format::jpeg_xl,
                          kSmallRgba, 2, 2) ||
      !test_reader_format(jxl_container, plainroot::image::Format::jpeg_xl,
                          kSmallRgba, 2, 2) ||
      !test_file_api(jxl_container, kSmallRgba, ".jxl", 2, 2) ||
      !test_lossy_reader_format(jxl_lossy, plainroot::image::Format::jpeg_xl,
                                smooth_rgba, 64, 32, 24) ||
      !check(jxl_large.size() > 16384,
             "large JPEG XL fixture did not cross the decoder input chunk") ||
      !test_reader_format(jxl_large, plainroot::image::Format::jpeg_xl,
                          large_rgba, kWidth, kHeight) ||
      !test_rejects_truncated(jxl_container,
                              plainroot::image::Format::jpeg_xl) ||
      !test_c_api_rejects(jxl_oversized, PLAINROOT_IMAGE_FORMAT_JPEG_XL,
                          PLAINROOT_IMAGE_RESULT_TOO_LARGE) ||
      !test_c_api_rejects(malformed_jxl, PLAINROOT_IMAGE_FORMAT_JPEG_XL,
                          PLAINROOT_IMAGE_RESULT_DECODE_ERROR))
    return false;
  return true;
}
