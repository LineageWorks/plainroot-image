#include "internal.hpp"

#include <plainroot/core/stream.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace plainroot::image::internal {

namespace {

constexpr uint64_t kMaxIconContainerBytes = 64ULL * 1024ULL * 1024ULL;
constexpr uint32_t kMaxIconFrames = 256;
constexpr uint32_t kMaxIcnsChunks = 4096;

struct Frame {
  size_t offset = 0;
  size_t size = 0;
  uint32_t width = 0;
  uint32_t height = 0;
  uint16_t bit_depth = 0;
  bool png = false;
};

uint16_t le16(const uint8_t* bytes) {
  return static_cast<uint16_t>(bytes[0]) |
         (static_cast<uint16_t>(bytes[1]) << 8);
}

uint32_t le32(const uint8_t* bytes) {
  return static_cast<uint32_t>(bytes[0]) |
         (static_cast<uint32_t>(bytes[1]) << 8) |
         (static_cast<uint32_t>(bytes[2]) << 16) |
         (static_cast<uint32_t>(bytes[3]) << 24);
}

int32_t lei32(const uint8_t* bytes) {
  return static_cast<int32_t>(le32(bytes));
}

uint32_t be32(const uint8_t* bytes) {
  return (static_cast<uint32_t>(bytes[0]) << 24) |
         (static_cast<uint32_t>(bytes[1]) << 16) |
         (static_cast<uint32_t>(bytes[2]) << 8) |
         static_cast<uint32_t>(bytes[3]);
}

bool range_fits(size_t offset, size_t length, size_t total) {
  return offset <= total && length <= total - offset;
}

bool read_container(plainroot_core_stream_reader* reader,
                    std::vector<uint8_t>* data, std::string* error) {
  if (reader == nullptr || data == nullptr) {
    if (error != nullptr) *error = "icon container input or output is null";
    return false;
  }

  plainroot_core_stream_info_v1 info{};
  info.struct_size = sizeof(info);
  uint64_t start = 0;
  if (plainroot_core_stream_reader_get_info_v1(reader, &info, nullptr) !=
          PLAINROOT_CORE_STREAM_OK ||
      (info.capabilities & PLAINROOT_CORE_STREAM_CAPABILITY_SIZE_KNOWN) == 0 ||
      plainroot_core_stream_reader_tell_v1(reader, &start, nullptr) !=
          PLAINROOT_CORE_STREAM_OK ||
      info.size_bytes < start) {
    if (error != nullptr)
      *error = "icon container decoding requires a reader with a known size";
    return false;
  }
  const uint64_t length = info.size_bytes - start;
  if (length == 0) {
    if (error != nullptr) *error = "icon container is empty";
    return false;
  }
  if (length > kMaxIconContainerBytes ||
      length > std::numeric_limits<size_t>::max()) {
    if (error != nullptr) *error = "icon container is too large";
    return false;
  }

  data->resize(static_cast<size_t>(length));
  size_t total = 0;
  while (total < data->size()) {
    size_t count = 0;
    const auto result = plainroot_core_stream_reader_read_v1(
        reader, data->data() + total, data->size() - total, &count, nullptr);
    if (result != PLAINROOT_CORE_STREAM_OK || count == 0 ||
        count > data->size() - total) {
      if (error != nullptr)
        *error = "unable to read complete icon container";
      return false;
    }
    total += count;
  }
  return true;
}

bool png_frame_dimensions(std::span<const uint8_t> bytes, uint32_t* width,
                          uint32_t* height, std::string* error) {
  constexpr std::array<uint8_t, 8> signature{
      0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
  if (bytes.size() < 24 ||
      !std::equal(signature.begin(), signature.end(), bytes.begin()) ||
      be32(bytes.data() + 8) != 13 ||
      std::memcmp(bytes.data() + 12, "IHDR", 4) != 0) {
    if (error != nullptr) *error = "icon PNG frame has an invalid header";
    return false;
  }
  *width = be32(bytes.data() + 16);
  *height = be32(bytes.data() + 20);
  size_t ignored_bytes = 0;
  return checked_image_byte_count(*width, *height, "icon frame",
                                  &ignored_bytes, error);
}

bool ico_frame_dimensions(std::span<const uint8_t> bytes,
                          uint32_t directory_width,
                          uint32_t directory_height, Frame* frame,
                          std::string* error) {
  if (frame == nullptr || bytes.size() < 40) {
    if (error != nullptr) *error = "ICO DIB frame is truncated";
    return false;
  }
  const uint32_t header_size = le32(bytes.data());
  if ((header_size != 40 && header_size != 52 && header_size != 56 &&
       header_size != 108 && header_size != 124) ||
      header_size > bytes.size()) {
    if (error != nullptr) *error = "ICO DIB frame uses an unsupported header";
    return false;
  }
  const int32_t signed_width = lei32(bytes.data() + 4);
  const int32_t signed_height = lei32(bytes.data() + 8);
  const uint16_t planes = le16(bytes.data() + 12);
  const uint16_t bit_depth = le16(bytes.data() + 14);
  const uint32_t compression = le32(bytes.data() + 16);
  if (signed_width <= 0 || signed_height <= 0 || signed_height % 2 != 0 ||
      planes != 1 || compression != 0) {
    if (error != nullptr)
      *error = "ICO DIB frame has invalid dimensions or compression";
    return false;
  }
  const uint32_t width = static_cast<uint32_t>(signed_width);
  const uint32_t height = static_cast<uint32_t>(signed_height / 2);
  if (width != directory_width || height != directory_height ||
      (bit_depth != 1 && bit_depth != 4 && bit_depth != 8 &&
       bit_depth != 16 && bit_depth != 24 && bit_depth != 32)) {
    if (error != nullptr)
      *error = "ICO DIB frame disagrees with its directory entry";
    return false;
  }
  size_t ignored_bytes = 0;
  if (!checked_image_byte_count(width, height, "ICO", &ignored_bytes, error))
    return false;
  frame->width = width;
  frame->height = height;
  frame->bit_depth = bit_depth;
  frame->png = false;
  return true;
}

bool parse_ico(const std::vector<uint8_t>& data, std::vector<Frame>* frames,
               std::string* error) {
  if (data.size() < 6 || le16(data.data()) != 0 ||
      le16(data.data() + 2) != 1) {
    if (error != nullptr) *error = "ICO header is invalid";
    return false;
  }
  const uint32_t count = le16(data.data() + 4);
  if (count == 0 || count > kMaxIconFrames) {
    if (error != nullptr) *error = "ICO has an invalid frame count";
    return false;
  }
  const size_t directory_size = 6U + static_cast<size_t>(count) * 16U;
  if (directory_size > data.size()) {
    if (error != nullptr) *error = "ICO directory is truncated";
    return false;
  }

  frames->clear();
  frames->reserve(count);
  for (uint32_t index = 0; index < count; ++index) {
    const uint8_t* entry = data.data() + 6U + static_cast<size_t>(index) * 16U;
    if (entry[3] != 0) {
      if (error != nullptr) *error = "ICO directory entry is malformed";
      return false;
    }
    const uint32_t directory_width = entry[0] == 0 ? 256 : entry[0];
    const uint32_t directory_height = entry[1] == 0 ? 256 : entry[1];
    const uint32_t frame_size = le32(entry + 8);
    const uint32_t frame_offset = le32(entry + 12);
    if (frame_size == 0 || frame_offset < directory_size ||
        !range_fits(frame_offset, frame_size, data.size())) {
      if (error != nullptr) *error = "ICO frame range is invalid";
      return false;
    }

    Frame frame{};
    frame.offset = frame_offset;
    frame.size = frame_size;
    const std::span<const uint8_t> payload(data.data() + frame_offset,
                                           frame_size);
    constexpr std::array<uint8_t, 8> png_signature{
        0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    if (payload.size() >= png_signature.size() &&
        std::equal(png_signature.begin(), png_signature.end(),
                   payload.begin())) {
      frame.png = true;
      if (!png_frame_dimensions(payload, &frame.width, &frame.height, error))
        return false;
      if (frame.width != directory_width ||
          frame.height != directory_height) {
        if (error != nullptr)
          *error = "ICO PNG frame disagrees with its directory entry";
        return false;
      }
      frame.bit_depth = le16(entry + 6);
    } else if (!ico_frame_dimensions(payload, directory_width,
                                     directory_height, &frame, error)) {
      return false;
    }
    frames->push_back(frame);
  }
  return true;
}

bool is_png_icns_chunk(const uint8_t* type) {
  static constexpr std::array<std::array<char, 4>, 7> supported{{
      {'i', 'c', 'p', '4'}, {'i', 'c', 'p', '5'}, {'i', 'c', 'p', '6'},
      {'i', 'c', '0', '7'}, {'i', 'c', '0', '8'}, {'i', 'c', '0', '9'},
      {'i', 'c', '1', '0'},
  }};
  return std::any_of(supported.begin(), supported.end(), [type](const auto& id) {
    return std::memcmp(type, id.data(), id.size()) == 0;
  });
}

bool parse_icns(const std::vector<uint8_t>& data, std::vector<Frame>* frames,
                std::string* error) {
  if (data.size() < 8 || std::memcmp(data.data(), "icns", 4) != 0 ||
      be32(data.data() + 4) != data.size()) {
    if (error != nullptr) *error = "ICNS header or declared size is invalid";
    return false;
  }
  frames->clear();
  size_t offset = 8;
  uint32_t chunks = 0;
  while (offset < data.size()) {
    if (++chunks > kMaxIcnsChunks) {
      if (error != nullptr) *error = "ICNS has too many chunks";
      return false;
    }
    if (!range_fits(offset, 8, data.size())) {
      if (error != nullptr) *error = "ICNS chunk header is truncated";
      return false;
    }
    const uint8_t* chunk = data.data() + offset;
    const uint32_t chunk_size = be32(chunk + 4);
    if (chunk_size < 8 || !range_fits(offset, chunk_size, data.size())) {
      if (error != nullptr) *error = "ICNS chunk range is invalid";
      return false;
    }
    const size_t payload_offset = offset + 8;
    const size_t payload_size = chunk_size - 8U;
    if (is_png_icns_chunk(chunk)) {
      Frame frame{};
      frame.offset = payload_offset;
      frame.size = payload_size;
      frame.png = true;
      frame.bit_depth = 32;
      if (!png_frame_dimensions(
              std::span<const uint8_t>(data.data() + payload_offset,
                                       payload_size),
              &frame.width, &frame.height, error))
        return false;
      frames->push_back(frame);
    }
    offset += chunk_size;
  }
  if (frames->empty()) {
    if (error != nullptr)
      *error = "ICNS has no supported PNG-backed icon representations";
    return false;
  }
  return true;
}

const Frame* select_frame(const std::vector<Frame>& frames,
                          uint32_t target_width_px,
                          uint32_t target_height_px) {
  if (frames.empty()) return nullptr;
  if (target_width_px == 0 || target_height_px == 0) {
    return &*std::max_element(frames.begin(), frames.end(),
                              [](const Frame& left, const Frame& right) {
      const uint64_t left_area =
          static_cast<uint64_t>(left.width) * left.height;
      const uint64_t right_area =
          static_cast<uint64_t>(right.width) * right.height;
      if (left_area != right_area) return left_area < right_area;
      return left.bit_depth < right.bit_depth;
    });
  }

  auto score = [target_width_px, target_height_px](const Frame& frame) {
    const bool covers = frame.width >= target_width_px &&
                        frame.height >= target_height_px;
    const double width_ratio =
        static_cast<double>(frame.width) / target_width_px;
    const double height_ratio =
        static_cast<double>(frame.height) / target_height_px;
    const double scale = covers ? std::max(width_ratio, height_ratio)
                                : std::min(width_ratio, height_ratio);
    return std::pair<bool, double>{covers, scale};
  };
  const Frame* best = &frames.front();
  for (const Frame& candidate : frames) {
    const auto [candidate_covers, candidate_ratio] = score(candidate);
    const auto [best_covers, best_ratio] = score(*best);
    const bool better =
        (candidate_covers != best_covers && candidate_covers) ||
        (candidate_covers == best_covers &&
         (candidate_covers ? candidate_ratio < best_ratio
                           : candidate_ratio > best_ratio)) ||
        (candidate_covers == best_covers && candidate_ratio == best_ratio &&
         candidate.bit_depth > best->bit_depth);
    if (better) best = &candidate;
  }
  return best;
}

bool decode_png_frame(std::span<const uint8_t> bytes, plainroot_image* image,
                      std::string* error) {
  plainroot::core::stream::Reader reader;
  const auto source = std::span<const std::byte>(
      reinterpret_cast<const std::byte*>(bytes.data()), bytes.size());
  if (plainroot::core::stream::Reader::open_memory(source, reader) !=
      PLAINROOT_CORE_STREAM_OK) {
    if (error != nullptr) *error = "unable to initialize icon PNG decoder";
    return false;
  }
  return load_png(reader.c_handle(), image, error);
}

uint8_t palette_channel(const uint8_t* entry, size_t channel) {
  return entry[channel];
}

bool decode_ico_dib(std::span<const uint8_t> bytes, uint32_t expected_width,
                    uint32_t expected_height, plainroot_image* image,
                    std::string* error) {
  Frame frame{};
  if (!ico_frame_dimensions(bytes, expected_width, expected_height, &frame,
                            error))
    return false;
  const uint32_t header_size = le32(bytes.data());
  const uint16_t bit_depth = le16(bytes.data() + 14);
  const uint32_t colors_used = le32(bytes.data() + 32);
  const uint32_t palette_limit = bit_depth <= 8 ? (1U << bit_depth) : 0;
  const uint32_t palette_count =
      bit_depth <= 8 ? (colors_used == 0 ? palette_limit : colors_used) : 0;
  if (palette_count > palette_limit) {
    if (error != nullptr) *error = "ICO DIB palette is invalid";
    return false;
  }
  const uint64_t palette_bytes = static_cast<uint64_t>(palette_count) * 4U;
  const uint64_t palette_start = header_size;
  const uint64_t xor_start = palette_start + palette_bytes;
  const uint64_t row_bits = static_cast<uint64_t>(frame.width) * bit_depth;
  const uint64_t xor_stride = ((row_bits + 31U) / 32U) * 4U;
  const uint64_t xor_bytes = xor_stride * frame.height;
  const uint64_t mask_stride =
      ((static_cast<uint64_t>(frame.width) + 31U) / 32U) * 4U;
  const uint64_t mask_bytes = mask_stride * frame.height;
  if (xor_start > bytes.size() || xor_bytes > bytes.size() - xor_start ||
      (bit_depth <= 8 && palette_start + palette_bytes > bytes.size())) {
    if (error != nullptr) *error = "ICO DIB pixel data is truncated";
    return false;
  }
  const uint64_t mask_start = xor_start + xor_bytes;
  const bool has_mask = mask_start <= bytes.size() &&
                        mask_bytes <= bytes.size() - mask_start;
  if (!has_mask && bit_depth != 32) {
    if (error != nullptr) *error = "ICO DIB transparency mask is truncated";
    return false;
  }
  if (!has_mask && mask_start != bytes.size()) {
    if (error != nullptr) *error = "ICO DIB transparency mask is truncated";
    return false;
  }

  size_t output_bytes = 0;
  if (!checked_image_byte_count(frame.width, frame.height, "ICO",
                                &output_bytes, error))
    return false;
  std::vector<uint8_t> rgba(output_bytes);
  bool has_alpha = false;
  if (bit_depth == 32) {
    for (uint32_t y = 0; y < frame.height && !has_alpha; ++y) {
      const uint8_t* row = bytes.data() + xor_start + y * xor_stride;
      for (uint32_t x = 0; x < frame.width; ++x) {
        if (row[static_cast<size_t>(x) * 4U + 3U] != 0) {
          has_alpha = true;
          break;
        }
      }
    }
  }

  for (uint32_t y = 0; y < frame.height; ++y) {
    const uint32_t source_y = frame.height - 1U - y;
    const uint8_t* row = bytes.data() + xor_start + source_y * xor_stride;
    const uint8_t* mask = has_mask
                              ? bytes.data() + mask_start + source_y * mask_stride
                              : nullptr;
    for (uint32_t x = 0; x < frame.width; ++x) {
      uint8_t red = 0;
      uint8_t green = 0;
      uint8_t blue = 0;
      uint8_t alpha = 255;
      if (bit_depth <= 8) {
        uint32_t index = 0;
        if (bit_depth == 1)
          index = (row[x / 8U] >> (7U - (x % 8U))) & 1U;
        else if (bit_depth == 4)
          index = (x % 2U == 0) ? row[x / 2U] >> 4U
                                : row[x / 2U] & 0x0fU;
        else
          index = row[x];
        if (index >= palette_count) {
          if (error != nullptr) *error = "ICO DIB pixel uses an invalid palette index";
          return false;
        }
        const uint8_t* color = bytes.data() + palette_start + index * 4U;
        blue = palette_channel(color, 0);
        green = palette_channel(color, 1);
        red = palette_channel(color, 2);
      } else if (bit_depth == 16) {
        const uint16_t pixel = le16(row + static_cast<size_t>(x) * 2U);
        red = static_cast<uint8_t>((((pixel >> 10U) & 31U) * 255U + 15U) /
                                   31U);
        green = static_cast<uint8_t>((((pixel >> 5U) & 31U) * 255U + 15U) /
                                     31U);
        blue = static_cast<uint8_t>(((pixel & 31U) * 255U + 15U) / 31U);
      } else if (bit_depth == 24) {
        const uint8_t* pixel = row + static_cast<size_t>(x) * 3U;
        blue = pixel[0];
        green = pixel[1];
        red = pixel[2];
      } else {
        const uint8_t* pixel = row + static_cast<size_t>(x) * 4U;
        blue = pixel[0];
        green = pixel[1];
        red = pixel[2];
        alpha = has_alpha ? pixel[3] : 255;
      }
      if (mask != nullptr && (mask[x / 8U] & (0x80U >> (x % 8U))) != 0)
        alpha = 0;
      const size_t destination =
          (static_cast<size_t>(y) * frame.width + x) * 4U;
      rgba[destination] = red;
      rgba[destination + 1U] = green;
      rgba[destination + 2U] = blue;
      rgba[destination + 3U] = alpha;
    }
  }

  image->width = frame.width;
  image->height = frame.height;
  image->rgba = std::move(rgba);
  return true;
}

}  // namespace

bool load_icon_container(plainroot_core_stream_reader* reader,
                         plainroot_image_format_v1 format,
                         plainroot_image* image, uint32_t target_width_px,
                         uint32_t target_height_px, std::string* error) {
  std::vector<uint8_t> data;
  if (!read_container(reader, &data, error)) return false;
  std::vector<Frame> frames;
  if (format == PLAINROOT_IMAGE_FORMAT_ICO) {
    if (!parse_ico(data, &frames, error)) return false;
  } else if (format == PLAINROOT_IMAGE_FORMAT_ICNS) {
    if (!parse_icns(data, &frames, error)) return false;
  } else {
    if (error != nullptr) *error = "unsupported icon container format";
    return false;
  }

  const Frame* selected =
      select_frame(frames, target_width_px, target_height_px);
  if (selected == nullptr) {
    if (error != nullptr) *error = "icon container has no usable image frame";
    return false;
  }
  const std::span<const uint8_t> payload(data.data() + selected->offset,
                                         selected->size);
  if (selected->png)
    return decode_png_frame(payload, image, error);
  return decode_ico_dib(payload, selected->width, selected->height, image,
                        error);
}

}  // namespace plainroot::image::internal
