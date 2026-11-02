#include "internal.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace plainroot::image::internal {

namespace {

constexpr uint32_t kMaxHeaderBytes = 16U * 1024U * 1024U;

struct BmpStream {
  plainroot_core_stream_reader* reader = nullptr;
  uint64_t consumed = 0;
  plainroot_core_stream_result_v1 result = PLAINROOT_CORE_STREAM_OK;
  int32_t native_error = 0;
};

bool read_exact(BmpStream& stream, uint8_t* destination, size_t length) {
  size_t total = 0;
  while (total < length) {
    size_t count = 0;
    stream.result = plainroot_core_stream_reader_read_v1(
        stream.reader, destination + total, length - total, &count,
        &stream.native_error);
    if (stream.result != PLAINROOT_CORE_STREAM_OK || count == 0) return false;
    if (count > length - total) {
      stream.result = PLAINROOT_CORE_STREAM_IO_ERROR;
      return false;
    }
    total += count;
    stream.consumed += count;
  }
  return true;
}

bool skip_exact(BmpStream& stream, uint64_t length) {
  std::array<uint8_t, 4096> discard{};
  while (length != 0) {
    const size_t chunk = static_cast<size_t>(
        std::min<uint64_t>(length, discard.size()));
    if (!read_exact(stream, discard.data(), chunk)) return false;
    length -= chunk;
  }
  return true;
}

uint16_t u16(const uint8_t* bytes) {
  return static_cast<uint16_t>(bytes[0]) |
         (static_cast<uint16_t>(bytes[1]) << 8);
}

uint32_t u32(const uint8_t* bytes) {
  return static_cast<uint32_t>(bytes[0]) |
         (static_cast<uint32_t>(bytes[1]) << 8) |
         (static_cast<uint32_t>(bytes[2]) << 16) |
         (static_cast<uint32_t>(bytes[3]) << 24);
}

int32_t i32(const uint8_t* bytes) {
  return static_cast<int32_t>(u32(bytes));
}

struct ChannelMask {
  uint32_t mask = 0;
  uint32_t shift = 0;
  uint32_t maximum = 0;
};

bool make_mask(uint32_t mask, uint32_t bit_depth, ChannelMask* output) {
  if (mask == 0 || output == nullptr) return false;
  uint32_t shift = 0;
  while (((mask >> shift) & 1U) == 0U) ++shift;
  const uint32_t maximum = mask >> shift;
  if (maximum != std::numeric_limits<uint32_t>::max() &&
      (maximum & (maximum + 1U)) != 0)
    return false;
  if (bit_depth < 32 && (mask >> bit_depth) != 0) return false;
  *output = {mask, shift, maximum};
  return true;
}

uint8_t channel(uint32_t pixel, const ChannelMask& mask) {
  const uint64_t value = (pixel & mask.mask) >> mask.shift;
  return static_cast<uint8_t>((value * 255U + mask.maximum / 2U) /
                              mask.maximum);
}

void set_read_error(const BmpStream& stream, std::string* error) {
  if (error == nullptr) return;
  if (stream.result == PLAINROOT_CORE_STREAM_END_OF_STREAM)
    *error = "BMP decoding failed: unexpected end of stream";
  else
    *error = "unable to read image stream";
}

}  // namespace

bool load_bmp(plainroot_core_stream_reader* reader, plainroot_image* image,
              std::string* error) {
  if (reader == nullptr || image == nullptr) {
    if (error != nullptr) *error = "image input or output is null";
    return false;
  }

  BmpStream stream{.reader = reader};
  std::array<uint8_t, 14> file_header{};
  if (!read_exact(stream, file_header.data(), file_header.size())) {
    set_read_error(stream, error);
    return false;
  }
  if (file_header[0] != 'B' || file_header[1] != 'M') {
    if (error != nullptr) *error = "image is not a BMP file";
    return false;
  }
  const uint32_t pixel_offset = u32(file_header.data() + 10);

  std::array<uint8_t, 4> dib_size_bytes{};
  if (!read_exact(stream, dib_size_bytes.data(), dib_size_bytes.size())) {
    set_read_error(stream, error);
    return false;
  }
  const uint32_t dib_size = u32(dib_size_bytes.data());
  if (dib_size != 40 && dib_size != 52 && dib_size != 56 &&
      dib_size != 108 && dib_size != 124) {
    if (error != nullptr) *error = "BMP uses an unsupported DIB header";
    return false;
  }
  std::vector<uint8_t> dib(dib_size);
  std::copy(dib_size_bytes.begin(), dib_size_bytes.end(), dib.begin());
  if (!read_exact(stream, dib.data() + 4, dib.size() - 4)) {
    set_read_error(stream, error);
    return false;
  }

  const int32_t signed_width = i32(dib.data() + 4);
  const int32_t signed_height = i32(dib.data() + 8);
  const uint16_t planes = u16(dib.data() + 12);
  const uint16_t bit_depth = u16(dib.data() + 14);
  const uint32_t compression = u32(dib.data() + 16);
  const uint32_t colors_used = u32(dib.data() + 32);
  if (signed_width <= 0 || signed_height == 0 ||
      signed_height == std::numeric_limits<int32_t>::min() || planes != 1) {
    if (error != nullptr) *error = "BMP has invalid dimensions or planes";
    return false;
  }
  const uint32_t width = static_cast<uint32_t>(signed_width);
  const uint32_t height = static_cast<uint32_t>(
      signed_height < 0 ? -signed_height : signed_height);
  size_t image_bytes = 0;
  if (!checked_image_byte_count(width, height, "BMP", &image_bytes, error))
    return false;
  const bool top_down = signed_height < 0;
  if (bit_depth != 1 && bit_depth != 4 && bit_depth != 8 && bit_depth != 16 &&
      bit_depth != 24 && bit_depth != 32) {
    if (error != nullptr) *error = "BMP uses an unsupported pixel depth";
    return false;
  }
  const bool bitfields = compression == 3 || compression == 6;
  if ((compression != 0 && !bitfields) || (bitfields && bit_depth != 16 &&
                                            bit_depth != 32)) {
    if (error != nullptr) *error = "BMP uses unsupported compression";
    return false;
  }

  uint32_t red_mask = 0;
  uint32_t green_mask = 0;
  uint32_t blue_mask = 0;
  uint32_t alpha_mask = 0;
  if (bitfields) {
    if (dib_size >= 52) {
      red_mask = u32(dib.data() + 40);
      green_mask = u32(dib.data() + 44);
      blue_mask = u32(dib.data() + 48);
      if (dib_size >= 56) alpha_mask = u32(dib.data() + 52);
    } else {
      std::array<uint8_t, 16> masks{};
      const size_t mask_bytes = compression == 6 ? 16 : 12;
      if (!read_exact(stream, masks.data(), mask_bytes)) {
        set_read_error(stream, error);
        return false;
      }
      red_mask = u32(masks.data());
      green_mask = u32(masks.data() + 4);
      blue_mask = u32(masks.data() + 8);
      if (mask_bytes == 16) alpha_mask = u32(masks.data() + 12);
    }
  } else if (bit_depth == 16) {
    red_mask = 0x7c00;
    green_mask = 0x03e0;
    blue_mask = 0x001f;
  }

  ChannelMask red{};
  ChannelMask green{};
  ChannelMask blue{};
  ChannelMask alpha{};
  if ((bit_depth == 16 || bitfields) &&
      (!make_mask(red_mask, bit_depth, &red) ||
       !make_mask(green_mask, bit_depth, &green) ||
       !make_mask(blue_mask, bit_depth, &blue) ||
       (red_mask & green_mask) != 0 || (red_mask & blue_mask) != 0 ||
       (green_mask & blue_mask) != 0 ||
       (alpha_mask != 0 &&
        (!make_mask(alpha_mask, bit_depth, &alpha) ||
         (alpha_mask & (red_mask | green_mask | blue_mask)) != 0)))) {
    if (error != nullptr) *error = "BMP has invalid color bit masks";
    return false;
  }
  if (compression == 6 && alpha_mask == 0) {
    if (error != nullptr) *error = "BMP alpha bitfields have no alpha mask";
    return false;
  }

  std::vector<std::array<uint8_t, 4>> palette;
  if (bit_depth <= 8) {
    const uint32_t max_palette_entries = 1U << bit_depth;
    const uint32_t palette_entries =
        colors_used == 0 ? max_palette_entries : colors_used;
    if (palette_entries == 0 || palette_entries > max_palette_entries) {
      if (error != nullptr) *error = "BMP has an invalid color table size";
      return false;
    }
    palette.resize(palette_entries);
    for (auto& color : palette) {
      std::array<uint8_t, 4> entry{};
      if (!read_exact(stream, entry.data(), entry.size())) {
        set_read_error(stream, error);
        return false;
      }
      color = {entry[2], entry[1], entry[0], 0xff};
    }
  }

  if (pixel_offset < stream.consumed ||
      pixel_offset - stream.consumed > kMaxHeaderBytes) {
    if (error != nullptr) *error = "BMP pixel offset is invalid or too large";
    return false;
  }
  if (!skip_exact(stream, pixel_offset - stream.consumed)) {
    set_read_error(stream, error);
    return false;
  }

  const uint64_t row_bits = static_cast<uint64_t>(width) * bit_depth;
  const uint64_t row_stride_64 = ((row_bits + 31U) / 32U) * 4U;
  if (row_stride_64 > std::numeric_limits<size_t>::max()) {
    if (error != nullptr) *error = "BMP row is too large";
    return false;
  }
  const size_t row_stride = static_cast<size_t>(row_stride_64);
  std::vector<uint8_t> row(row_stride);
  image->width = width;
  image->height = height;
  image->rgba.resize(image_bytes);

  for (uint32_t source_y = 0; source_y < height; ++source_y) {
    if (!read_exact(stream, row.data(), row.size())) {
      set_read_error(stream, error);
      return false;
    }
    const uint32_t destination_y = top_down ? source_y : height - 1 - source_y;
    uint8_t* output = image->rgba.data() +
        static_cast<size_t>(destination_y) * width * 4;
    for (uint32_t x = 0; x < width; ++x) {
      uint8_t r = 0;
      uint8_t g = 0;
      uint8_t b = 0;
      uint8_t a = 0xff;
      if (bit_depth <= 8) {
        uint32_t index = 0;
        if (bit_depth == 8)
          index = row[x];
        else if (bit_depth == 4)
          index = (row[x / 2] >> ((x & 1U) == 0 ? 4 : 0)) & 0x0fU;
        else
          index = (row[x / 8] >> (7U - (x & 7U))) & 1U;
        if (index >= palette.size()) {
          if (error != nullptr) *error = "BMP palette index is out of range";
          return false;
        }
        r = palette[index][0];
        g = palette[index][1];
        b = palette[index][2];
      } else if (bit_depth == 24) {
        const size_t input = static_cast<size_t>(x) * 3;
        b = row[input];
        g = row[input + 1];
        r = row[input + 2];
      } else if (bit_depth == 16) {
        const uint32_t pixel = u16(row.data() + static_cast<size_t>(x) * 2);
        r = channel(pixel, red);
        g = channel(pixel, green);
        b = channel(pixel, blue);
        if (alpha_mask != 0) a = channel(pixel, alpha);
      } else if (bitfields) {
        const uint32_t pixel = u32(row.data() + static_cast<size_t>(x) * 4);
        r = channel(pixel, red);
        g = channel(pixel, green);
        b = channel(pixel, blue);
        if (alpha_mask != 0) a = channel(pixel, alpha);
      } else {
        const size_t input = static_cast<size_t>(x) * 4;
        b = row[input];
        g = row[input + 1];
        r = row[input + 2];
      }
      const size_t output_index = static_cast<size_t>(x) * 4;
      output[output_index] = r;
      output[output_index + 1] = g;
      output[output_index + 2] = b;
      output[output_index + 3] = a;
    }
  }
  return true;
}

}  // namespace plainroot::image::internal
