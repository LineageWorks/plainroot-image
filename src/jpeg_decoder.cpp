#include "internal.hpp"

#include <jerror.h>
#include <jpeglib.h>

#include <array>
#include <csetjmp>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>

namespace plainroot::image::internal {

namespace {

struct JpegErrorManager {
  jpeg_error_mgr public_error{};
  std::jmp_buf jump;
  char message[JMSG_LENGTH_MAX]{};
};

struct JpegSource {
  jpeg_source_mgr manager{};
  plainroot_core_stream_reader* reader = nullptr;
  std::array<JOCTET, 16384> buffer{};
  plainroot_core_stream_result_v1 result = PLAINROOT_CORE_STREAM_OK;
  int32_t native_error = 0;
  bool started = false;
  bool truncated = false;
};

struct JpegContext {
  jpeg_decompress_struct decoder{};
  JpegErrorManager error{};
  JpegSource source{};
  bool created = false;

  ~JpegContext() {
    if (created) jpeg_destroy_decompress(&decoder);
  }
};

void error_exit(j_common_ptr common) {
  auto* error = reinterpret_cast<JpegErrorManager*>(common->err);
  (*common->err->format_message)(common, error->message);
  longjmp(error->jump, 1);
}

JpegSource* source_for(j_decompress_ptr decoder) {
  return static_cast<JpegSource*>(decoder->client_data);
}

void init_source(j_decompress_ptr decoder) {
  auto* source = source_for(decoder);
  source->result = PLAINROOT_CORE_STREAM_OK;
  source->native_error = 0;
  source->started = false;
  source->truncated = false;
  source->manager.bytes_in_buffer = 0;
  source->manager.next_input_byte = nullptr;
}

boolean fill_input_buffer(j_decompress_ptr decoder) {
  auto* source = source_for(decoder);
  size_t count = 0;
  source->result = plainroot_core_stream_reader_read_v1(
      source->reader, source->buffer.data(), source->buffer.size(), &count,
      &source->native_error);
  if (source->result == PLAINROOT_CORE_STREAM_OK && count != 0) {
    source->manager.next_input_byte = source->buffer.data();
    source->manager.bytes_in_buffer = count;
    source->started = true;
    return TRUE;
  }
  if (source->result == PLAINROOT_CORE_STREAM_END_OF_STREAM) {
    if (!source->started) ERREXIT(decoder, JERR_INPUT_EMPTY);
    source->truncated = true;
    WARNMS(decoder, JWRN_JPEG_EOF);
    source->buffer[0] = 0xff;
    source->buffer[1] = 0xd9;
    source->manager.next_input_byte = source->buffer.data();
    source->manager.bytes_in_buffer = 2;
    return TRUE;
  }
  if (source->result == PLAINROOT_CORE_STREAM_OK)
    source->result = PLAINROOT_CORE_STREAM_IO_ERROR;
  ERREXIT(decoder, JERR_FILE_READ);
  return FALSE;
}

void skip_input_data(j_decompress_ptr decoder, long byte_count) {
  auto* source = source_for(decoder);
  if (byte_count <= 0) return;
  size_t remaining = static_cast<size_t>(byte_count);
  while (remaining > source->manager.bytes_in_buffer) {
    remaining -= source->manager.bytes_in_buffer;
    source->manager.bytes_in_buffer = 0;
    if (!fill_input_buffer(decoder)) return;
  }
  source->manager.next_input_byte += remaining;
  source->manager.bytes_in_buffer -= remaining;
}

void term_source(j_decompress_ptr) {}

void set_stream_error(const JpegSource& source, std::string* error) {
  if (error == nullptr) return;
  if (source.result == PLAINROOT_CORE_STREAM_END_OF_STREAM)
    *error = "JPEG decoding failed: unexpected end of stream";
  else
    *error = "unable to read image stream";
}

uint16_t read_u16(const JOCTET* data, bool little_endian) {
  return little_endian
             ? static_cast<uint16_t>(data[0] | (data[1] << 8U))
             : static_cast<uint16_t>((data[0] << 8U) | data[1]);
}

uint32_t read_u32(const JOCTET* data, bool little_endian) {
  if (little_endian) {
    return static_cast<uint32_t>(data[0]) |
           (static_cast<uint32_t>(data[1]) << 8U) |
           (static_cast<uint32_t>(data[2]) << 16U) |
           (static_cast<uint32_t>(data[3]) << 24U);
  }
  return (static_cast<uint32_t>(data[0]) << 24U) |
         (static_cast<uint32_t>(data[1]) << 16U) |
         (static_cast<uint32_t>(data[2]) << 8U) |
         static_cast<uint32_t>(data[3]);
}

uint8_t exif_orientation(jpeg_saved_marker_ptr marker) {
  for (; marker != nullptr; marker = marker->next) {
    if (marker->marker != JPEG_APP0 + 1 || marker->data_length < 32 ||
        std::memcmp(marker->data, "Exif\0\0", 6) != 0)
      continue;

    const JOCTET* tiff = marker->data + 6;
    const size_t tiff_size = marker->data_length - 6;
    const bool little_endian = tiff[0] == 'I' && tiff[1] == 'I';
    if ((!little_endian && !(tiff[0] == 'M' && tiff[1] == 'M')) ||
        read_u16(tiff + 2, little_endian) != 42)
      continue;

    const uint32_t offset = read_u32(tiff + 4, little_endian);
    if (offset > tiff_size || tiff_size - offset < 2)
      continue;
    const JOCTET* ifd = tiff + offset;
    const uint16_t entry_count = read_u16(ifd, little_endian);
    const size_t available_entries = (tiff_size - offset - 2) / 12;
    if (entry_count > available_entries)
      continue;
    for (uint16_t index = 0; index < entry_count; ++index) {
      const JOCTET* entry = ifd + 2 + static_cast<size_t>(index) * 12;
      if (read_u16(entry, little_endian) != 0x0112 ||
          read_u16(entry + 2, little_endian) != 3 ||
          read_u32(entry + 4, little_endian) != 1)
        continue;
      const uint16_t orientation = read_u16(entry + 8, little_endian);
      if (orientation >= 1 && orientation <= 8)
        return static_cast<uint8_t>(orientation);
    }
  }
  return 1;
}

void map_oriented_pixel(uint8_t orientation, uint32_t source_width,
                       uint32_t source_height, uint32_t x, uint32_t y,
                       uint32_t* destination_x, uint32_t* destination_y) {
  switch (orientation) {
    case 2:
      *destination_x = source_width - 1 - x;
      *destination_y = y;
      break;
    case 3:
      *destination_x = source_width - 1 - x;
      *destination_y = source_height - 1 - y;
      break;
    case 4:
      *destination_x = x;
      *destination_y = source_height - 1 - y;
      break;
    case 5:
      *destination_x = y;
      *destination_y = x;
      break;
    case 6:
      *destination_x = source_height - 1 - y;
      *destination_y = x;
      break;
    case 7:
      *destination_x = source_height - 1 - y;
      *destination_y = source_width - 1 - x;
      break;
    case 8:
      *destination_x = y;
      *destination_y = source_width - 1 - x;
      break;
    default:
      *destination_x = x;
      *destination_y = y;
      break;
  }
}

}  // namespace

bool load_jpeg(plainroot_core_stream_reader* source, plainroot_image* image,
               std::string* error) {
  if (source == nullptr || image == nullptr) {
    if (error != nullptr) *error = "image input or output is null";
    return false;
  }

  auto context = std::make_unique<JpegContext>();
  context->decoder.err = jpeg_std_error(&context->error.public_error);
  context->error.public_error.error_exit = error_exit;
  context->source.reader = source;
  context->source.manager.init_source = init_source;
  context->source.manager.fill_input_buffer = fill_input_buffer;
  context->source.manager.skip_input_data = skip_input_data;
  context->source.manager.resync_to_restart = jpeg_resync_to_restart;
  context->source.manager.term_source = term_source;

  if (setjmp(context->error.jump) != 0) {
    if (context->source.result != PLAINROOT_CORE_STREAM_OK &&
        context->source.result != PLAINROOT_CORE_STREAM_END_OF_STREAM)
      set_stream_error(context->source, error);
    else if (error != nullptr)
      *error = std::string("JPEG decoding failed: ") +
               (context->error.message[0] != '\0' ? context->error.message
                                                  : "invalid input");
    return false;
  }

  context->created = true;
  jpeg_create_decompress(&context->decoder);
  context->decoder.client_data = &context->source;
  context->decoder.src = &context->source.manager;
  jpeg_save_markers(&context->decoder, JPEG_APP0 + 1, 0xffff);
  jpeg_read_header(&context->decoder, TRUE);
  const uint8_t orientation = exif_orientation(context->decoder.marker_list);
  context->decoder.out_color_space = JCS_RGB;
  size_t image_bytes = 0;
  if (!checked_image_byte_count(context->decoder.image_width,
                                context->decoder.image_height, "JPEG",
                                &image_bytes, error))
    return false;
  jpeg_start_decompress(&context->decoder);

  const uint32_t source_width = context->decoder.output_width;
  const uint32_t source_height = context->decoder.output_height;
  const bool swaps_dimensions = orientation >= 5;
  image->width = swaps_dimensions ? source_height : source_width;
  image->height = swaps_dimensions ? source_width : source_height;
  image->rgba.resize(image_bytes);
  JSAMPARRAY row = (*context->decoder.mem->alloc_sarray)(
      reinterpret_cast<j_common_ptr>(&context->decoder), JPOOL_IMAGE,
      source_width * context->decoder.output_components, 1);
  while (context->decoder.output_scanline < context->decoder.output_height) {
    const std::uint32_t y = context->decoder.output_scanline;
    jpeg_read_scanlines(&context->decoder, row, 1);
    for (std::uint32_t x = 0; x < source_width; ++x) {
      uint32_t destination_x = 0;
      uint32_t destination_y = 0;
      map_oriented_pixel(orientation, source_width, source_height, x, y,
                         &destination_x, &destination_y);
      auto* destination = image->rgba.data() +
          (static_cast<std::size_t>(destination_y) * image->width +
           destination_x) * 4;
      destination[0] = row[0][x * context->decoder.output_components + 0];
      destination[1] = row[0][x * context->decoder.output_components + 1];
      destination[2] = row[0][x * context->decoder.output_components + 2];
      destination[3] = 0xff;
    }
  }
  jpeg_finish_decompress(&context->decoder);
  if (context->source.truncated) {
    if (error != nullptr)
      *error = "JPEG decoding failed: unexpected end of stream";
    return false;
  }
  return true;
}

}  // namespace plainroot::image::internal
