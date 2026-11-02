#include "test_suites.hpp"
#include "test_support.hpp"

#include <tiffio.h>

#include <array>
#include <cstring>
#include <limits>
#include <utility>

using namespace image_test;

namespace {
using namespace image_test;
struct TiffMemory {
  std::vector<uint8_t> bytes;
  uint64_t position = 0;
};

tmsize_t tiff_test_read(thandle_t, void *, tmsize_t) { return 0; }

tmsize_t tiff_test_write(thandle_t handle, void *source, tmsize_t count) {
  auto *memory = static_cast<TiffMemory *>(handle);
  if (memory == nullptr || source == nullptr || count < 0)
    return -1;
  const size_t amount = static_cast<size_t>(count);
  if (memory->position > std::numeric_limits<size_t>::max() - amount)
    return -1;
  const size_t end = static_cast<size_t>(memory->position) + amount;
  if (end > memory->bytes.size())
    memory->bytes.resize(end);
  std::memcpy(memory->bytes.data() + memory->position, source, amount);
  memory->position = end;
  return count;
}

toff_t tiff_test_seek(thandle_t handle, toff_t offset, int whence) {
  auto *memory = static_cast<TiffMemory *>(handle);
  if (memory == nullptr)
    return static_cast<toff_t>(-1);
  uint64_t base = 0;
  if (whence == SEEK_CUR)
    base = memory->position;
  else if (whence == SEEK_END)
    base = memory->bytes.size();
  else if (whence != SEEK_SET)
    return static_cast<toff_t>(-1);
  if (offset > std::numeric_limits<uint64_t>::max() - base)
    return static_cast<toff_t>(-1);
  memory->position = base + offset;
  return static_cast<toff_t>(memory->position);
}

int tiff_test_close(thandle_t) { return 0; }
toff_t tiff_test_size(thandle_t handle) {
  const auto *memory = static_cast<const TiffMemory *>(handle);
  return memory == nullptr ? 0 : static_cast<toff_t>(memory->bytes.size());
}
int tiff_test_map(thandle_t, void **, toff_t *) { return 0; }
void tiff_test_unmap(thandle_t, void *, toff_t) {}

std::vector<uint8_t> encode_tiff(const std::vector<uint8_t> &rgba,
                                 uint32_t width, uint32_t height,
                                 const char *mode = "w", bool tiled = false) {
  TiffMemory memory;
  TIFF *tiff = TIFFClientOpen("test", mode, &memory, tiff_test_read,
                              tiff_test_write, tiff_test_seek, tiff_test_close,
                              tiff_test_size, tiff_test_map, tiff_test_unmap);
  if (tiff == nullptr)
    return {};
  bool valid =
      TIFFSetField(tiff, TIFFTAG_IMAGEWIDTH, width) == 1 &&
      TIFFSetField(tiff, TIFFTAG_IMAGELENGTH, height) == 1 &&
      TIFFSetField(tiff, TIFFTAG_SAMPLESPERPIXEL, 4) == 1 &&
      TIFFSetField(tiff, TIFFTAG_BITSPERSAMPLE, 8) == 1 &&
      TIFFSetField(tiff, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT) == 1 &&
      TIFFSetField(tiff, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG) == 1 &&
      TIFFSetField(tiff, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB) == 1 &&
      TIFFSetField(tiff, TIFFTAG_COMPRESSION, COMPRESSION_NONE) == 1;
  if (tiled) {
    valid = valid && TIFFSetField(tiff, TIFFTAG_TILEWIDTH, width) == 1 &&
            TIFFSetField(tiff, TIFFTAG_TILELENGTH, height) == 1;
  } else {
    valid = valid && TIFFSetField(tiff, TIFFTAG_ROWSPERSTRIP, height) == 1;
  }
  uint16_t extra = EXTRASAMPLE_UNASSALPHA;
  valid = valid && TIFFSetField(tiff, TIFFTAG_EXTRASAMPLES, 1, &extra) == 1;
  if (tiled) {
    valid = valid && TIFFWriteTile(tiff, const_cast<uint8_t *>(rgba.data()), 0,
                                   0, 0, 0) >= 0;
  } else {
    for (uint32_t y = 0; valid && y < height; ++y) {
      auto *row = const_cast<uint8_t *>(rgba.data() +
                                        static_cast<size_t>(y) * width * 4);
      valid = TIFFWriteScanline(tiff, row, y, 0) >= 0;
    }
  }
  TIFFClose(tiff);
  return valid ? std::move(memory.bytes) : std::vector<uint8_t>{};
}

std::vector<uint8_t> encode_tiff_gray() {
  constexpr uint32_t width = 2;
  constexpr uint32_t height = 2;
  const std::array<uint8_t, width * height> pixels{32, 96, 160, 224};
  TiffMemory memory;
  TIFF *tiff = TIFFClientOpen("gray", "w", &memory, tiff_test_read,
                              tiff_test_write, tiff_test_seek, tiff_test_close,
                              tiff_test_size, tiff_test_map, tiff_test_unmap);
  if (tiff == nullptr)
    return {};
  bool valid =
      TIFFSetField(tiff, TIFFTAG_IMAGEWIDTH, width) == 1 &&
      TIFFSetField(tiff, TIFFTAG_IMAGELENGTH, height) == 1 &&
      TIFFSetField(tiff, TIFFTAG_SAMPLESPERPIXEL, 1) == 1 &&
      TIFFSetField(tiff, TIFFTAG_BITSPERSAMPLE, 8) == 1 &&
      TIFFSetField(tiff, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG) == 1 &&
      TIFFSetField(tiff, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_MINISBLACK) == 1 &&
      TIFFSetField(tiff, TIFFTAG_COMPRESSION, COMPRESSION_NONE) == 1 &&
      TIFFSetField(tiff, TIFFTAG_ROWSPERSTRIP, height) == 1;
  for (uint32_t y = 0; valid && y < height; ++y)
    valid = TIFFWriteScanline(tiff,
                              const_cast<uint8_t *>(pixels.data() + y * width),
                              y, 0) >= 0;
  TIFFClose(tiff);
  return valid ? std::move(memory.bytes) : std::vector<uint8_t>{};
}

std::vector<uint8_t> encode_tiff_palette() {
  constexpr uint32_t width = 2;
  constexpr uint32_t height = 2;
  const std::array<uint8_t, width * height> indices{0, 1, 2, 3};
  std::array<uint16_t, 256> red{};
  std::array<uint16_t, 256> green{};
  std::array<uint16_t, 256> blue{};
  red[0] = 65535;
  green[1] = 65535;
  blue[2] = 65535;
  red[3] = green[3] = blue[3] = 65535;
  TiffMemory memory;
  TIFF *tiff = TIFFClientOpen("palette", "w", &memory, tiff_test_read,
                              tiff_test_write, tiff_test_seek, tiff_test_close,
                              tiff_test_size, tiff_test_map, tiff_test_unmap);
  if (tiff == nullptr)
    return {};
  bool valid =
      TIFFSetField(tiff, TIFFTAG_IMAGEWIDTH, width) == 1 &&
      TIFFSetField(tiff, TIFFTAG_IMAGELENGTH, height) == 1 &&
      TIFFSetField(tiff, TIFFTAG_SAMPLESPERPIXEL, 1) == 1 &&
      TIFFSetField(tiff, TIFFTAG_BITSPERSAMPLE, 8) == 1 &&
      TIFFSetField(tiff, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG) == 1 &&
      TIFFSetField(tiff, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_PALETTE) == 1 &&
      TIFFSetField(tiff, TIFFTAG_COMPRESSION, COMPRESSION_NONE) == 1 &&
      TIFFSetField(tiff, TIFFTAG_ROWSPERSTRIP, height) == 1 &&
      TIFFSetField(tiff, TIFFTAG_COLORMAP, red.data(), green.data(),
                   blue.data()) == 1;
  for (uint32_t y = 0; valid && y < height; ++y)
    valid = TIFFWriteScanline(tiff,
                              const_cast<uint8_t *>(indices.data() + y * width),
                              y, 0) >= 0;
  TIFFClose(tiff);
  return valid ? std::move(memory.bytes) : std::vector<uint8_t>{};
}
} // namespace

bool test_tiff() {
  const auto tiff = encode_tiff(kSmallOpaque, 2, 2);
  const auto tiff_big_endian = encode_tiff(kSmallOpaque, 2, 2, "wb");
  constexpr uint32_t oversized_width = 16385;
  const std::vector<uint8_t> oversized_rgba(oversized_width * 4, 0xff);
  const auto oversized_tiff = encode_tiff(oversized_rgba, oversized_width, 1);
  std::vector<uint8_t> tile_rgba(16 * 16 * 4, 0xff);
  for (uint32_t y = 0; y < 16; ++y) {
    for (uint32_t x = 0; x < 16; ++x) {
      const size_t pixel = (static_cast<size_t>(y) * 16 + x) * 4;
      tile_rgba[pixel] = static_cast<uint8_t>(x * 11);
      tile_rgba[pixel + 1] = static_cast<uint8_t>(y * 13);
      tile_rgba[pixel + 2] = static_cast<uint8_t>((x + y) * 7);
    }
  }
  const auto tiff_tiled = encode_tiff(tile_rgba, 16, 16, "w", true);
  const auto tiff_gray = encode_tiff_gray();
  const auto tiff_palette = encode_tiff_palette();
  if (!check(!tiff.empty() && !tiff_big_endian.empty() && !tiff_tiled.empty() &&
                 !tiff_gray.empty() && !oversized_tiff.empty() &&
                 !tiff_palette.empty(),
             "could not construct TIFF fixtures"))
    return false;

  if (!test_reader_format(tiff, plainroot::image::Format::tiff, kSmallOpaque, 2,
                          2, true) ||
      !test_file_api(tiff, kSmallOpaque, ".tiff", 2, 2) ||
      !test_rejects_truncated(tiff, plainroot::image::Format::tiff, true) ||
      !test_reader_format(tiff_big_endian, plainroot::image::Format::tiff,
                          kSmallOpaque, 2, 2, true) ||
      !test_reader_format(tiff_tiled, plainroot::image::Format::tiff, tile_rgba,
                          16, 16, true))
    return false;

  const std::vector<uint8_t> gray_expected{
      32, 32, 32, 255, 96, 96, 96, 255, 160, 160, 160, 255, 224, 224, 224, 255,
  };
  const std::vector<uint8_t> palette_expected{
      255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255,
  };
  if (!test_reader_format(tiff_gray, plainroot::image::Format::tiff,
                          gray_expected, 2, 2, true) ||
      !test_reader_format(tiff_palette, plainroot::image::Format::tiff,
                          palette_expected, 2, 2, true))
    return false;

  auto malformed_tiff = tiff;
  malformed_tiff[4] = 0xf0;
  malformed_tiff[5] = 0xff;
  malformed_tiff[6] = 0xff;
  malformed_tiff[7] = 0xff;
  if (!test_rejects_invalid(malformed_tiff, plainroot::image::Format::tiff,
                            true))
    return false;
  if (!test_c_api_rejects(oversized_tiff, PLAINROOT_IMAGE_FORMAT_TIFF,
                          PLAINROOT_IMAGE_RESULT_TOO_LARGE, true) ||
      !test_c_api_rejects(malformed_tiff, PLAINROOT_IMAGE_FORMAT_TIFF,
                          PLAINROOT_IMAGE_RESULT_DECODE_ERROR, true))
    return false;

  plainroot::core::stream::Reader reader;
  if (!check(plainroot::core::stream::Reader::open_memory(
                 as_bytes(tiff), reader) == PLAINROOT_CORE_STREAM_OK,
             "could not create TIFF sequential-reader check"))
    return false;
  plainroot::image::Image image;
  std::string error;
  return check(!plainroot::image::Image::load_reader(
                   reader, plainroot::image::Format::tiff, &image, &error),
               "TIFF was accepted by the sequential-only reader API");
}
