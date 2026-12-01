#include "test_suites.hpp"
#include "test_support.hpp"

#include <gif_lib.h>

#include <array>
#include <cstring>
#include <utility>

using namespace image_test;

namespace {
using namespace image_test;
void write_u16(std::vector<uint8_t> &bytes, size_t offset, uint16_t value) {
  bytes[offset] = static_cast<uint8_t>(value);
  bytes[offset + 1] = static_cast<uint8_t>(value >> 8);
}

void write_u32(std::vector<uint8_t> &bytes, size_t offset, uint32_t value) {
  for (size_t index = 0; index < 4; ++index)
    bytes[offset + index] = static_cast<uint8_t>(value >> (index * 8));
}

std::vector<uint8_t> make_bmp(bool top_down = false) {
  // 2x2, 24-bit BI_RGB, two bytes of row padding.
  std::vector<uint8_t> bytes(14 + 40 + 16, 0);
  bytes[0] = 'B';
  bytes[1] = 'M';
  write_u32(bytes, 2, static_cast<uint32_t>(bytes.size()));
  write_u32(bytes, 10, 54);
  write_u32(bytes, 14, 40);
  write_u32(bytes, 18, 2);
  write_u32(bytes, 22, top_down ? static_cast<uint32_t>(-2) : 2);
  write_u16(bytes, 26, 1);
  write_u16(bytes, 28, 24);
  write_u32(bytes, 34, 16);
  auto set_row = [&](size_t offset, bool bottom) {
    if (bottom) {
      bytes[offset] = 0xff;
      bytes[offset + 1] = 0;
      bytes[offset + 2] = 0;
      bytes[offset + 3] = 0xff;
      bytes[offset + 4] = 0xff;
      bytes[offset + 5] = 0xff;
    } else {
      bytes[offset] = 0;
      bytes[offset + 1] = 0;
      bytes[offset + 2] = 0xff;
      bytes[offset + 3] = 0;
      bytes[offset + 4] = 0xff;
      bytes[offset + 5] = 0;
    }
  };
  set_row(54, !top_down);
  set_row(62, top_down);
  return bytes;
}

std::vector<uint8_t> make_indexed_bmp(uint16_t bit_depth, bool top_down) {
  constexpr uint32_t width = 3;
  constexpr uint32_t height = 2;
  const uint32_t palette_entries = bit_depth == 1 ? 2 : 4;
  const uint32_t palette_bytes = palette_entries * 4;
  const uint32_t pixel_offset = 54 + palette_bytes;
  const uint32_t row_stride = ((width * bit_depth + 31) / 32) * 4;
  std::vector<uint8_t> bytes(pixel_offset + row_stride * height, 0);
  bytes[0] = 'B';
  bytes[1] = 'M';
  write_u32(bytes, 2, static_cast<uint32_t>(bytes.size()));
  write_u32(bytes, 10, pixel_offset);
  write_u32(bytes, 14, 40);
  write_u32(bytes, 18, width);
  write_u32(bytes, 22,
            top_down ? static_cast<uint32_t>(-static_cast<int32_t>(height))
                     : height);
  write_u16(bytes, 26, 1);
  write_u16(bytes, 28, bit_depth);
  write_u32(bytes, 34, row_stride * height);
  write_u32(bytes, 46, palette_entries);

  constexpr std::array<std::array<uint8_t, 3>, 4> palette{{
      {{255, 0, 0}},
      {{0, 255, 0}},
      {{0, 0, 255}},
      {{255, 255, 255}},
  }};
  for (uint32_t index = 0; index < palette_entries; ++index) {
    const size_t offset = 54 + static_cast<size_t>(index) * 4;
    bytes[offset] = palette[index][2];
    bytes[offset + 1] = palette[index][1];
    bytes[offset + 2] = palette[index][0];
  }
  const std::array<std::array<uint8_t, width>, height> indices =
      bit_depth == 1
          ? std::array<std::array<uint8_t, width>, height>{{{{0, 1, 1}},
                                                            {{1, 0, 1}}}}
          : std::array<std::array<uint8_t, width>, height>{
                {{{0, 1, 2}}, {{2, 1, 0}}}};
  for (uint32_t source_y = 0; source_y < height; ++source_y) {
    const uint32_t y = top_down ? source_y : height - 1 - source_y;
    uint8_t *row =
        bytes.data() + pixel_offset + static_cast<size_t>(y) * row_stride;
    for (uint32_t x = 0; x < width; ++x) {
      const uint8_t index = indices[source_y][x];
      if (bit_depth == 8)
        row[x] = index;
      else if (bit_depth == 4)
        row[x / 2] |= static_cast<uint8_t>(index << ((x & 1U) == 0 ? 4 : 0));
      else
        row[x / 8] |= static_cast<uint8_t>(index << (7 - (x & 7U)));
    }
  }
  return bytes;
}

std::vector<uint8_t> indexed_bmp_expected(uint16_t bit_depth) {
  constexpr std::array<std::array<uint8_t, 3>, 4> palette{{
      {{255, 0, 0}},
      {{0, 255, 0}},
      {{0, 0, 255}},
      {{255, 255, 255}},
  }};
  const std::array<std::array<uint8_t, 3>, 2> indices =
      bit_depth == 1
          ? std::array<std::array<uint8_t, 3>, 2>{{{{0, 1, 1}}, {{1, 0, 1}}}}
          : std::array<std::array<uint8_t, 3>, 2>{{{{0, 1, 2}}, {{2, 1, 0}}}};
  std::vector<uint8_t> expected(3 * 2 * 4, 0xff);
  for (size_t y = 0; y < indices.size(); ++y) {
    for (size_t x = 0; x < indices[y].size(); ++x) {
      const auto &color = palette[indices[y][x]];
      const size_t pixel = (y * indices[y].size() + x) * 4;
      std::copy(color.begin(), color.end(), expected.begin() + pixel);
      expected[pixel + 3] = 0xff;
    }
  }
  return expected;
}

std::vector<uint8_t> make_16bit_bmp(bool bitfields) {
  const uint32_t pixel_offset = bitfields ? 66 : 54;
  std::vector<uint8_t> bytes(pixel_offset + 4, 0);
  bytes[0] = 'B';
  bytes[1] = 'M';
  write_u32(bytes, 2, static_cast<uint32_t>(bytes.size()));
  write_u32(bytes, 10, pixel_offset);
  write_u32(bytes, 14, 40);
  write_u32(bytes, 18, 2);
  write_u32(bytes, 22, 1);
  write_u16(bytes, 26, 1);
  write_u16(bytes, 28, 16);
  if (bitfields) {
    write_u32(bytes, 30, 3);
    write_u32(bytes, 54, 0xf800);
    write_u32(bytes, 58, 0x07e0);
    write_u32(bytes, 62, 0x001f);
    write_u16(bytes, pixel_offset, 0xf800);
    write_u16(bytes, pixel_offset + 2, 0x07e0);
  } else {
    write_u16(bytes, pixel_offset, 0x7c00);
    write_u16(bytes, pixel_offset + 2, 0x03e0);
  }
  return bytes;
}

std::vector<uint8_t> make_32bit_bitfields_bmp() {
  constexpr uint32_t pixel_offset = 70;
  std::vector<uint8_t> bytes(pixel_offset + 8, 0);
  bytes[0] = 'B';
  bytes[1] = 'M';
  write_u32(bytes, 2, static_cast<uint32_t>(bytes.size()));
  write_u32(bytes, 10, pixel_offset);
  write_u32(bytes, 14, 56);
  write_u32(bytes, 18, 2);
  write_u32(bytes, 22, 1);
  write_u16(bytes, 26, 1);
  write_u16(bytes, 28, 32);
  write_u32(bytes, 30, 3);
  write_u32(bytes, 54, 0x00ff0000);
  write_u32(bytes, 58, 0x0000ff00);
  write_u32(bytes, 62, 0x000000ff);
  write_u32(bytes, 66, 0xff000000);
  write_u32(bytes, pixel_offset, 0x80804020);
  write_u32(bytes, pixel_offset + 4, 0xff102030);
  return bytes;
}

struct GifMemory {
  std::vector<uint8_t> bytes;
};

int gif_test_write(GifFileType *gif, const GifByteType *bytes, int count) {
  if (gif == nullptr || bytes == nullptr || count < 0)
    return 0;
  auto *memory = static_cast<GifMemory *>(gif->UserData);
  if (memory == nullptr)
    return 0;
  memory->bytes.insert(memory->bytes.end(), bytes, bytes + count);
  return count;
}

std::vector<uint8_t> encode_gif(uint32_t width, uint32_t height,
                                bool local_palette, bool interlaced,
                                bool transparent, uint32_t left = 0) {
  GifColorType global_colors[4]{
      {255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 255}};
  GifColorType local_colors[4]{
      {0, 255, 255}, {255, 0, 255}, {255, 255, 0}, {0, 0, 0}};
  ColorMapObject *palette =
      GifMakeMapObject(4, local_palette ? local_colors : global_colors);
  if (palette == nullptr)
    return {};
  GifMemory memory;
  int gif_error = 0;
  GifFileType *gif = EGifOpen(&memory, gif_test_write, &gif_error);
  if (gif == nullptr) {
    GifFreeMapObject(palette);
    return {};
  }
  EGifSetGifVersion(gif, true);
  bool valid =
      EGifPutScreenDesc(gif, static_cast<int>(width + left), static_cast<int>(height),
                        2, 1, local_palette ? nullptr : palette) == GIF_OK;
  if (valid && transparent) {
    const GifByteType control[4]{1, 0, 0, 3};
    valid = EGifPutExtensionLeader(gif, GRAPHICS_EXT_FUNC_CODE) == GIF_OK &&
            EGifPutExtensionBlock(gif, 4, control) == GIF_OK &&
            EGifPutExtensionTrailer(gif) == GIF_OK;
  }
  valid =
      valid && EGifPutImageDesc(gif, static_cast<int>(left), 0, static_cast<int>(width),
                                static_cast<int>(height), interlaced,
                                local_palette ? palette : nullptr) == GIF_OK;

  std::vector<GifPixelType> row(width);
  auto write_row = [&](uint32_t y) {
    for (uint32_t x = 0; x < width; ++x)
      row[x] = static_cast<GifPixelType>((x + y) % 4);
    return EGifPutLine(gif, row.data(), static_cast<int>(width)) == GIF_OK;
  };
  if (valid && interlaced) {
    for (const uint32_t start : {0U, 4U, 2U, 1U}) {
      const uint32_t step = start == 0   ? 8U
                            : start == 4 ? 8U
                            : start == 2 ? 4U
                                         : 2U;
      for (uint32_t y = start; valid && y < height; y += step)
        valid = write_row(y);
    }
  } else {
    for (uint32_t y = 0; valid && y < height; ++y)
      valid = write_row(y);
  }
  if (EGifCloseFile(gif, &gif_error) != GIF_OK)
    valid = false;
  GifFreeMapObject(palette);
  return valid ? std::move(memory.bytes) : std::vector<uint8_t>{};
}
} // namespace

bool test_bmp_gif() {
  const auto bmp = make_bmp();
  const auto bmp_top_down = make_bmp(true);
  const auto offset_frame = encode_gif(1, 1, false, false, false, 1);
  if (!test_reader_format(offset_frame, plainroot::image::Format::gif,
                          {0, 255, 0, 255, 255, 0, 0, 255}, 2, 1)) return false;
  const auto gif_global = encode_gif(2, 2, false, false, false);
  const auto gif_local_interlaced = encode_gif(8, 8, true, true, true);
  const auto gif_oversized = encode_gif(16385, 1, false, false, false);
  if (!check(!bmp.empty() && !bmp_top_down.empty(),
             "could not construct BMP fixtures") ||
      !check(!gif_global.empty() && !gif_local_interlaced.empty(),
             "could not construct GIF fixtures") ||
      !check(!gif_oversized.empty(), "could not construct oversized GIF"))
    return false;

  const std::vector<uint8_t> gif_global_expected{
      255, 0, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255,
  };
  if (!test_reader_format(gif_global, plainroot::image::Format::gif,
                          gif_global_expected, 2, 2) ||
      !test_file_api(gif_global, gif_global_expected, ".gif", 2, 2) ||
      !test_rejects_truncated(gif_global, plainroot::image::Format::gif))
    return false;

  std::vector<uint8_t> gif_local_expected(8 * 8 * 4, 0);
  const std::array<std::array<uint8_t, 3>, 4> local_palette{{
      {{0, 255, 255}},
      {{255, 0, 255}},
      {{255, 255, 0}},
      {{0, 0, 0}},
  }};
  for (uint32_t y = 0; y < 8; ++y) {
    for (uint32_t x = 0; x < 8; ++x) {
      const uint32_t palette_index = (x + y) % 4;
      if (palette_index == 3)
        continue;
      const size_t pixel = (static_cast<size_t>(y) * 8 + x) * 4;
      gif_local_expected[pixel] = local_palette[palette_index][0];
      gif_local_expected[pixel + 1] = local_palette[palette_index][1];
      gif_local_expected[pixel + 2] = local_palette[palette_index][2];
      gif_local_expected[pixel + 3] = 0xff;
    }
  }
  if (!test_reader_format(gif_local_interlaced, plainroot::image::Format::gif,
                          gif_local_expected, 8, 8) ||
      !test_rejects_truncated(gif_local_interlaced,
                              plainroot::image::Format::gif))
    return false;

  if (!test_reader_format(bmp, plainroot::image::Format::bmp, kSmallOpaque, 2,
                          2) ||
      !test_reader_format(bmp_top_down, plainroot::image::Format::bmp,
                          kSmallOpaque, 2, 2) ||
      !test_file_api(bmp, kSmallOpaque, ".bmp", 2, 2) ||
      !test_rejects_truncated(bmp, plainroot::image::Format::bmp))
    return false;

  for (const uint16_t depth : {1, 4, 8}) {
    const auto indexed = make_indexed_bmp(depth, false);
    const auto indexed_top_down = make_indexed_bmp(depth, true);
    const auto expected = indexed_bmp_expected(depth);
    if (!test_reader_format(indexed, plainroot::image::Format::bmp, expected, 3,
                            2) ||
        !test_reader_format(indexed_top_down, plainroot::image::Format::bmp,
                            expected, 3, 2))
      return false;
  }

  const auto bmp16 = make_16bit_bmp(false);
  const std::vector<uint8_t> bmp16_expected{
      255, 0, 0, 255, 0, 255, 0, 255,
  };
  const auto bmp565 = make_16bit_bmp(true);
  const auto bmp32 = make_32bit_bitfields_bmp();
  const std::vector<uint8_t> bmp32_expected{
      128, 64, 32, 128, 16, 32, 48, 255,
  };
  if (!test_reader_format(bmp16, plainroot::image::Format::bmp, bmp16_expected,
                          2, 1) ||
      !test_reader_format(bmp565, plainroot::image::Format::bmp, bmp16_expected,
                          2, 1) ||
      !test_reader_format(bmp32, plainroot::image::Format::bmp, bmp32_expected,
                          2, 1))
    return false;

  auto malformed_bmp = bmp;
  write_u32(malformed_bmp, 10, 1);
  if (!test_rejects_invalid(malformed_bmp, plainroot::image::Format::bmp))
    return false;
  auto malformed_gif = gif_local_interlaced;
  const std::array<uint8_t, 3> graphics_control{0x21, 0xf9, 4};
  const auto graphics_control_position =
      std::search(malformed_gif.begin(), malformed_gif.end(),
                  graphics_control.begin(), graphics_control.end());
  if (!check(graphics_control_position != malformed_gif.end(),
             "GIF fixture is missing its graphics control extension"))
    return false;
  malformed_gif[static_cast<size_t>(graphics_control_position -
                                    malformed_gif.begin()) +
                2] = 3;
  auto oversized_bmp = bmp;
  write_u32(oversized_bmp, 18, 16385);
  auto invalid_mask_bmp = make_32bit_bitfields_bmp();
  write_u32(invalid_mask_bmp, 54, 0);
  if (!test_c_api_rejects(oversized_bmp, PLAINROOT_IMAGE_FORMAT_BMP,
                          PLAINROOT_IMAGE_RESULT_TOO_LARGE) ||
      !test_c_api_rejects(malformed_bmp, PLAINROOT_IMAGE_FORMAT_BMP,
                          PLAINROOT_IMAGE_RESULT_DECODE_ERROR) ||
      !test_c_api_rejects(malformed_gif, PLAINROOT_IMAGE_FORMAT_GIF,
                          PLAINROOT_IMAGE_RESULT_DECODE_ERROR) ||
      !test_rejects_invalid(invalid_mask_bmp, plainroot::image::Format::bmp) ||
      !test_c_api_rejects(gif_oversized, PLAINROOT_IMAGE_FORMAT_GIF,
                          PLAINROOT_IMAGE_RESULT_TOO_LARGE))
    return false;
  return true;
}
