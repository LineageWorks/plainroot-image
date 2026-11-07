#include "encoded_input.hpp"
#include "internal.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace plainroot::image::internal {
namespace {

class ByteReader final {
 public:
  explicit ByteReader(std::span<const uint8_t> bytes) : bytes_(bytes) {}

  bool read_u8(uint8_t* output) {
    if (output == nullptr || position_ >= bytes_.size()) return false;
    *output = bytes_[position_++];
    return true;
  }

  bool read_le16(uint16_t* output) {
    uint8_t low = 0;
    uint8_t high = 0;
    if (output == nullptr || !read_u8(&low) || !read_u8(&high)) return false;
    *output = static_cast<uint16_t>(low) |
              (static_cast<uint16_t>(high) << 8);
    return true;
  }

  bool read_be16(uint16_t* output) {
    uint8_t high = 0;
    uint8_t low = 0;
    if (output == nullptr || !read_u8(&high) || !read_u8(&low)) return false;
    *output = (static_cast<uint16_t>(high) << 8) |
              static_cast<uint16_t>(low);
    return true;
  }

  bool skip(size_t count) {
    if (count > remaining()) return false;
    position_ += count;
    return true;
  }

  bool read(size_t count, const uint8_t** output) {
    if (output == nullptr || count > remaining()) return false;
    *output = bytes_.data() + position_;
    position_ += count;
    return true;
  }

  size_t remaining() const { return bytes_.size() - position_; }
  size_t position() const { return position_; }
  uint8_t at(size_t position) const { return bytes_[position]; }

 private:
  std::span<const uint8_t> bytes_;
  size_t position_ = 0;
};

uint8_t scale_sample(uint32_t value, uint32_t maximum) {
  return static_cast<uint8_t>((value * 255U + maximum / 2U) / maximum);
}

bool decode_tga_color(std::span<const uint8_t> pixel, uint8_t depth,
                      uint8_t attribute_bits, std::array<uint8_t, 4>* rgba) {
  if (rgba == nullptr) return false;
  (*rgba)[3] = 255;
  if (depth == 15 || depth == 16) {
    if (pixel.size() != 2) return false;
    const uint16_t value = static_cast<uint16_t>(pixel[0]) |
                           (static_cast<uint16_t>(pixel[1]) << 8);
    (*rgba)[2] = static_cast<uint8_t>(((value >> 0) & 0x1fU) * 255U / 31U);
    (*rgba)[1] = static_cast<uint8_t>(((value >> 5) & 0x1fU) * 255U / 31U);
    (*rgba)[0] = static_cast<uint8_t>(((value >> 10) & 0x1fU) * 255U / 31U);
    if (depth == 16 && attribute_bits != 0)
      (*rgba)[3] = (value & 0x8000U) != 0 ? 255 : 0;
    return true;
  }
  if (depth == 24 || depth == 32) {
    if (pixel.size() != depth / 8U) return false;
    (*rgba)[0] = pixel[2];
    (*rgba)[1] = pixel[1];
    (*rgba)[2] = pixel[0];
    if (depth == 32 && attribute_bits != 0) (*rgba)[3] = pixel[3];
    return true;
  }
  return false;
}

bool load_tga_bytes(std::span<const uint8_t> input, plainroot_image* image,
                    std::string* error) {
  ByteReader reader(input);
  std::array<uint8_t, 18> header{};
  const uint8_t* header_bytes = nullptr;
  if (!reader.read(header.size(), &header_bytes)) {
    if (error != nullptr) *error = "TGA decoding failed: truncated header";
    return false;
  }
  std::copy(header_bytes, header_bytes + header.size(), header.begin());
  const uint8_t id_length = header[0];
  const uint8_t color_map_type = header[1];
  const uint8_t image_type = header[2];
  const uint16_t color_map_first = static_cast<uint16_t>(header[3]) |
                                   (static_cast<uint16_t>(header[4]) << 8);
  const uint16_t color_map_length = static_cast<uint16_t>(header[5]) |
                                    (static_cast<uint16_t>(header[6]) << 8);
  const uint8_t color_map_depth = header[7];
  const uint16_t width = static_cast<uint16_t>(header[12]) |
                         (static_cast<uint16_t>(header[13]) << 8);
  const uint16_t height = static_cast<uint16_t>(header[14]) |
                          (static_cast<uint16_t>(header[15]) << 8);
  const uint8_t pixel_depth = header[16];
  const uint8_t descriptor = header[17];
  const bool indexed = image_type == 1 || image_type == 9;
  const bool true_color = image_type == 2 || image_type == 10;
  const bool grayscale = image_type == 3 || image_type == 11;
  const bool rle = image_type == 9 || image_type == 10 || image_type == 11;
  if ((!indexed && !true_color && !grayscale) ||
      (color_map_type != 0 && color_map_type != 1) ||
      (indexed != (color_map_type == 1)) || width == 0 || height == 0 ||
      (descriptor & 0xc0U) != 0 ||
      (indexed && (pixel_depth != 8 && pixel_depth != 16)) ||
      (true_color && pixel_depth != 15 && pixel_depth != 16 &&
       pixel_depth != 24 && pixel_depth != 32) ||
      (grayscale && pixel_depth != 8 && pixel_depth != 16) ||
      (indexed && (color_map_length == 0 ||
                   (color_map_depth != 15 && color_map_depth != 16 &&
                    color_map_depth != 24 && color_map_depth != 32)))) {
    if (error != nullptr) *error = "TGA decoding failed: unsupported header";
    return false;
  }
  size_t output_size = 0;
  if (!checked_image_byte_count(width, height, "TGA", &output_size, error))
    return false;
  if (!reader.skip(id_length)) {
    if (error != nullptr) *error = "TGA decoding failed: truncated image ID";
    return false;
  }

  std::vector<std::array<uint8_t, 4>> palette;
  if (indexed) {
    const size_t palette_pixel_bytes = (color_map_depth + 7U) / 8U;
    const size_t palette_size = static_cast<size_t>(color_map_length) *
                                palette_pixel_bytes;
    const uint8_t* palette_bytes = nullptr;
    if (!reader.read(palette_size, &palette_bytes)) {
      if (error != nullptr)
        *error = "TGA decoding failed: truncated color map";
      return false;
    }
    palette.resize(color_map_length);
    for (size_t i = 0; i < palette.size(); ++i) {
      const auto pixel = std::span<const uint8_t>(
          palette_bytes + i * palette_pixel_bytes, palette_pixel_bytes);
      if (!decode_tga_color(pixel, color_map_depth, descriptor & 0x0fU,
                            &palette[i])) {
        if (error != nullptr)
          *error = "TGA decoding failed: invalid color map entry";
        return false;
      }
    }
  }

  image->rgba.assign(output_size, 0);
  const uint32_t pixel_count = static_cast<uint32_t>(width) * height;
  const bool top_origin = (descriptor & 0x20U) != 0;
  const bool right_origin = (descriptor & 0x10U) != 0;
  const uint8_t attribute_bits = descriptor & 0x0fU;
  auto read_pixel = [&](std::array<uint8_t, 4>* rgba) {
    if (rgba == nullptr) return false;
    if (indexed) {
      uint32_t index = 0;
      if (pixel_depth == 8) {
        uint8_t value = 0;
        if (!reader.read_u8(&value)) return false;
        index = value;
      } else {
        uint16_t value = 0;
        if (!reader.read_le16(&value)) return false;
        index = value;
      }
      if (index < color_map_first ||
          index - color_map_first >= palette.size())
        return false;
      *rgba = palette[index - color_map_first];
      return true;
    }
    if (grayscale) {
      uint8_t gray = 0;
      if (!reader.read_u8(&gray)) return false;
      (*rgba)[0] = gray;
      (*rgba)[1] = gray;
      (*rgba)[2] = gray;
      (*rgba)[3] = 255;
      if (pixel_depth == 16 && !reader.read_u8(&(*rgba)[3])) return false;
      return true;
    }
    const size_t pixel_bytes = (pixel_depth + 7U) / 8U;
    const uint8_t* pixel = nullptr;
    if (!reader.read(pixel_bytes, &pixel)) return false;
    return decode_tga_color(std::span<const uint8_t>(pixel, pixel_bytes),
                            pixel_depth, attribute_bits, rgba);
  };
  auto store_pixel = [&](uint32_t source_index,
                         const std::array<uint8_t, 4>& rgba) {
    const uint32_t source_x = source_index % width;
    const uint32_t source_y = source_index / width;
    const uint32_t target_x = right_origin ? width - 1U - source_x : source_x;
    const uint32_t target_y = top_origin ? source_y : height - 1U - source_y;
    const size_t offset =
        (static_cast<size_t>(target_y) * width + target_x) * 4U;
    std::copy(rgba.begin(), rgba.end(), image->rgba.begin() + offset);
  };

  uint32_t decoded = 0;
  while (decoded < pixel_count) {
    uint32_t run_length = 1;
    bool run_packet = false;
    if (rle) {
      uint8_t packet = 0;
      if (!reader.read_u8(&packet)) {
        if (error != nullptr)
          *error = "TGA decoding failed: truncated RLE packet";
        return false;
      }
      run_packet = (packet & 0x80U) != 0;
      run_length = (packet & 0x7fU) + 1U;
      if (run_length > pixel_count - decoded) {
        if (error != nullptr)
          *error = "TGA decoding failed: RLE packet exceeds image bounds";
        return false;
      }
    }
    std::array<uint8_t, 4> repeated{};
    if (run_packet && !read_pixel(&repeated)) {
      if (error != nullptr)
        *error = "TGA decoding failed: truncated pixel data";
      return false;
    }
    for (uint32_t i = 0; i < run_length; ++i) {
      std::array<uint8_t, 4> rgba = repeated;
      if (!run_packet && !read_pixel(&rgba)) {
        if (error != nullptr)
          *error = "TGA decoding failed: truncated pixel data";
        return false;
      }
      store_pixel(decoded++, rgba);
    }
  }
  image->width = width;
  image->height = height;
  return true;
}

class PnmLexer final {
 public:
  explicit PnmLexer(std::span<const uint8_t> data) : data_(data) {}

  bool token(std::string_view* output) {
    if (output == nullptr) return false;
    skip_space_and_comments();
    if (position_ >= data_.size()) return false;
    const size_t start = position_;
    while (position_ < data_.size() && !is_space(data_[position_]) &&
           data_[position_] != '#')
      ++position_;
    if (start == position_) return false;
    *output = std::string_view(
        reinterpret_cast<const char*>(data_.data() + start),
        position_ - start);
    return true;
  }

  bool binary_separator() {
    if (position_ >= data_.size() || !is_space(data_[position_])) return false;
    const uint8_t first = data_[position_++];
    if (first == '\r' && position_ < data_.size() && data_[position_] == '\n')
      ++position_;
    return true;
  }

  bool ascii_sample(uint32_t maximum, uint32_t* value) {
    std::string_view text;
    if (value == nullptr || !token(&text)) return false;
    const auto result = std::from_chars(text.data(), text.data() + text.size(),
                                        *value);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size() &&
           *value <= maximum;
  }

  bool binary_sample(uint32_t maximum, uint32_t* value) {
    if (value == nullptr) return false;
    if (maximum < 256U) {
      if (position_ >= data_.size()) return false;
      *value = data_[position_++];
    } else {
      if (data_.size() - position_ < 2) return false;
      *value = (static_cast<uint32_t>(data_[position_]) << 8) |
               data_[position_ + 1];
      position_ += 2;
    }
    return *value <= maximum;
  }

  bool binary_bitmap_bit(uint8_t* value) {
    if (position_ >= data_.size() || value == nullptr) return false;
    *value = data_[position_++];
    return true;
  }

  bool binary_remaining(size_t count, const uint8_t** bytes) {
    if (bytes == nullptr || count > data_.size() - position_) return false;
    *bytes = data_.data() + position_;
    position_ += count;
    return true;
  }

  size_t position() const { return position_; }
  size_t remaining() const { return data_.size() - position_; }

 private:
  static bool is_space(uint8_t value) {
    return value == ' ' || value == '\t' || value == '\n' || value == '\r' ||
           value == '\v' || value == '\f';
  }

  void skip_space_and_comments() {
    for (;;) {
      while (position_ < data_.size() && is_space(data_[position_])) ++position_;
      if (position_ >= data_.size() || data_[position_] != '#') return;
      while (position_ < data_.size() && data_[position_] != '\n' &&
             data_[position_] != '\r')
        ++position_;
    }
  }

  std::span<const uint8_t> data_;
  size_t position_ = 0;
};

bool load_netpbm_bytes(std::span<const uint8_t> input, plainroot_image* image,
                       std::string* error) {
  PnmLexer lexer(input);
  std::string_view magic;
  if (!lexer.token(&magic) || magic.size() != 2 || magic[0] != 'P' ||
      magic[1] < '1' || magic[1] > '6') {
    if (error != nullptr) *error = "Netpbm decoding failed: invalid magic";
    return false;
  }
  const uint8_t kind = static_cast<uint8_t>(magic[1] - '0');
  const bool bitmap = kind == 1 || kind == 4;
  const bool ascii = kind <= 3;
  const uint32_t channels = (kind == 3 || kind == 6) ? 3U : 1U;
  std::string_view token;
  auto parse_dimension = [&](uint32_t* value) {
    if (!lexer.token(&token) || value == nullptr) return false;
    const auto parsed = std::from_chars(token.data(), token.data() + token.size(),
                                        *value);
    return parsed.ec == std::errc{} &&
           parsed.ptr == token.data() + token.size() && *value != 0;
  };
  uint32_t width = 0;
  uint32_t height = 0;
  if (!parse_dimension(&width) || !parse_dimension(&height)) {
    if (error != nullptr) *error = "Netpbm decoding failed: invalid dimensions";
    return false;
  }
  uint32_t maximum = 1;
  if (!bitmap) {
    if (!lexer.token(&token)) {
      if (error != nullptr) *error = "Netpbm decoding failed: missing maximum";
      return false;
    }
    const auto parsed = std::from_chars(token.data(), token.data() + token.size(),
                                        maximum);
    if (parsed.ec != std::errc{} || parsed.ptr != token.data() + token.size() ||
        maximum == 0 || maximum > 65535U) {
      if (error != nullptr) *error = "Netpbm decoding failed: invalid maximum";
      return false;
    }
  }

  size_t output_size = 0;
  if (!checked_image_byte_count(width, height, "Netpbm", &output_size, error))
    return false;
  if (!ascii && !lexer.binary_separator()) {
    if (error != nullptr)
      *error = "Netpbm decoding failed: missing binary raster separator";
    return false;
  }

  image->rgba.resize(output_size);
  const uint64_t sample_count = static_cast<uint64_t>(width) * height * channels;
  if (kind == 4) {
    const uint64_t row_bytes = (static_cast<uint64_t>(width) + 7U) / 8U;
    const uint64_t raster_bytes = row_bytes * height;
    if (raster_bytes > std::numeric_limits<size_t>::max()) {
      if (error != nullptr) *error = "Netpbm decoding failed: image is too large";
      return false;
    }
    const uint8_t* raster = nullptr;
    if (!lexer.binary_remaining(static_cast<size_t>(raster_bytes), &raster)) {
      if (error != nullptr)
        *error = "Netpbm decoding failed: truncated bitmap raster";
      return false;
    }
    for (uint32_t y = 0; y < height; ++y) {
      for (uint32_t x = 0; x < width; ++x) {
        const uint8_t packed = raster[static_cast<size_t>(y * row_bytes + x / 8U)];
        const bool black = ((packed >> (7U - (x & 7U))) & 1U) != 0;
        const uint8_t value = black ? 0 : 255;
        const size_t offset = (static_cast<size_t>(y) * width + x) * 4U;
        image->rgba[offset] = value;
        image->rgba[offset + 1] = value;
        image->rgba[offset + 2] = value;
        image->rgba[offset + 3] = 255;
      }
    }
  } else {
    for (uint64_t sample = 0; sample < sample_count; ++sample) {
      uint32_t value = 0;
      if (!(ascii ? lexer.ascii_sample(maximum, &value)
                  : lexer.binary_sample(maximum, &value))) {
        if (error != nullptr)
          *error = "Netpbm decoding failed: truncated or invalid raster";
        image->rgba.clear();
        return false;
      }
      const uint8_t converted =
          bitmap ? (value == 0 ? 255 : 0) : scale_sample(value, maximum);
      const size_t pixel_index = static_cast<size_t>(sample / channels);
      const uint32_t channel_index = static_cast<uint32_t>(sample % channels);
      const size_t offset = pixel_index * 4U;
      if (channels == 1) {
        image->rgba[offset] = converted;
        image->rgba[offset + 1] = converted;
        image->rgba[offset + 2] = converted;
        image->rgba[offset + 3] = 255;
      } else {
        image->rgba[offset + channel_index] = converted;
        if (channel_index == 2) image->rgba[offset + 3] = 255;
      }
    }
  }
  image->width = width;
  image->height = height;
  return true;
}

bool parse_u32(std::string_view text, uint32_t* value) {
  if (value == nullptr || text.empty()) return false;
  const auto result = std::from_chars(text.data(), text.data() + text.size(),
                                      *value);
  return result.ec == std::errc{} && result.ptr == text.data() + text.size() &&
         *value != 0;
}

uint8_t linear_to_srgb(float linear) {
  if (!std::isfinite(linear) || linear <= 0.0F) return 0;
  // Reinhard tone mapping keeps HDR radiance in range before sRGB encoding.
  const float mapped = linear / (1.0F + linear);
  const float encoded = mapped <= 0.0031308F
                            ? mapped * 12.92F
                            : 1.055F * std::pow(mapped, 1.0F / 2.4F) - 0.055F;
  return static_cast<uint8_t>(std::clamp(encoded * 255.0F + 0.5F, 0.0F,
                                         255.0F));
}

bool read_rgbe(std::span<const uint8_t> input, size_t* position,
               std::array<uint8_t, 4>* pixel) {
  if (position == nullptr || pixel == nullptr ||
      *position > input.size() || input.size() - *position < 4)
    return false;
  std::copy_n(input.data() + *position, 4, pixel->begin());
  *position += 4;
  return true;
}

bool decode_hdr_scanline(std::span<const uint8_t> input, size_t* position,
                         uint32_t width, std::vector<std::array<uint8_t, 4>>* row) {
  if (position == nullptr || row == nullptr) return false;
  row->resize(width);
  if (width < 8 || width > 32767 || input.size() - *position < 4 ||
      input[*position] != 2 || input[*position + 1] != 2 ||
      (input[*position + 2] & 0x80U) != 0 ||
      ((static_cast<uint32_t>(input[*position + 2]) << 8) |
       input[*position + 3]) != width) {
    uint8_t shift = 0;
    uint32_t x = 0;
    while (x < width) {
      std::array<uint8_t, 4> pixel{};
      if (!read_rgbe(input, position, &pixel)) return false;
      if (pixel[0] == 1 && pixel[1] == 1 && pixel[2] == 1) {
        if (x == 0 || shift > 24) return false;
        const uint32_t run = static_cast<uint32_t>(pixel[3]) << shift;
        if (run == 0 || run > width - x) return false;
        std::fill(row->begin() + x, row->begin() + x + run, (*row)[x - 1]);
        x += run;
        shift = static_cast<uint8_t>(shift + 8);
      } else {
        (*row)[x++] = pixel;
        shift = 0;
      }
    }
    return true;
  }

  *position += 4;
  for (size_t channel = 0; channel < 4; ++channel) {
    uint32_t x = 0;
    while (x < width) {
      if (*position >= input.size()) return false;
      const uint8_t code = input[(*position)++];
      if (code > 128) {
        const uint32_t run = code - 128U;
        if (run == 0 || run > width - x || *position >= input.size())
          return false;
        const uint8_t value = input[(*position)++];
        for (uint32_t i = 0; i < run; ++i) (*row)[x++][channel] = value;
      } else {
        const uint32_t literal = code;
        if (literal == 0 || literal > width - x ||
            literal > input.size() - *position)
          return false;
        for (uint32_t i = 0; i < literal; ++i)
          (*row)[x++][channel] = input[(*position)++];
      }
    }
  }
  return true;
}

bool load_radiance_hdr_bytes(std::span<const uint8_t> input,
                             plainroot_image* image, std::string* error) {
  size_t position = 0;
  auto line = [&](std::string_view* result) {
    if (result == nullptr || position >= input.size()) return false;
    const size_t start = position;
    while (position < input.size() && input[position] != '\n') ++position;
    size_t end = position;
    if (position < input.size()) ++position;
    if (end > start && input[end - 1] == '\r') --end;
    *result = std::string_view(
        reinterpret_cast<const char*>(input.data() + start), end - start);
    return true;
  };
  std::string_view header_line;
  if (!line(&header_line) ||
      (header_line != "#?RADIANCE" && header_line != "#?RGBE")) {
    if (error != nullptr) *error = "Radiance HDR decoding failed: invalid header";
    return false;
  }
  bool supported_format = false;
  while (line(&header_line) && !header_line.empty()) {
    if (header_line == "FORMAT=32-bit_rle_rgbe") supported_format = true;
  }
  if (!supported_format || !line(&header_line)) {
    if (error != nullptr)
      *error = "Radiance HDR decoding failed: unsupported header profile";
    return false;
  }
  std::array<std::string_view, 4> axis{};
  size_t axis_count = 0;
  size_t token_position = 0;
  while (token_position < header_line.size() && axis_count < axis.size()) {
    while (token_position < header_line.size() &&
           (header_line[token_position] == ' ' ||
            header_line[token_position] == '\t'))
      ++token_position;
    if (token_position == header_line.size()) break;
    const size_t start = token_position;
    while (token_position < header_line.size() &&
           header_line[token_position] != ' ' &&
           header_line[token_position] != '\t')
      ++token_position;
    axis[axis_count++] = header_line.substr(start, token_position - start);
  }
  if (axis_count != 4 || axis[0].size() != 2 || axis[2].size() != 2 ||
      (axis[0][0] != '+' && axis[0][0] != '-') ||
      (axis[2][0] != '+' && axis[2][0] != '-') ||
      (axis[0][1] != 'Y' && axis[0][1] != 'X') ||
      (axis[2][1] != 'Y' && axis[2][1] != 'X') ||
      axis[0][1] == axis[2][1]) {
    if (error != nullptr) *error = "Radiance HDR decoding failed: invalid resolution";
    return false;
  }
  uint32_t first_length = 0;
  uint32_t second_length = 0;
  if (!parse_u32(axis[1], &first_length) ||
      !parse_u32(axis[3], &second_length)) {
    if (error != nullptr) *error = "Radiance HDR decoding failed: invalid dimensions";
    return false;
  }
  const uint32_t width = axis[0][1] == 'X' ? first_length : second_length;
  const uint32_t height = axis[0][1] == 'Y' ? first_length : second_length;
  size_t output_size = 0;
  if (!checked_image_byte_count(width, height, "Radiance HDR", &output_size,
                                error))
    return false;

  image->rgba.resize(output_size);
  std::vector<std::array<uint8_t, 4>> scanline;
  for (uint32_t major = 0; major < first_length; ++major) {
    const uint32_t scanline_width = second_length;
    if (!decode_hdr_scanline(input, &position, scanline_width, &scanline)) {
      if (error != nullptr)
        *error = "Radiance HDR decoding failed: truncated or invalid pixel data";
      image->rgba.clear();
      return false;
    }
    for (uint32_t minor = 0; minor < second_length; ++minor) {
      const uint32_t file_x = axis[0][1] == 'X' ? major : minor;
      const uint32_t file_y = axis[0][1] == 'Y' ? major : minor;
      const bool reverse_x = axis[0][1] == 'X' ? axis[0][0] == '-' :
                             axis[2][1] == 'X' ? axis[2][0] == '-' : false;
      const bool reverse_y = axis[0][1] == 'Y' ? axis[0][0] == '+' :
                             axis[2][1] == 'Y' ? axis[2][0] == '+' : false;
      const uint32_t x = reverse_x ? width - 1U - file_x : file_x;
      const uint32_t y = reverse_y ? height - 1U - file_y : file_y;
      const auto& rgbe = scanline[minor];
      uint8_t red = 0;
      uint8_t green = 0;
      uint8_t blue = 0;
      if (rgbe[3] != 0) {
        const float scale = std::ldexp(1.0F, static_cast<int>(rgbe[3]) - 136);
        red = linear_to_srgb((static_cast<float>(rgbe[0]) + 0.5F) * scale);
        green = linear_to_srgb((static_cast<float>(rgbe[1]) + 0.5F) * scale);
        blue = linear_to_srgb((static_cast<float>(rgbe[2]) + 0.5F) * scale);
      }
      const size_t offset = (static_cast<size_t>(y) * width + x) * 4U;
      image->rgba[offset] = red;
      image->rgba[offset + 1] = green;
      image->rgba[offset + 2] = blue;
      image->rgba[offset + 3] = 255;
    }
  }
  image->width = width;
  image->height = height;
  return true;
}

template <typename Decoder>
bool load_encoded_with(plainroot_core_stream_reader* reader,
                       plainroot_image* image, std::string* error,
                       std::string_view label, Decoder&& decode) {
  std::vector<uint8_t> encoded;
  if (!read_encoded_input(reader, &encoded, label, error)) return false;
  if (encoded.empty()) {
    if (error != nullptr) *error = std::string(label) + " decoding failed: empty input";
    return false;
  }
  return decode(std::span<const uint8_t>(encoded), image, error);
}

}  // namespace

bool load_tga(plainroot_core_stream_reader* reader, plainroot_image* image,
              std::string* error) {
  return load_encoded_with(reader, image, error, "TGA", load_tga_bytes);
}

bool load_netpbm(plainroot_core_stream_reader* reader, plainroot_image* image,
                 std::string* error) {
  return load_encoded_with(reader, image, error, "Netpbm", load_netpbm_bytes);
}

bool load_radiance_hdr(plainroot_core_stream_reader* reader,
                       plainroot_image* image, std::string* error) {
  return load_encoded_with(reader, image, error, "Radiance HDR",
                           load_radiance_hdr_bytes);
}

}  // namespace plainroot::image::internal
