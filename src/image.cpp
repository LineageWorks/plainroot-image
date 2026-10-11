#include "internal.hpp"

#include <jpeglib.h>
#include <png.h>

#include <algorithm>
#include <csetjmp>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <limits>
#include <memory>
#include <string_view>

namespace plainroot::image::internal {

namespace {

struct FileCloser {
  void operator()(FILE* file) const {
    if (file != nullptr) std::fclose(file);
  }
};

struct JpegErrorManager {
  jpeg_error_mgr public_error;
  std::jmp_buf jump;
  char message[JMSG_LENGTH_MAX]{};
};

void jpeg_error_exit(j_common_ptr common) {
  auto* error = reinterpret_cast<JpegErrorManager*>(common->err);
  (*common->err->format_message)(common, error->message);
  longjmp(error->jump, 1);
}

}  // namespace

bool load_png(const std::string& path, plainroot_image* image,
              std::string* error) {
  if (image == nullptr) {
    if (error != nullptr) *error = "image output is null";
    return false;
  }

  std::unique_ptr<FILE, FileCloser> file(std::fopen(path.c_str(), "rb"));
  if (!file) {
    if (error != nullptr) *error = "unable to open image: " + path;
    return false;
  }

  unsigned char signature[8]{};
  if (std::fread(signature, 1, sizeof(signature), file.get()) !=
          sizeof(signature) ||
      png_sig_cmp(signature, 0, sizeof(signature)) != 0) {
    if (error != nullptr) *error = "image is not a PNG file: " + path;
    return false;
  }

  png_struct* reader =
      png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
  if (!reader) {
    if (error != nullptr) *error = "unable to initialize PNG reader";
    return false;
  }
  png_info* info = png_create_info_struct(reader);
  if (!info) {
    png_destroy_read_struct(&reader, nullptr, nullptr);
    if (error != nullptr) *error = "unable to initialize PNG metadata";
    return false;
  }
  if (setjmp(png_jmpbuf(reader)) != 0) {
    png_destroy_read_struct(&reader, &info, nullptr);
    if (error != nullptr) *error = "PNG decoding failed: " + path;
    return false;
  }

  png_init_io(reader, file.get());
  png_set_sig_bytes(reader, sizeof(signature));
  png_read_info(reader, info);

  const png_uint_32 width = png_get_image_width(reader, info);
  const png_uint_32 height = png_get_image_height(reader, info);
  const int bit_depth = png_get_bit_depth(reader, info);
  const int color_type = png_get_color_type(reader, info);
  constexpr png_uint_32 max_dimension = 16384;
  constexpr std::uint64_t max_pixels = 64ULL * 1024ULL * 1024ULL;
  if (width == 0 || height == 0 || width > max_dimension ||
      height > max_dimension ||
      static_cast<std::uint64_t>(width) * height > max_pixels) {
    png_destroy_read_struct(&reader, &info, nullptr);
    if (error != nullptr) *error = "PNG dimensions are too large";
    return false;
  }

  if (bit_depth == 16) png_set_strip_16(reader);
  if (color_type == PNG_COLOR_TYPE_PALETTE)
    png_set_palette_to_rgb(reader);
  if (color_type == PNG_COLOR_TYPE_GRAY && bit_depth < 8)
    png_set_expand_gray_1_2_4_to_8(reader);
  if (png_get_valid(reader, info, PNG_INFO_tRNS) != 0)
    png_set_tRNS_to_alpha(reader);
  if (color_type == PNG_COLOR_TYPE_GRAY ||
      color_type == PNG_COLOR_TYPE_GRAY_ALPHA)
    png_set_gray_to_rgb(reader);
  if (color_type == PNG_COLOR_TYPE_RGB || color_type == PNG_COLOR_TYPE_GRAY ||
      color_type == PNG_COLOR_TYPE_PALETTE)
    png_set_filler(reader, 0xff, PNG_FILLER_AFTER);
  png_read_update_info(reader, info);

  const png_size_t row_bytes = png_get_rowbytes(reader, info);
  if (row_bytes != static_cast<png_size_t>(width) * 4) {
    png_destroy_read_struct(&reader, &info, nullptr);
    if (error != nullptr) *error = "PNG decoder produced an invalid row size";
    return false;
  }
  image->width = width;
  image->height = height;
  image->rgba.resize(static_cast<std::size_t>(width) * height * 4);
  std::vector<png_bytep> rows(height);
  for (png_uint_32 y = 0; y < height; ++y)
    rows[y] = image->rgba.data() + static_cast<std::size_t>(y) * width * 4;
  png_read_image(reader, rows.data());
  png_read_end(reader, nullptr);
  png_destroy_read_struct(&reader, &info, nullptr);
  return true;
}

bool load_jpeg(const std::string& path, plainroot_image* image,
               std::string* error) {
  if (image == nullptr) {
    if (error != nullptr) *error = "image output is null";
    return false;
  }
  FILE* file = std::fopen(path.c_str(), "rb");
  if (file == nullptr) {
    if (error != nullptr) *error = "unable to open image: " + path;
    return false;
  }

  jpeg_decompress_struct decoder{};
  JpegErrorManager jpeg_error{};
  decoder.err = jpeg_std_error(&jpeg_error.public_error);
  jpeg_error.public_error.error_exit = jpeg_error_exit;
  if (setjmp(jpeg_error.jump) != 0) {
    jpeg_destroy_decompress(&decoder);
    std::fclose(file);
    if (error != nullptr)
      *error = std::string("JPEG decoding failed: ") +
               (jpeg_error.message[0] != '\0' ? jpeg_error.message : path);
    return false;
  }

  jpeg_create_decompress(&decoder);
  jpeg_stdio_src(&decoder, file);
  jpeg_read_header(&decoder, TRUE);
  decoder.out_color_space = JCS_RGB;
  constexpr std::uint32_t max_dimension = 16384;
  constexpr std::uint64_t max_pixels = 64ULL * 1024ULL * 1024ULL;
  if (decoder.image_width == 0 || decoder.image_height == 0 ||
      decoder.image_width > max_dimension ||
      decoder.image_height > max_dimension ||
      static_cast<std::uint64_t>(decoder.image_width) * decoder.image_height >
          max_pixels) {
    if (error != nullptr) *error = "JPEG dimensions are too large";
    jpeg_destroy_decompress(&decoder);
    std::fclose(file);
    return false;
  }
  jpeg_start_decompress(&decoder);

  image->width = decoder.output_width;
  image->height = decoder.output_height;
  image->rgba.resize(static_cast<std::size_t>(image->width) * image->height * 4);
  JSAMPARRAY row = (*decoder.mem->alloc_sarray)(
      reinterpret_cast<j_common_ptr>(&decoder), JPOOL_IMAGE,
      image->width * decoder.output_components, 1);
  while (decoder.output_scanline < decoder.output_height) {
    const std::uint32_t y = decoder.output_scanline;
    jpeg_read_scanlines(&decoder, row, 1);
    auto* destination = image->rgba.data() +
        static_cast<std::size_t>(y) * image->width * 4;
    for (std::uint32_t x = 0; x < image->width; ++x) {
      destination[x * 4 + 0] = row[0][x * decoder.output_components + 0];
      destination[x * 4 + 1] = row[0][x * decoder.output_components + 1];
      destination[x * 4 + 2] = row[0][x * decoder.output_components + 2];
      destination[x * 4 + 3] = 0xff;
    }
  }
  jpeg_finish_decompress(&decoder);
  jpeg_destroy_decompress(&decoder);
  std::fclose(file);
  return true;
}

bool load_file(const std::string& path, plainroot_image* image,
               std::string* error) {
  const std::string extension =
      std::filesystem::path(path).extension().string();
  if (extension == ".png" || extension == ".PNG")
    return load_png(path, image, error);
  if (extension == ".jpg" || extension == ".JPG" || extension == ".jpeg" ||
      extension == ".JPEG")
    return load_jpeg(path, image, error);
  if (error != nullptr)
    *error = "unsupported image format (use PNG or JPEG): " + path;
  return false;
}

}  // namespace plainroot::image::internal

namespace {

void set_error(char* output, size_t size, const std::string& message) {
  if (output == nullptr || size == 0) return;
  const size_t length = std::min(size - 1, message.size());
  std::memcpy(output, message.data(), length);
  output[length] = '\0';
}

plainroot_image_result_v1 classify_error(const std::string& message) {
  if (message.starts_with("unable to open image:"))
    return PLAINROOT_IMAGE_RESULT_IO_ERROR;
  if (message.starts_with("unsupported image format"))
    return PLAINROOT_IMAGE_RESULT_UNSUPPORTED_FORMAT;
  if (message.find("dimensions are too large") != std::string::npos)
    return PLAINROOT_IMAGE_RESULT_TOO_LARGE;
  return PLAINROOT_IMAGE_RESULT_DECODE_ERROR;
}

}  // namespace

extern "C" uint32_t plainroot_image_abi_version(void) {
  return PLAINROOT_IMAGE_ABI_VERSION;
}

extern "C" plainroot_image_result_v1 plainroot_image_load_file_v1(
    const char* path, plainroot_image** output, char* error_buffer,
    size_t error_buffer_size) {
  if (output != nullptr) *output = nullptr;
  if (path == nullptr || output == nullptr || path[0] == '\0') {
    set_error(error_buffer, error_buffer_size, "a non-empty image path is required");
    return PLAINROOT_IMAGE_RESULT_INVALID_ARGUMENT;
  }
  try {
    auto image = std::make_unique<plainroot_image>();
    std::string error;
    if (!plainroot::image::internal::load_file(path, image.get(), &error)) {
      set_error(error_buffer, error_buffer_size, error);
      return classify_error(error);
    }
    *output = image.release();
    if (error_buffer != nullptr && error_buffer_size != 0)
      error_buffer[0] = '\0';
    return PLAINROOT_IMAGE_RESULT_OK;
  } catch (const std::bad_alloc&) {
    set_error(error_buffer, error_buffer_size, "out of memory while decoding image");
    return PLAINROOT_IMAGE_RESULT_OUT_OF_MEMORY;
  } catch (...) {
    set_error(error_buffer, error_buffer_size, "unexpected image decoder failure");
    return PLAINROOT_IMAGE_RESULT_INTERNAL_ERROR;
  }
}

extern "C" plainroot_image_result_v1 plainroot_image_get_data_v1(
    const plainroot_image* image, plainroot_image_data_v1* data) {
  if (image == nullptr || data == nullptr ||
      data->struct_size < sizeof(*data))
    return PLAINROOT_IMAGE_RESULT_INVALID_ARGUMENT;
  data->width = image->width;
  data->height = image->height;
  data->row_stride = static_cast<size_t>(image->width) * 4;
  data->rgba = image->rgba.data();
  data->byte_count = image->rgba.size();
  return PLAINROOT_IMAGE_RESULT_OK;
}

extern "C" void plainroot_image_destroy(plainroot_image* image) { delete image; }
