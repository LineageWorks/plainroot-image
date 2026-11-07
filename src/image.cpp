#include "internal.hpp"

#include <plainroot/core/stream.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

namespace plainroot::image::internal {
namespace {

uint32_t read_be32(const uint8_t* bytes) {
  return (static_cast<uint32_t>(bytes[0]) << 24U) |
         (static_cast<uint32_t>(bytes[1]) << 16U) |
         (static_cast<uint32_t>(bytes[2]) << 8U) |
         static_cast<uint32_t>(bytes[3]);
}

uint64_t read_be64(const uint8_t* bytes) {
  return (static_cast<uint64_t>(read_be32(bytes)) << 32U) |
         static_cast<uint64_t>(read_be32(bytes + 4));
}

plainroot_image_format_v1 detect_bmff_format(const uint8_t* bytes,
                                               size_t size) {
  if (bytes == nullptr || size < 16 ||
      std::memcmp(bytes + 4, "ftyp", 4) != 0)
    return {};

  uint64_t box_size = read_be32(bytes);
  size_t major_brand_offset = 8;
  size_t compatible_brands_offset = 16;
  if (box_size == 1) {
    if (size < 24) return {};
    box_size = read_be64(bytes + 8);
    major_brand_offset = 16;
    compatible_brands_offset = 24;
  } else if (box_size == 0) {
    box_size = size;
  }
  if (box_size < compatible_brands_offset) return {};

  const size_t box_end = static_cast<size_t>(
      std::min<uint64_t>(box_size, static_cast<uint64_t>(size)));
  if (box_end < compatible_brands_offset) return {};
  const auto brand_is = [bytes](size_t offset, std::string_view brand) {
    return brand.size() == 4 && std::memcmp(bytes + offset, brand.data(), 4) == 0;
  };
  bool avif = brand_is(major_brand_offset, "avif") ||
              brand_is(major_brand_offset, "avis");
  bool heif = brand_is(major_brand_offset, "mif1") ||
              brand_is(major_brand_offset, "mif2") ||
              brand_is(major_brand_offset, "heic") ||
              brand_is(major_brand_offset, "heix") ||
              brand_is(major_brand_offset, "hevc") ||
              brand_is(major_brand_offset, "hevx") ||
              brand_is(major_brand_offset, "heim") ||
              brand_is(major_brand_offset, "heis") ||
              brand_is(major_brand_offset, "heif") ||
              brand_is(major_brand_offset, "msf1");
  for (size_t offset = compatible_brands_offset;
       offset + 4 <= box_end; offset += 4) {
    avif = avif || brand_is(offset, "avif") || brand_is(offset, "avis");
    heif = heif || brand_is(offset, "mif1") || brand_is(offset, "mif2") ||
           brand_is(offset, "heic") || brand_is(offset, "heix") ||
           brand_is(offset, "hevc") || brand_is(offset, "hevx") ||
           brand_is(offset, "heim") || brand_is(offset, "heis") ||
           brand_is(offset, "heif") || brand_is(offset, "msf1");
  }
  if (avif) return PLAINROOT_IMAGE_FORMAT_AVIF;
  if (heif) return PLAINROOT_IMAGE_FORMAT_HEIF;
  return {};
}

}  // namespace

bool load_reader(plainroot_core_stream_reader* reader,
                 plainroot_image_format_v1 format, plainroot_image* image,
                 std::string* error) {
  switch (format) {
    case PLAINROOT_IMAGE_FORMAT_PNG:
      return load_png(reader, image, error);
    case PLAINROOT_IMAGE_FORMAT_JPEG:
      return load_jpeg(reader, image, error);
    case PLAINROOT_IMAGE_FORMAT_GIF:
      return load_gif(reader, image, error);
    case PLAINROOT_IMAGE_FORMAT_BMP:
      return load_bmp(reader, image, error);
    case PLAINROOT_IMAGE_FORMAT_WEBP:
      return load_webp(reader, image, error);
    case PLAINROOT_IMAGE_FORMAT_JPEG_XL:
      return load_jxl(reader, image, error);
    case PLAINROOT_IMAGE_FORMAT_AVIF:
      return load_avif(reader, image, error);
    case PLAINROOT_IMAGE_FORMAT_HEIF:
      return load_heif(reader, image, error);
    case PLAINROOT_IMAGE_FORMAT_JPEG_2000:
      return load_jpeg2000(reader, image, error);
    case PLAINROOT_IMAGE_FORMAT_TGA:
      return load_tga(reader, image, error);
    case PLAINROOT_IMAGE_FORMAT_NETPBM:
      return load_netpbm(reader, image, error);
    case PLAINROOT_IMAGE_FORMAT_RADIANCE_HDR:
      return load_radiance_hdr(reader, image, error);
    case PLAINROOT_IMAGE_FORMAT_CAMERA_RAW:
      return load_camera_raw(reader, image, error);
    case PLAINROOT_IMAGE_FORMAT_OPENEXR:
      return load_openexr(reader, image, error);
    case PLAINROOT_IMAGE_FORMAT_SVG:
      return load_svg(reader, image, 0, 0, error);
    case PLAINROOT_IMAGE_FORMAT_ICO:
    case PLAINROOT_IMAGE_FORMAT_ICNS:
      if (error != nullptr)
        *error = "icon container decoding requires a seekable reader";
      return false;
    case PLAINROOT_IMAGE_FORMAT_TIFF:
      if (error != nullptr)
        *error = "TIFF decoding requires a seekable reader";
      return false;
    default:
      if (error != nullptr)
        *error = "unsupported image format (use PNG, JPEG, GIF, BMP, WebP, "
                 "JPEG XL, TIFF, SVG, ICO, ICNS, AVIF, HEIF/HEIC, Camera RAW, "
                 "JPEG 2000, TGA, Netpbm, OpenEXR, or Radiance HDR)";
      return false;
  }
}

bool load_seekable_reader(plainroot_core_stream_reader* reader,
                          plainroot_image_format_v1 format,
                          plainroot_image* image, std::string* error,
                          uint32_t target_width_px,
                          uint32_t target_height_px) {
  plainroot_core_stream_info_v1 info{};
  info.struct_size = sizeof(info);
  if (reader == nullptr ||
      plainroot_core_stream_reader_get_info_v1(reader, &info, nullptr) !=
          PLAINROOT_CORE_STREAM_OK ||
      (info.capabilities & PLAINROOT_CORE_STREAM_CAPABILITY_SEEKABLE) == 0) {
    if (error != nullptr) *error = "image format requires a seekable reader";
    return false;
  }
  if (format == PLAINROOT_IMAGE_FORMAT_TIFF)
    return load_tiff(reader, image, error);
  if (format == PLAINROOT_IMAGE_FORMAT_ICO ||
      format == PLAINROOT_IMAGE_FORMAT_ICNS)
    return load_icon_container(reader, format, image, target_width_px,
                               target_height_px, error);
  return load_reader(reader, format, image, error);
}

bool load_file(const std::string& path, plainroot_image* image,
               uint32_t target_width_px, uint32_t target_height_px,
               std::string* error) {
  std::string extension = std::filesystem::path(path).extension().string();
  std::transform(extension.begin(), extension.end(), extension.begin(),
                 [](unsigned char ch) {
                   return static_cast<char>(std::tolower(ch));
                 });
  plainroot_image_format_v1 extension_format{};
  if (extension == ".png")
    extension_format = PLAINROOT_IMAGE_FORMAT_PNG;
  else if (extension == ".jpg" || extension == ".jpeg")
    extension_format = PLAINROOT_IMAGE_FORMAT_JPEG;
  else if (extension == ".gif")
    extension_format = PLAINROOT_IMAGE_FORMAT_GIF;
  else if (extension == ".bmp")
    extension_format = PLAINROOT_IMAGE_FORMAT_BMP;
  else if (extension == ".webp")
    extension_format = PLAINROOT_IMAGE_FORMAT_WEBP;
  else if (extension == ".jxl")
    extension_format = PLAINROOT_IMAGE_FORMAT_JPEG_XL;
  else if (extension == ".tif" || extension == ".tiff")
    extension_format = PLAINROOT_IMAGE_FORMAT_TIFF;
  else if (extension == ".svg")
    extension_format = PLAINROOT_IMAGE_FORMAT_SVG;
  else if (extension == ".ico")
    extension_format = PLAINROOT_IMAGE_FORMAT_ICO;
  else if (extension == ".icns")
    extension_format = PLAINROOT_IMAGE_FORMAT_ICNS;
  else if (extension == ".avif")
    extension_format = PLAINROOT_IMAGE_FORMAT_AVIF;
  else if (extension == ".heif" || extension == ".heic")
    extension_format = PLAINROOT_IMAGE_FORMAT_HEIF;
  else if (extension == ".3fr" || extension == ".arw" ||
           extension == ".bay" || extension == ".cap" ||
           extension == ".crw" || extension == ".cr2" ||
           extension == ".cr3" || extension == ".crn" ||
           extension == ".dcr" ||
           extension == ".dng" || extension == ".erf" ||
           extension == ".fff" || extension == ".gpr" ||
           extension == ".iiq" ||
           extension == ".k25" || extension == ".kdc" ||
           extension == ".mdc" || extension == ".mef" ||
           extension == ".mos" || extension == ".mrw" ||
           extension == ".nef" || extension == ".nrw" ||
           extension == ".orf" || extension == ".pef" ||
           extension == ".ptx" || extension == ".raf" ||
           extension == ".raw" || extension == ".rwl" ||
           extension == ".rw2" || extension == ".sr2" ||
           extension == ".srf" || extension == ".srw" ||
           extension == ".sti" || extension == ".x3f")
    extension_format = PLAINROOT_IMAGE_FORMAT_CAMERA_RAW;
  else if (extension == ".jp2" || extension == ".j2k")
    extension_format = PLAINROOT_IMAGE_FORMAT_JPEG_2000;
  else if (extension == ".tga")
    extension_format = PLAINROOT_IMAGE_FORMAT_TGA;
  else if (extension == ".pbm" || extension == ".pgm" ||
           extension == ".ppm" || extension == ".pnm")
    extension_format = PLAINROOT_IMAGE_FORMAT_NETPBM;
  else if (extension == ".exr")
    extension_format = PLAINROOT_IMAGE_FORMAT_OPENEXR;
  else if (extension == ".hdr" || extension == ".rgbe")
    extension_format = PLAINROOT_IMAGE_FORMAT_RADIANCE_HDR;

  plainroot::core::stream::Reader reader;
  const auto result =
      plainroot::core::stream::Reader::open_file(path, reader);
  if (result != PLAINROOT_CORE_STREAM_OK) {
    if (error != nullptr) *error = "unable to open image: " + path;
    return false;
  }

  uint64_t start = 0;
  if (plainroot_core_stream_reader_tell_v1(reader.c_handle(), &start,
                                            nullptr) !=
      PLAINROOT_CORE_STREAM_OK) {
    if (error != nullptr) *error = "unable to inspect image stream";
    return false;
  }
  std::array<uint8_t, 4096> signature{};
  size_t bytes_read = 0;
  while (bytes_read < signature.size()) {
    size_t count = 0;
    const auto result = plainroot_core_stream_reader_read_v1(
        reader.c_handle(), signature.data() + bytes_read,
        signature.size() - bytes_read, &count, nullptr);
    if (result == PLAINROOT_CORE_STREAM_END_OF_STREAM) break;
    if (result != PLAINROOT_CORE_STREAM_OK || count == 0) {
      if (error != nullptr) *error = "unable to inspect image stream";
      return false;
    }
    bytes_read += count;
  }
  uint64_t ignored_position = 0;
  if (plainroot_core_stream_reader_seek_v1(
          reader.c_handle(), static_cast<int64_t>(start),
          PLAINROOT_CORE_STREAM_SEEK_BEGIN, &ignored_position, nullptr) !=
      PLAINROOT_CORE_STREAM_OK) {
    if (error != nullptr) *error = "unable to inspect image stream";
    return false;
  }

  const plainroot_image_format_v1 bmff_format =
      detect_bmff_format(signature.data(), bytes_read);
  plainroot_image_format_v1 format{};
  if (bytes_read >= 8 &&
      std::memcmp(signature.data(), "\x89PNG\r\n\x1a\n", 8) == 0) {
    format = PLAINROOT_IMAGE_FORMAT_PNG;
  } else if (bytes_read >= 3 && signature[0] == 0xff &&
             signature[1] == 0xd8 && signature[2] == 0xff) {
    format = PLAINROOT_IMAGE_FORMAT_JPEG;
  } else if (bytes_read >= 6 &&
             (std::memcmp(signature.data(), "GIF87a", 6) == 0 ||
              std::memcmp(signature.data(), "GIF89a", 6) == 0)) {
    format = PLAINROOT_IMAGE_FORMAT_GIF;
  } else if (bytes_read >= 2 && std::memcmp(signature.data(), "BM", 2) == 0) {
    format = PLAINROOT_IMAGE_FORMAT_BMP;
  } else if (bytes_read >= 12 &&
             std::memcmp(signature.data(), "RIFF", 4) == 0 &&
             std::memcmp(signature.data() + 8, "WEBP", 4) == 0) {
    format = PLAINROOT_IMAGE_FORMAT_WEBP;
  } else if (bytes_read >= 2 && signature[0] == 0xff &&
             signature[1] == 0x0a) {
    format = PLAINROOT_IMAGE_FORMAT_JPEG_XL;
  } else if (bytes_read >= 12 && signature[0] == 0 &&
             signature[1] == 0 && signature[2] == 0 && signature[3] == 12 &&
             std::memcmp(signature.data() + 4, "JXL \r\n\x87\n", 8) == 0) {
    format = PLAINROOT_IMAGE_FORMAT_JPEG_XL;
  } else if (bytes_read >= 4 &&
             (std::memcmp(signature.data(), "II*\0", 4) == 0 ||
              std::memcmp(signature.data(), "MM\0*", 4) == 0 ||
              std::memcmp(signature.data(), "II+\0", 4) == 0 ||
              std::memcmp(signature.data(), "MM\0+", 4) == 0)) {
    format = extension_format == PLAINROOT_IMAGE_FORMAT_CAMERA_RAW
                 ? PLAINROOT_IMAGE_FORMAT_CAMERA_RAW
                 : PLAINROOT_IMAGE_FORMAT_TIFF;
  } else if (bytes_read >= 4 && signature[0] == 0 && signature[1] == 0 &&
             signature[2] == 1 && signature[3] == 0) {
    format = PLAINROOT_IMAGE_FORMAT_ICO;
  } else if (bytes_read >= 4 &&
             std::memcmp(signature.data(), "icns", 4) == 0) {
    format = PLAINROOT_IMAGE_FORMAT_ICNS;
  } else if (bmff_format != 0) {
    format = bmff_format;
  } else if (bytes_read >= 12 &&
             std::memcmp(signature.data(), "\0\0\0\x0cjP  \r\n\x87\n", 12) ==
                 0) {
    format = PLAINROOT_IMAGE_FORMAT_JPEG_2000;
  } else if (bytes_read >= 4 && signature[0] == 0xff &&
             signature[1] == 0x4f && signature[2] == 0xff &&
             signature[3] == 0x51) {
    format = PLAINROOT_IMAGE_FORMAT_JPEG_2000;
  } else if (bytes_read >= 4 && signature[0] == 0x76 &&
             signature[1] == 0x2f && signature[2] == 0x31 &&
             signature[3] == 0x01) {
    format = PLAINROOT_IMAGE_FORMAT_OPENEXR;
  } else if (bytes_read >= 10 &&
             (std::memcmp(signature.data(), "#?RADIANCE", 10) == 0 ||
              std::memcmp(signature.data(), "#?RGBE", 6) == 0)) {
    format = PLAINROOT_IMAGE_FORMAT_RADIANCE_HDR;
  } else if (bytes_read >= 2 && signature[0] == 'P' &&
             signature[1] >= '1' && signature[1] <= '6') {
    format = PLAINROOT_IMAGE_FORMAT_NETPBM;
  } else if (extension_format == PLAINROOT_IMAGE_FORMAT_TGA ||
             extension_format == PLAINROOT_IMAGE_FORMAT_CAMERA_RAW) {
    format = extension_format;
  } else if (extension_format == PLAINROOT_IMAGE_FORMAT_SVG ||
             (bytes_read >= 4 && signature[0] == '<')) {
    format = PLAINROOT_IMAGE_FORMAT_SVG;
  } else {
    if (error != nullptr) {
      *error = extension_format == 0
                   ? "unsupported image format: " + path
                   : "image extension does not match file content: " + path;
    }
    return false;
  }

  if (extension_format != 0 && extension_format != format) {
    if (error != nullptr)
      *error = "image extension does not match file content: " + path;
    return false;
  }
  if (format == PLAINROOT_IMAGE_FORMAT_SVG)
    return load_svg(reader.c_handle(), image, target_width_px,
                    target_height_px, error);
  return load_seekable_reader(reader.c_handle(), format, image, error,
                              target_width_px, target_height_px);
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
  if (message.starts_with("unable to open image:") ||
      message.starts_with("unable to read image stream"))
    return PLAINROOT_IMAGE_RESULT_IO_ERROR;
  if (message.starts_with("unsupported image format"))
    return PLAINROOT_IMAGE_RESULT_UNSUPPORTED_FORMAT;
  if (message.find("dimensions are too large") != std::string::npos ||
      message.find("encoded input exceeds") != std::string::npos ||
      message.find("working set exceeds") != std::string::npos ||
      message.find("requires excessive padding") != std::string::npos)
    return PLAINROOT_IMAGE_RESULT_TOO_LARGE;
  return PLAINROOT_IMAGE_RESULT_DECODE_ERROR;
}

plainroot_image_result_v1 load_reader(
    plainroot_core_stream_reader* reader, plainroot_image_format_v1 format,
    plainroot_image** output, char* error_buffer, size_t error_buffer_size) {
  if (output != nullptr) *output = nullptr;
  if (reader == nullptr || output == nullptr) {
    set_error(error_buffer, error_buffer_size,
              "a stream reader and image output are required");
    return PLAINROOT_IMAGE_RESULT_INVALID_ARGUMENT;
  }
  try {
    auto image = std::make_unique<plainroot_image>();
    std::string error;
    if (!plainroot::image::internal::load_reader(reader, format, image.get(),
                                                  &error)) {
      set_error(error_buffer, error_buffer_size, error);
      return classify_error(error);
    }
    *output = image.release();
    if (error_buffer != nullptr && error_buffer_size != 0)
      error_buffer[0] = '\0';
    return PLAINROOT_IMAGE_RESULT_OK;
  } catch (const std::bad_alloc&) {
    set_error(error_buffer, error_buffer_size,
              "out of memory while decoding image");
    return PLAINROOT_IMAGE_RESULT_OUT_OF_MEMORY;
  } catch (...) {
    set_error(error_buffer, error_buffer_size,
              "unexpected image decoder failure");
    return PLAINROOT_IMAGE_RESULT_INTERNAL_ERROR;
  }
}

}  // namespace

extern "C" uint32_t plainroot_image_abi_version(void) {
  return PLAINROOT_IMAGE_ABI_VERSION;
}

extern "C" plainroot_image_result_v1 plainroot_image_load_file_v1(
    const char* path, plainroot_image** output, char* error_buffer,
    size_t error_buffer_size) {
  const plainroot_image_decode_options_v1 options{
      sizeof(plainroot_image_decode_options_v1), 0, 0};
  return plainroot_image_load_file_with_options_v1(
      path, &options, output, error_buffer, error_buffer_size);
}

extern "C" plainroot_image_result_v1
plainroot_image_load_file_with_options_v1(
    const char* path, const plainroot_image_decode_options_v1* options,
    plainroot_image** output, char* error_buffer,
    size_t error_buffer_size) {
  if (output != nullptr) *output = nullptr;
  if (path == nullptr || output == nullptr || path[0] == '\0' ||
      options == nullptr || options->struct_size < sizeof(*options) ||
      ((options->target_width_px == 0) !=
       (options->target_height_px == 0))) {
    set_error(error_buffer, error_buffer_size,
              "a non-empty image path, valid options, and output are required");
    return PLAINROOT_IMAGE_RESULT_INVALID_ARGUMENT;
  }
  if (options->target_width_px >
          plainroot::image::internal::kMaxImageDimension ||
      options->target_height_px >
          plainroot::image::internal::kMaxImageDimension ||
      (options->target_width_px != 0 &&
       static_cast<uint64_t>(options->target_width_px) *
               options->target_height_px >
           plainroot::image::internal::kMaxImagePixels)) {
    set_error(error_buffer, error_buffer_size,
              "requested image dimensions are too large");
    return PLAINROOT_IMAGE_RESULT_TOO_LARGE;
  }
  try {
    auto image = std::make_unique<plainroot_image>();
    std::string error;
    if (!plainroot::image::internal::load_file(
            path, image.get(), options->target_width_px,
            options->target_height_px, &error)) {
      set_error(error_buffer, error_buffer_size, error);
      return classify_error(error);
    }
    *output = image.release();
    if (error_buffer != nullptr && error_buffer_size != 0)
      error_buffer[0] = '\0';
    return PLAINROOT_IMAGE_RESULT_OK;
  } catch (const std::bad_alloc&) {
    set_error(error_buffer, error_buffer_size,
              "out of memory while decoding image");
    return PLAINROOT_IMAGE_RESULT_OUT_OF_MEMORY;
  } catch (...) {
    set_error(error_buffer, error_buffer_size,
              "unexpected image decoder failure");
    return PLAINROOT_IMAGE_RESULT_INTERNAL_ERROR;
  }
}

extern "C" plainroot_image_result_v1 plainroot_image_load_reader_v1(
    plainroot_core_stream_reader* reader, plainroot_image_format_v1 format,
    plainroot_image** output, char* error_buffer, size_t error_buffer_size) {
  return load_reader(reader, format, output, error_buffer, error_buffer_size);
}

extern "C" plainroot_image_result_v1
plainroot_image_load_seekable_reader_v1(
    plainroot_core_stream_reader* reader, plainroot_image_format_v1 format,
    plainroot_image** output, char* error_buffer,
    size_t error_buffer_size) {
  if (output != nullptr) *output = nullptr;
  if (reader == nullptr || output == nullptr) {
    set_error(error_buffer, error_buffer_size,
              "a stream reader and image output are required");
    return PLAINROOT_IMAGE_RESULT_INVALID_ARGUMENT;
  }
  try {
    auto image = std::make_unique<plainroot_image>();
    std::string error;
    if (!plainroot::image::internal::load_seekable_reader(
            reader, format, image.get(), &error)) {
      set_error(error_buffer, error_buffer_size, error);
      return classify_error(error);
    }
    *output = image.release();
    if (error_buffer != nullptr && error_buffer_size != 0)
      error_buffer[0] = '\0';
    return PLAINROOT_IMAGE_RESULT_OK;
  } catch (const std::bad_alloc&) {
    set_error(error_buffer, error_buffer_size,
              "out of memory while decoding image");
    return PLAINROOT_IMAGE_RESULT_OUT_OF_MEMORY;
  } catch (...) {
    set_error(error_buffer, error_buffer_size,
              "unexpected image decoder failure");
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

extern "C" void plainroot_image_destroy(plainroot_image* image) {
  delete image;
}
