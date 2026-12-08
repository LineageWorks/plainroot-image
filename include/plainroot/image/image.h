/**
 * @file
 * @brief Synchronous decoding into owned, immutable RGBA8 images.
 *
 * Decode from a path or a Core reader, borrow the pixels while the image is
 * alive, and destroy the image when the consumer finishes with it. The caller
 * manages any subsequent renderer upload.
 */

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

/** Owned decoded image that supplies the storage for borrowed pixel views. */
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
  PLAINROOT_IMAGE_FORMAT_AVIF = 11,
  PLAINROOT_IMAGE_FORMAT_HEIF = 12,
  PLAINROOT_IMAGE_FORMAT_CAMERA_RAW = 13,
  PLAINROOT_IMAGE_FORMAT_JPEG_2000 = 14,
  PLAINROOT_IMAGE_FORMAT_TGA = 15,
  PLAINROOT_IMAGE_FORMAT_NETPBM = 16,
  PLAINROOT_IMAGE_FORMAT_OPENEXR = 17,
  PLAINROOT_IMAGE_FORMAT_RADIANCE_HDR = 18,
} plainroot_image_format_v1;

/** Optional size hint for vector and icon-container files. Set both dimensions
 * to zero to use the SVG's intrinsic size or the largest available icon
 * representation. If both are nonzero, SVG is rasterized into this viewport
 * and ICO/ICNS select the closest available representation. Raster formats
 * keep their original dimensions. */
typedef struct plainroot_image_decode_options_v1 {
  uint32_t struct_size;
  uint32_t target_width_px;
  uint32_t target_height_px;
} plainroot_image_decode_options_v1;

/** The pixel pointer is borrowed from the immutable image and remains valid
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
/** Supports PNG, JPEG, GIF, BMP, WebP, JPEG XL, TIFF, static SVG, ICO, ICNS,
 * AVIF, HEIF/HEIC, Camera RAW, JPEG 2000, TGA, Netpbm, OpenEXR, and Radiance
 * HDR. Animated and multi-page formats return their first still image.
 * General dimensions are limited to 16384 on either side and 64 million
 * pixels total; Camera RAW is limited to 32 million sensor pixels and OpenEXR
 * to 16 million decoded pixels. The output is set to NULL on failure. File
 * signatures are used where available; SVG, TGA, and Camera RAW may also be
 * selected by a recognized extension. */
PLAINROOT_IMAGE_API plainroot_image_result_v1 plainroot_image_load_file_v1(
    const char *path, plainroot_image **image, char *error_buffer,
    size_t error_buffer_size);
/** Like load_file_v1, with a preferred rasterization/representation size for
 * SVG, ICO, and ICNS. The options structure must be at least its declared
 * size and its target dimensions must either both be zero or both be set. */
PLAINROOT_IMAGE_API plainroot_image_result_v1
plainroot_image_load_file_with_options_v1(
    const char *path, const plainroot_image_decode_options_v1 *options,
    plainroot_image **image, char *error_buffer,
    size_t error_buffer_size);
/** Decodes formats from the reader's current position without seeking. The
 * reader is borrowed, consumed synchronously, and must not be used
 * concurrently. TIFF, ICO, and ICNS require load_seekable_reader_v1. */
PLAINROOT_IMAGE_API plainroot_image_result_v1 plainroot_image_load_reader_v1(
    plainroot_core_stream_reader *reader, plainroot_image_format_v1 format,
    plainroot_image **image, char *error_buffer, size_t error_buffer_size);
/** Like load_reader_v1, but permits decoders that need seeking. The reader must
 * advertise the SEEKABLE capability. */
PLAINROOT_IMAGE_API plainroot_image_result_v1
plainroot_image_load_seekable_reader_v1(
    plainroot_core_stream_reader *reader, plainroot_image_format_v1 format,
    plainroot_image **image, char *error_buffer, size_t error_buffer_size);
/** Borrow an immutable pixel view for the lifetime of the image.
 * @param[in] image Decoded image.
 * @param[in,out] data Destination with its structure size set by the caller.
 * @see plainroot_image_data_v1
 */
PLAINROOT_IMAGE_API plainroot_image_result_v1 plainroot_image_get_data_v1(
    const plainroot_image *image, plainroot_image_data_v1 *data);
/** Release the image and all stored pixel bytes. */
PLAINROOT_IMAGE_API void plainroot_image_destroy(plainroot_image *image);

#ifdef __cplusplus
}
#endif

#endif
