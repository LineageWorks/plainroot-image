#ifndef PLAINROOT_IMAGE_IMAGE_H
#define PLAINROOT_IMAGE_IMAGE_H

#include <plainroot/core/stream.h>

#include <stddef.h>
#include <stdint.h>

#if defined _WIN32 || defined __CYGWIN__
#  ifdef PLAINROOT_IMAGE_BUILD
#    define PLAINROOT_IMAGE_API __declspec(dllexport)
#  else
#    define PLAINROOT_IMAGE_API __declspec(dllimport)
#  endif
#elif defined __GNUC__
#  define PLAINROOT_IMAGE_API __attribute__((visibility("default")))
#else
#  define PLAINROOT_IMAGE_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define PLAINROOT_IMAGE_ABI_VERSION 1u

typedef struct plainroot_image plainroot_image;

typedef enum plainroot_image_result_v1 {
  PLAINROOT_IMAGE_RESULT_OK = 0,
  PLAINROOT_IMAGE_RESULT_INVALID_ARGUMENT = 1,
  PLAINROOT_IMAGE_RESULT_IO_ERROR = 2,
  PLAINROOT_IMAGE_RESULT_UNSUPPORTED_FORMAT = 3,
  PLAINROOT_IMAGE_RESULT_DECODE_ERROR = 4,
  PLAINROOT_IMAGE_RESULT_TOO_LARGE = 5,
  PLAINROOT_IMAGE_RESULT_OUT_OF_MEMORY = 6,
  PLAINROOT_IMAGE_RESULT_INTERNAL_ERROR = 7,
} plainroot_image_result_v1;

typedef enum plainroot_image_format_v1 {
  PLAINROOT_IMAGE_FORMAT_PNG = 1,
  PLAINROOT_IMAGE_FORMAT_JPEG = 2,
  PLAINROOT_IMAGE_FORMAT_GIF = 3,
  PLAINROOT_IMAGE_FORMAT_BMP = 4,
  PLAINROOT_IMAGE_FORMAT_WEBP = 5,
  PLAINROOT_IMAGE_FORMAT_JPEG_XL = 6,
  PLAINROOT_IMAGE_FORMAT_TIFF = 7,
  PLAINROOT_IMAGE_FORMAT_SVG = 8,
  PLAINROOT_IMAGE_FORMAT_ICO = 9,
  PLAINROOT_IMAGE_FORMAT_ICNS = 10,
} plainroot_image_format_v1;

/* Optional size hint for vector and icon-container files. Set both dimensions
 * to zero to use the SVG's intrinsic size or the largest available icon
 * representation. If both are nonzero, SVG is rasterized into this viewport
 * and ICO/ICNS select the closest available representation. Raster formats
 * keep their original dimensions. */
typedef struct plainroot_image_decode_options_v1 {
  uint32_t struct_size;
  uint32_t target_width_px;
  uint32_t target_height_px;
} plainroot_image_decode_options_v1;

/* The pixel pointer is borrowed from the immutable image and remains valid
 * until plainroot_image_destroy. Pixels are straight-alpha RGBA8, top row first. */
typedef struct plainroot_image_data_v1 {
  uint32_t struct_size;
  uint32_t width;
  uint32_t height;
  size_t row_stride;
  const uint8_t *rgba;
  size_t byte_count;
} plainroot_image_data_v1;

PLAINROOT_IMAGE_API uint32_t plainroot_image_abi_version(void);
/* Supports PNG, JPEG, GIF, BMP, WebP, JPEG XL, TIFF, SVG, ICO, and ICNS. GIF
 * and TIFF decoding return the first frame/directory. Dimensions are limited
 * to 16384 on either side and 64 million pixels total. The output is set to
 * NULL on failure. File signatures are used to identify formats where
 * available; SVG also accepts a .svg extension when it has no signature. */
PLAINROOT_IMAGE_API plainroot_image_result_v1 plainroot_image_load_file_v1(
    const char *path, plainroot_image **image, char *error_buffer,
    size_t error_buffer_size);
/* Like load_file_v1, with a preferred rasterization/representation size for
 * SVG, ICO, and ICNS. The options structure must be at least its declared
 * size and its target dimensions must either both be zero or both be set. */
PLAINROOT_IMAGE_API plainroot_image_result_v1
plainroot_image_load_file_with_options_v1(
    const char *path, const plainroot_image_decode_options_v1 *options,
    plainroot_image **image, char *error_buffer,
    size_t error_buffer_size);
/* Decodes PNG, JPEG, GIF, BMP, WebP, JPEG XL, or SVG from the reader's current
 * position without seeking. SVG uses its intrinsic size. The reader is
 * borrowed, consumed synchronously, and must not be used concurrently. TIFF,
 * ICO, and ICNS require load_seekable_reader_v1. */
PLAINROOT_IMAGE_API plainroot_image_result_v1 plainroot_image_load_reader_v1(
    plainroot_core_stream_reader *reader, plainroot_image_format_v1 format,
    plainroot_image **image, char *error_buffer, size_t error_buffer_size);
/* Like load_reader_v1, but permits decoders that need seeking. The reader must
 * advertise the SEEKABLE capability. TIFF, ICO, and ICNS use this entry point. */
PLAINROOT_IMAGE_API plainroot_image_result_v1
plainroot_image_load_seekable_reader_v1(
    plainroot_core_stream_reader *reader, plainroot_image_format_v1 format,
    plainroot_image **image, char *error_buffer, size_t error_buffer_size);
PLAINROOT_IMAGE_API plainroot_image_result_v1 plainroot_image_get_data_v1(
    const plainroot_image *image, plainroot_image_data_v1 *data);
PLAINROOT_IMAGE_API void plainroot_image_destroy(plainroot_image *image);

#ifdef __cplusplus
}
#endif

#endif
