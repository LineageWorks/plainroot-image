#include "internal.hpp"

#include <png.h>

#include <csetjmp>
#include <cstdint>
#include <memory>
#include <string>

namespace plainroot::image::internal {

namespace {

struct PngReadState {
  plainroot_core_stream_reader* reader = nullptr;
  plainroot_core_stream_result_v1 result = PLAINROOT_CORE_STREAM_OK;
  int32_t native_error = 0;
};

struct PngContext {
  png_structp reader = nullptr;
  png_infop info = nullptr;

  ~PngContext() {
    if (reader != nullptr) png_destroy_read_struct(&reader, &info, nullptr);
  }
};

bool read_exact(PngReadState& state, png_bytep destination, size_t size) {
  size_t total = 0;
  while (total < size) {
    size_t count = 0;
    state.result = plainroot_core_stream_reader_read_v1(
        state.reader, destination + total, size - total, &count,
        &state.native_error);
    if (state.result != PLAINROOT_CORE_STREAM_OK || count == 0) return false;
    total += count;
  }
  return true;
}

void read_data(png_structp png, png_bytep destination, png_size_t size) {
  auto* state = static_cast<PngReadState*>(png_get_io_ptr(png));
  if (state == nullptr ||
      !read_exact(*state, destination, static_cast<size_t>(size)))
    png_error(png, "unable to read image stream");
}

void set_read_error(const PngReadState& state, std::string* error) {
  if (error == nullptr) return;
  if (state.result == PLAINROOT_CORE_STREAM_END_OF_STREAM)
    *error = "PNG decoding failed: unexpected end of stream";
  else
    *error = "unable to read image stream";
}

}  // namespace

bool load_png(plainroot_core_stream_reader* source, plainroot_image* image,
              std::string* error) {
  if (source == nullptr || image == nullptr) {
    if (error != nullptr) *error = "image input or output is null";
    return false;
  }

  auto state = std::make_unique<PngReadState>();
  state->reader = source;
  png_byte signature[8]{};
  if (!read_exact(*state, signature, sizeof(signature))) {
    set_read_error(*state, error);
    return false;
  }
  if (png_sig_cmp(signature, 0, sizeof(signature)) != 0) {
    if (error != nullptr) *error = "image is not a PNG file";
    return false;
  }

  auto context = std::make_unique<PngContext>();
  context->reader = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr,
                                            nullptr, nullptr);
  if (context->reader == nullptr) {
    if (error != nullptr) *error = "unable to initialize PNG reader";
    return false;
  }
  context->info = png_create_info_struct(context->reader);
  if (context->info == nullptr) {
    if (error != nullptr) *error = "unable to initialize PNG metadata";
    return false;
  }
  if (setjmp(png_jmpbuf(context->reader)) != 0) {
    if (state->result != PLAINROOT_CORE_STREAM_OK)
      set_read_error(*state, error);
    else if (error != nullptr)
      *error = "PNG decoding failed";
    return false;
  }

  png_set_read_fn(context->reader, state.get(), read_data);
  png_set_sig_bytes(context->reader, sizeof(signature));
  png_read_info(context->reader, context->info);

  const png_uint_32 width = png_get_image_width(context->reader, context->info);
  const png_uint_32 height = png_get_image_height(context->reader, context->info);
  const int bit_depth = png_get_bit_depth(context->reader, context->info);
  const int color_type = png_get_color_type(context->reader, context->info);
  constexpr png_uint_32 max_dimension = 16384;
  constexpr std::uint64_t max_pixels = 64ULL * 1024ULL * 1024ULL;
  if (width == 0 || height == 0 || width > max_dimension ||
      height > max_dimension ||
      static_cast<std::uint64_t>(width) * height > max_pixels) {
    if (error != nullptr) *error = "PNG dimensions are too large";
    return false;
  }

  if (bit_depth == 16) png_set_strip_16(context->reader);
  if (color_type == PNG_COLOR_TYPE_PALETTE)
    png_set_palette_to_rgb(context->reader);
  if (color_type == PNG_COLOR_TYPE_GRAY && bit_depth < 8)
    png_set_expand_gray_1_2_4_to_8(context->reader);
  if (png_get_valid(context->reader, context->info, PNG_INFO_tRNS) != 0)
    png_set_tRNS_to_alpha(context->reader);
  if (color_type == PNG_COLOR_TYPE_GRAY ||
      color_type == PNG_COLOR_TYPE_GRAY_ALPHA)
    png_set_gray_to_rgb(context->reader);
  if (color_type == PNG_COLOR_TYPE_RGB || color_type == PNG_COLOR_TYPE_GRAY ||
      color_type == PNG_COLOR_TYPE_PALETTE)
    png_set_filler(context->reader, 0xff, PNG_FILLER_AFTER);
  const int passes = png_set_interlace_handling(context->reader);
  png_read_update_info(context->reader, context->info);

  const png_size_t row_bytes = png_get_rowbytes(context->reader, context->info);
  if (row_bytes != static_cast<png_size_t>(width) * 4) {
    if (error != nullptr) *error = "PNG decoder produced an invalid row size";
    return false;
  }
  image->width = width;
  image->height = height;
  image->rgba.resize(static_cast<std::size_t>(width) * height * 4);
  for (int pass = 0; pass < passes; ++pass) {
    for (png_uint_32 y = 0; y < height; ++y) {
      png_bytep row = image->rgba.data() +
          static_cast<std::size_t>(y) * width * 4;
      png_read_row(context->reader, row, nullptr);
    }
  }
  png_read_end(context->reader, nullptr);
  return true;
}

}  // namespace plainroot::image::internal
