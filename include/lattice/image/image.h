#ifndef LATTICE_IMAGE_IMAGE_H
#define LATTICE_IMAGE_IMAGE_H

#include <stddef.h>
#include <stdint.h>

#if defined _WIN32 || defined __CYGWIN__
#  ifdef LATTICE_IMAGE_BUILD
#    define LATTICE_IMAGE_API __declspec(dllexport)
#  else
#    define LATTICE_IMAGE_API __declspec(dllimport)
#  endif
#elif defined __GNUC__
#  define LATTICE_IMAGE_API __attribute__((visibility("default")))
#else
#  define LATTICE_IMAGE_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define LATTICE_IMAGE_ABI_VERSION 1u

typedef struct lattice_image lattice_image;

typedef enum lattice_image_result_v1 {
  LATTICE_IMAGE_RESULT_OK = 0,
  LATTICE_IMAGE_RESULT_INVALID_ARGUMENT = 1,
  LATTICE_IMAGE_RESULT_IO_ERROR = 2,
  LATTICE_IMAGE_RESULT_UNSUPPORTED_FORMAT = 3,
  LATTICE_IMAGE_RESULT_DECODE_ERROR = 4,
  LATTICE_IMAGE_RESULT_TOO_LARGE = 5,
  LATTICE_IMAGE_RESULT_OUT_OF_MEMORY = 6,
  LATTICE_IMAGE_RESULT_INTERNAL_ERROR = 7,
} lattice_image_result_v1;

/* The pixel pointer is borrowed from the immutable image and remains valid
 * until lattice_image_destroy. Pixels are straight-alpha RGBA8, top row first. */
typedef struct lattice_image_data_v1 {
  uint32_t struct_size;
  uint32_t width;
  uint32_t height;
  size_t row_stride;
  const uint8_t *rgba;
  size_t byte_count;
} lattice_image_data_v1;

LATTICE_IMAGE_API uint32_t lattice_image_abi_version(void);
/* Supports PNG and JPEG. Dimensions are limited to 16384 on either side and
 * 64 million pixels total. The output is set to NULL on failure. */
LATTICE_IMAGE_API lattice_image_result_v1 lattice_image_load_file_v1(
    const char *path, lattice_image **image, char *error_buffer,
    size_t error_buffer_size);
LATTICE_IMAGE_API lattice_image_result_v1 lattice_image_get_data_v1(
    const lattice_image *image, lattice_image_data_v1 *data);
LATTICE_IMAGE_API void lattice_image_destroy(lattice_image *image);

#ifdef __cplusplus
}
#endif

#endif
