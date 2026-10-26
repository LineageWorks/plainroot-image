#include "internal.hpp"

#include <jerror.h>
#include <jpeglib.h>

#include <array>
#include <csetjmp>
#include <cstdint>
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
  jpeg_read_header(&context->decoder, TRUE);
  context->decoder.out_color_space = JCS_RGB;
  constexpr std::uint32_t max_dimension = 16384;
  constexpr std::uint64_t max_pixels = 64ULL * 1024ULL * 1024ULL;
  if (context->decoder.image_width == 0 ||
      context->decoder.image_height == 0 ||
      context->decoder.image_width > max_dimension ||
      context->decoder.image_height > max_dimension ||
      static_cast<std::uint64_t>(context->decoder.image_width) *
              context->decoder.image_height >
          max_pixels) {
    if (error != nullptr) *error = "JPEG dimensions are too large";
    return false;
  }
  jpeg_start_decompress(&context->decoder);

  image->width = context->decoder.output_width;
  image->height = context->decoder.output_height;
  image->rgba.resize(static_cast<std::size_t>(image->width) * image->height * 4);
  JSAMPARRAY row = (*context->decoder.mem->alloc_sarray)(
      reinterpret_cast<j_common_ptr>(&context->decoder), JPOOL_IMAGE,
      image->width * context->decoder.output_components, 1);
  while (context->decoder.output_scanline < context->decoder.output_height) {
    const std::uint32_t y = context->decoder.output_scanline;
    jpeg_read_scanlines(&context->decoder, row, 1);
    auto* destination = image->rgba.data() +
        static_cast<std::size_t>(y) * image->width * 4;
    for (std::uint32_t x = 0; x < image->width; ++x) {
      destination[x * 4 + 0] = row[0][x * context->decoder.output_components + 0];
      destination[x * 4 + 1] = row[0][x * context->decoder.output_components + 1];
      destination[x * 4 + 2] = row[0][x * context->decoder.output_components + 2];
      destination[x * 4 + 3] = 0xff;
    }
  }
  jpeg_finish_decompress(&context->decoder);
  return true;
}

}  // namespace plainroot::image::internal
