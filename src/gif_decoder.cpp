#include "internal.hpp"

#include <gif_lib.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace plainroot::image::internal {

namespace {

struct GifSource {
  plainroot_core_stream_reader* reader = nullptr;
  plainroot_core_stream_result_v1 result = PLAINROOT_CORE_STREAM_OK;
  int32_t native_error = 0;
};

struct GifHandle {
  GifFileType* file = nullptr;

  ~GifHandle() {
    if (file != nullptr) {
      int error = 0;
      DGifCloseFile(file, &error);
    }
  }
};

int read_data(GifFileType* gif, GifByteType* destination, int capacity) {
  if (gif == nullptr || destination == nullptr || capacity <= 0) return 0;
  auto* source = static_cast<GifSource*>(gif->UserData);
  if (source == nullptr || source->reader == nullptr) return 0;

  size_t total = 0;
  while (total < static_cast<size_t>(capacity)) {
    size_t count = 0;
    source->result = plainroot_core_stream_reader_read_v1(
        source->reader, destination + total,
        static_cast<size_t>(capacity) - total, &count, &source->native_error);
    if (source->result != PLAINROOT_CORE_STREAM_OK) break;
    if (count == 0 || count > static_cast<size_t>(capacity) - total) {
      source->result = PLAINROOT_CORE_STREAM_IO_ERROR;
      break;
    }
    total += count;
  }
  return static_cast<int>(total);
}

void set_decode_error(const GifSource& source, int gif_error,
                      std::string* error) {
  if (error == nullptr) return;
  if (source.result == PLAINROOT_CORE_STREAM_END_OF_STREAM) {
    *error = "GIF decoding failed: unexpected end of stream";
    return;
  }
  if (source.result != PLAINROOT_CORE_STREAM_OK) {
    *error = "unable to read image stream";
    return;
  }
  const char* detail = GifErrorString(gif_error);
  *error = std::string("GIF decoding failed: ") +
           (detail != nullptr ? detail : "invalid input");
}

bool decode_row(GifFileType* gif, const ColorMapObject* color_map,
                uint32_t frame_left, uint32_t frame_top, uint32_t frame_width,
                uint32_t row_index, bool has_transparency,
                uint8_t transparent_index, std::vector<GifPixelType>* row,
                plainroot_image* image, std::string* error,
                const GifSource& source) {
  if (DGifGetLine(gif, row->data(), static_cast<int>(frame_width)) !=
      GIF_OK) {
    set_decode_error(source, gif->Error, error);
    return false;
  }

  const uint32_t destination_y = frame_top + row_index;
  uint8_t* output = image->rgba.data() +
      static_cast<size_t>(destination_y) * image->width * 4;
  for (uint32_t x = 0; x < frame_width; ++x) {
    const GifPixelType index = (*row)[x];
    if (has_transparency && index == transparent_index) continue;
    if (index >= color_map->ColorCount) {
      if (error != nullptr) *error = "GIF palette index is out of range";
      return false;
    }
    const GifColorType& color = color_map->Colors[index];
    const size_t pixel = static_cast<size_t>(frame_left + x) * 4;
    output[pixel + 0] = color.Red;
    output[pixel + 1] = color.Green;
    output[pixel + 2] = color.Blue;
    output[pixel + 3] = 0xff;
  }
  return true;
}

}  // namespace

bool load_gif(plainroot_core_stream_reader* reader, plainroot_image* image,
              std::string* error) {
  if (reader == nullptr || image == nullptr) {
    if (error != nullptr) *error = "image input or output is null";
    return false;
  }

  GifSource source;
  source.reader = reader;
  int gif_error = 0;
  auto gif = std::make_unique<GifHandle>();
  gif->file = DGifOpen(&source, read_data, &gif_error);
  if (gif->file == nullptr) {
    set_decode_error(source, gif_error, error);
    return false;
  }

  size_t image_bytes = 0;
  if (!checked_image_byte_count(static_cast<uint32_t>(gif->file->SWidth),
                                static_cast<uint32_t>(gif->file->SHeight),
                                "GIF", &image_bytes, error))
    return false;

  bool has_transparency = false;
  uint8_t transparent_index = 0;
  GifRecordType record_type = UNDEFINED_RECORD_TYPE;
  for (;;) {
    if (DGifGetRecordType(gif->file, &record_type) == GIF_ERROR) {
      set_decode_error(source, gif->file->Error, error);
      return false;
    }
    if (record_type == IMAGE_DESC_RECORD_TYPE) break;
    if (record_type == TERMINATE_RECORD_TYPE) {
      if (error != nullptr) *error = "GIF contains no image frame";
      return false;
    }
    if (record_type != EXTENSION_RECORD_TYPE) {
      if (error != nullptr) *error = "GIF contains an invalid record";
      return false;
    }

    int extension_code = 0;
    GifByteType* extension = nullptr;
    if (DGifGetExtension(gif->file, &extension_code, &extension) ==
        GIF_ERROR) {
      set_decode_error(source, gif->file->Error, error);
      return false;
    }
    if (extension_code == GRAPHICS_EXT_FUNC_CODE && extension == nullptr) {
      if (error != nullptr)
        *error = "GIF graphics control extension is empty";
      return false;
    }
    while (extension != nullptr) {
      if (extension_code == GRAPHICS_EXT_FUNC_CODE) {
        if (extension[0] != 4) {
          if (error != nullptr)
            *error = "GIF graphics control extension has an invalid size";
          return false;
        }
        has_transparency = (extension[1] & 0x01) != 0;
        transparent_index = extension[4];
      }
      if (DGifGetExtensionNext(gif->file, &extension) == GIF_ERROR) {
        set_decode_error(source, gif->file->Error, error);
        return false;
      }
    }
  }

  if (DGifGetImageHeader(gif->file) == GIF_ERROR) {
    set_decode_error(source, gif->file->Error, error);
    return false;
  }

  const GifImageDesc& frame = gif->file->Image;
  const uint32_t frame_left = static_cast<uint32_t>(frame.Left);
  const uint32_t frame_top = static_cast<uint32_t>(frame.Top);
  const uint32_t frame_width = static_cast<uint32_t>(frame.Width);
  const uint32_t frame_height = static_cast<uint32_t>(frame.Height);
  if (frame_width == 0 || frame_height == 0 ||
      static_cast<uint64_t>(frame_left) + frame_width >
          static_cast<uint32_t>(gif->file->SWidth) ||
      static_cast<uint64_t>(frame_top) + frame_height >
          static_cast<uint32_t>(gif->file->SHeight)) {
    if (error != nullptr) *error = "GIF frame dimensions are invalid";
    return false;
  }

  const ColorMapObject* color_map = frame.ColorMap != nullptr
                                        ? frame.ColorMap
                                        : gif->file->SColorMap;
  if (color_map == nullptr || color_map->Colors == nullptr ||
      color_map->ColorCount <= 0) {
    if (error != nullptr) *error = "GIF frame has no color map";
    return false;
  }
  if (has_transparency && transparent_index >= color_map->ColorCount) {
    if (error != nullptr)
      *error = "GIF transparent palette index is out of range";
    return false;
  }

  image->width = static_cast<uint32_t>(gif->file->SWidth);
  image->height = static_cast<uint32_t>(gif->file->SHeight);
  image->rgba.assign(image_bytes, 0);
  const auto *global = gif->file->SColorMap;
  if (!has_transparency && (frame_width != image->width || frame_height != image->height) &&
      global && gif->file->SBackGroundColor >= 0 &&
      gif->file->SBackGroundColor < global->ColorCount) {
    const auto &background = global->Colors[gif->file->SBackGroundColor];
    for (size_t offset = 0; offset < image_bytes; offset += 4) {
      image->rgba[offset] = background.Red;
      image->rgba[offset + 1] = background.Green;
      image->rgba[offset + 2] = background.Blue;
      image->rgba[offset + 3] = 255;
    }
  }
  std::vector<GifPixelType> row(frame_width);
  if (!frame.Interlace) {
    for (uint32_t y = 0; y < frame_height; ++y) {
      if (!decode_row(gif->file, color_map, frame_left, frame_top, frame_width,
                      y, has_transparency, transparent_index, &row, image,
                      error, source))
        return false;
    }
  } else {
    constexpr std::array<uint32_t, 4> starts = {0, 4, 2, 1};
    constexpr std::array<uint32_t, 4> steps = {8, 8, 4, 2};
    for (size_t pass = 0; pass < starts.size(); ++pass) {
      for (uint32_t y = starts[pass]; y < frame_height; y += steps[pass]) {
        if (!decode_row(gif->file, color_map, frame_left, frame_top,
                        frame_width, y, has_transparency, transparent_index,
                        &row, image, error, source))
          return false;
      }
    }
  }
  return true;
}

}  // namespace plainroot::image::internal
