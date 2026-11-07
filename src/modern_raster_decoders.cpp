#include "encoded_input.hpp"
#include "internal.hpp"

#include <avif/avif.h>
#include <libheif/heif.h>
#include <openjpeg.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace plainroot::image::internal {
namespace {

struct AvifDecoderDeleter {
  void operator()(avifDecoder* value) const noexcept {
    if (value != nullptr) avifDecoderDestroy(value);
  }
};

struct AvifImageDeleter {
  void operator()(avifImage* value) const noexcept {
    if (value != nullptr) avifImageDestroy(value);
  }
};

uint8_t bt709_to_srgb(uint8_t encoded) {
  const float value = static_cast<float>(encoded) / 255.0F;
  const float linear = value < 0.081F
                           ? value / 4.5F
                           : std::pow((value + 0.099F) / 1.099F, 1.0F / 0.45F);
  const float srgb = linear <= 0.0031308F
                         ? linear * 12.92F
                         : 1.055F * std::pow(linear, 1.0F / 2.4F) - 0.055F;
  return static_cast<uint8_t>(std::clamp(srgb * 255.0F + 0.5F, 0.0F, 255.0F));
}

bool load_avif_bytes(std::span<const uint8_t> encoded, plainroot_image* image,
                     std::string* error) {
  std::unique_ptr<avifDecoder, AvifDecoderDeleter> decoder(avifDecoderCreate());
  std::unique_ptr<avifImage, AvifImageDeleter> decoded(avifImageCreateEmpty());
  if (!decoder || !decoded) {
    if (error != nullptr) *error = "AVIF decoding failed: out of memory";
    return false;
  }
  decoder->maxThreads = 1;
  decoder->imageDimensionLimit = kMaxImageDimension;
  decoder->imageSizeLimit = static_cast<uint32_t>(kMaxImagePixels);
  decoder->imageCountLimit = 1;
  if (avifDecoderSetSource(decoder.get(), AVIF_DECODER_SOURCE_PRIMARY_ITEM) !=
      AVIF_RESULT_OK) {
    if (error != nullptr) *error = "AVIF decoding failed: invalid still-image source";
    return false;
  }
  const avifResult result = avifDecoderReadMemory(
      decoder.get(), decoded.get(), encoded.data(), encoded.size());
  if (result != AVIF_RESULT_OK) {
    if (error != nullptr)
      *error = std::string("AVIF decoding failed: ") +
               (decoder->diag.error[0] == '\0' ? avifResultToString(result)
                                                 : decoder->diag.error);
    return false;
  }
  if (decoder->imageCount != 1) {
    if (error != nullptr)
      *error = "AVIF decoding failed: animated or multi-image files are unsupported";
    return false;
  }
  if (decoded->width == 0 || decoded->height == 0 ||
      decoded->width > kMaxImageDimension ||
      decoded->height > kMaxImageDimension ||
      static_cast<uint64_t>(decoded->width) * decoded->height >
          kMaxImagePixels) {
    if (error != nullptr) *error = "AVIF dimensions are too large";
    return false;
  }
  if (decoded->icc.size != 0 ||
      (decoded->colorPrimaries != AVIF_COLOR_PRIMARIES_UNKNOWN &&
       decoded->colorPrimaries != AVIF_COLOR_PRIMARIES_BT709 &&
       decoded->colorPrimaries != AVIF_COLOR_PRIMARIES_UNSPECIFIED) ||
      (decoded->transferCharacteristics != AVIF_TRANSFER_CHARACTERISTICS_UNKNOWN &&
       decoded->transferCharacteristics != AVIF_TRANSFER_CHARACTERISTICS_BT709 &&
       decoded->transferCharacteristics != AVIF_TRANSFER_CHARACTERISTICS_UNSPECIFIED &&
       decoded->transferCharacteristics != AVIF_TRANSFER_CHARACTERISTICS_SRGB) ||
      (decoded->transferCharacteristics == AVIF_TRANSFER_CHARACTERISTICS_PQ ||
       decoded->transferCharacteristics == AVIF_TRANSFER_CHARACTERISTICS_HLG)) {
    if (error != nullptr)
      *error = "AVIF decoding failed: embedded ICC, wide-gamut, or HDR profiles are unsupported";
    return false;
  }
  if (decoded->transformFlags != 0) {
    if (error != nullptr)
      *error = "AVIF decoding failed: image orientation and crop transforms are unsupported";
    return false;
  }

  size_t output_size = 0;
  if (!checked_image_byte_count(decoded->width, decoded->height, "AVIF",
                                &output_size, error))
    return false;
  avifRGBImage rgb{};
  avifRGBImageSetDefaults(&rgb, decoded.get());
  rgb.format = AVIF_RGB_FORMAT_RGBA;
  rgb.depth = 8;
  rgb.alphaPremultiplied = AVIF_FALSE;
  rgb.isFloat = AVIF_FALSE;
  rgb.maxThreads = 1;
  if (avifRGBImageAllocatePixels(&rgb) != AVIF_RESULT_OK ||
      avifImageYUVToRGB(decoded.get(), &rgb) != AVIF_RESULT_OK) {
    avifRGBImageFreePixels(&rgb);
    if (error != nullptr) *error = "AVIF decoding failed: RGB conversion failed";
    return false;
  }
  if (rgb.rowBytes < decoded->width * 4U) {
    avifRGBImageFreePixels(&rgb);
    if (error != nullptr) *error = "AVIF decoding failed: invalid RGB row stride";
    return false;
  }
  image->rgba.resize(output_size);
  const bool needs_bt709_transfer =
      decoded->transferCharacteristics == AVIF_TRANSFER_CHARACTERISTICS_BT709;
  for (uint32_t y = 0; y < decoded->height; ++y) {
    const uint8_t* source = rgb.pixels + static_cast<size_t>(y) * rgb.rowBytes;
    uint8_t* destination = image->rgba.data() +
                           static_cast<size_t>(y) * decoded->width * 4U;
    std::memcpy(destination, source, static_cast<size_t>(decoded->width) * 4U);
    if (needs_bt709_transfer) {
      for (uint32_t x = 0; x < decoded->width; ++x) {
        const size_t offset = static_cast<size_t>(x) * 4U;
        destination[offset] = bt709_to_srgb(destination[offset]);
        destination[offset + 1U] = bt709_to_srgb(destination[offset + 1U]);
        destination[offset + 2U] = bt709_to_srgb(destination[offset + 2U]);
      }
    }
  }
  image->width = decoded->width;
  image->height = decoded->height;
  avifRGBImageFreePixels(&rgb);
  return true;
}

struct HeifContextDeleter {
  void operator()(heif_context* value) const noexcept {
    if (value != nullptr) heif_context_free(value);
  }
};

struct HeifHandleDeleter {
  void operator()(const heif_image_handle* value) const noexcept {
    if (value != nullptr) heif_image_handle_release(value);
  }
};

struct HeifImageDeleter {
  void operator()(heif_image* value) const noexcept {
    if (value != nullptr) heif_image_release(value);
  }
};

struct HeifOptionsDeleter {
  void operator()(heif_decoding_options* value) const noexcept {
    if (value != nullptr) heif_decoding_options_free(value);
  }
};

struct HeifNclxDeleter {
  void operator()(heif_color_profile_nclx* value) const noexcept {
    if (value != nullptr) heif_nclx_color_profile_free(value);
  }
};

std::string heif_message(const heif_error& error) {
  return error.message == nullptr || error.message[0] == '\0'
             ? "unknown decoder error"
             : error.message;
}

bool load_heif_bytes(std::span<const uint8_t> encoded, plainroot_image* image,
                     std::string* error) {
  std::unique_ptr<heif_context, HeifContextDeleter> context(
      heif_context_alloc());
  if (!context) {
    if (error != nullptr) *error = "HEIF decoding failed: out of memory";
    return false;
  }
  heif_context_set_max_decoding_threads(context.get(), 1);
  heif_security_limits limits = *heif_get_global_security_limits();
  limits.parent = nullptr;
  if (limits.max_image_size_pixels == 0 ||
      limits.max_image_size_pixels > kMaxImagePixels)
    limits.max_image_size_pixels = kMaxImagePixels;
  constexpr uint64_t kMaxHeifWorkingMemory = 512ULL * 1024ULL * 1024ULL;
  if (limits.max_total_memory == 0 ||
      limits.max_total_memory > kMaxHeifWorkingMemory)
    limits.max_total_memory = kMaxHeifWorkingMemory;
  if (limits.max_memory_block_size == 0 ||
      limits.max_memory_block_size > kMaxHeifWorkingMemory)
    limits.max_memory_block_size = kMaxHeifWorkingMemory;
  heif_error status =
      heif_context_set_security_limits(context.get(), &limits);
  if (status.code != heif_error_Ok) {
    if (error != nullptr)
      *error = "HEIF decoding failed to set security limits: " +
               heif_message(status);
    return false;
  }
  status = heif_context_read_from_memory_without_copy(
      context.get(), encoded.data(), encoded.size(), nullptr);
  if (status.code != heif_error_Ok) {
    if (error != nullptr)
      *error = "HEIF decoding failed: " + heif_message(status);
    return false;
  }

  heif_image_handle* raw_handle = nullptr;
  status = heif_context_get_primary_image_handle(context.get(), &raw_handle);
  std::unique_ptr<heif_image_handle, HeifHandleDeleter> handle(raw_handle);
  if (status.code != heif_error_Ok || !handle) {
    if (error != nullptr)
      *error = "HEIF decoding failed to locate a primary still image: " +
               heif_message(status);
    return false;
  }
  const int width = heif_image_handle_get_width(handle.get());
  const int height = heif_image_handle_get_height(handle.get());
  if (width <= 0 || height <= 0 ||
      static_cast<uint64_t>(width) > kMaxImageDimension ||
      static_cast<uint64_t>(height) > kMaxImageDimension ||
      static_cast<uint64_t>(width) * static_cast<uint64_t>(height) >
          kMaxImagePixels) {
    if (error != nullptr) *error = "HEIF dimensions are too large";
    return false;
  }

  heif_color_profile_nclx* raw_source_nclx = nullptr;
  const heif_error profile_status =
      heif_image_handle_get_nclx_color_profile(handle.get(),
                                               &raw_source_nclx);
  std::unique_ptr<heif_color_profile_nclx, HeifNclxDeleter> profile(
      raw_source_nclx);
  if (profile_status.code == heif_error_Ok && profile &&
      (profile->transfer_characteristics ==
           heif_transfer_characteristic_ITU_R_BT_2100_0_PQ ||
       profile->transfer_characteristics ==
           heif_transfer_characteristic_ITU_R_BT_2100_0_HLG)) {
    if (error != nullptr)
      *error = "HEIF decoding failed: HDR transfer profiles are unsupported";
    return false;
  }

  std::unique_ptr<heif_decoding_options, HeifOptionsDeleter> options(
      heif_decoding_options_alloc());
  std::unique_ptr<heif_color_profile_nclx, HeifNclxDeleter> output_profile(
      heif_nclx_color_profile_alloc());
  if (!options || !output_profile) {
    if (error != nullptr) *error = "HEIF decoding failed: out of memory";
    return false;
  }
  options->strict_decoding = 1;
  options->convert_hdr_to_8bit = 0;
  options->num_library_threads = 1;
  options->num_codec_threads = 1;
  if (heif_nclx_color_profile_set_color_primaries(
          output_profile.get(), heif_color_primaries_ITU_R_BT_709_5)
              .code != heif_error_Ok ||
      heif_nclx_color_profile_set_transfer_characteristics(
          output_profile.get(), heif_transfer_characteristic_IEC_61966_2_1)
              .code != heif_error_Ok ||
      heif_nclx_color_profile_set_matrix_coefficients(
          output_profile.get(), heif_matrix_coefficients_RGB_GBR)
              .code != heif_error_Ok) {
    if (error != nullptr) *error = "HEIF decoding failed to set sRGB output";
    return false;
  }
  options->output_image_nclx_profile = output_profile.get();
  heif_image* raw_decoded = nullptr;
  status = heif_decode_image(handle.get(), &raw_decoded, heif_colorspace_RGB,
                             heif_chroma_interleaved_RGBA, options.get());
  std::unique_ptr<heif_image, HeifImageDeleter> decoded(raw_decoded);
  if (status.code != heif_error_Ok || !decoded) {
    if (error != nullptr)
      *error = "HEIF decoding failed: " + heif_message(status);
    return false;
  }
  const int decoded_width =
      heif_image_get_width(decoded.get(), heif_channel_interleaved);
  const int decoded_height =
      heif_image_get_height(decoded.get(), heif_channel_interleaved);
  size_t row_stride = 0;
  const uint8_t* pixels = heif_image_get_plane_readonly2(
      decoded.get(), heif_channel_interleaved, &row_stride);
  size_t output_size = 0;
  if (decoded_width != width || decoded_height != height || pixels == nullptr ||
      !checked_image_byte_count(static_cast<uint32_t>(decoded_width),
                                static_cast<uint32_t>(decoded_height), "HEIF",
                                &output_size, error) ||
      row_stride < static_cast<size_t>(decoded_width) * 4U) {
    if (error != nullptr && error->empty())
      *error = "HEIF decoding failed: invalid interleaved RGBA buffer";
    return false;
  }
  image->rgba.resize(output_size);
  for (int y = 0; y < decoded_height; ++y) {
    std::memcpy(image->rgba.data() + static_cast<size_t>(y) * decoded_width * 4U,
                pixels + static_cast<size_t>(y) * row_stride,
                static_cast<size_t>(decoded_width) * 4U);
  }
  image->width = static_cast<uint32_t>(decoded_width);
  image->height = static_cast<uint32_t>(decoded_height);
  return true;
}

struct Jp2Input final {
  std::span<const uint8_t> bytes;
  size_t position = 0;
};

OPJ_SIZE_T jp2_read(void* destination, OPJ_SIZE_T size, void* user_data) {
  auto* input = static_cast<Jp2Input*>(user_data);
  if (input == nullptr || destination == nullptr || size == 0 ||
      input->position >= input->bytes.size())
    return static_cast<OPJ_SIZE_T>(-1);
  const size_t count = std::min<size_t>(size, input->bytes.size() - input->position);
  std::memcpy(destination, input->bytes.data() + input->position, count);
  input->position += count;
  return static_cast<OPJ_SIZE_T>(count);
}

OPJ_OFF_T jp2_skip(OPJ_OFF_T amount, void* user_data) {
  auto* input = static_cast<Jp2Input*>(user_data);
  if (input == nullptr || amount < 0 ||
      static_cast<uint64_t>(amount) > input->bytes.size() - input->position)
    return static_cast<OPJ_OFF_T>(-1);
  input->position += static_cast<size_t>(amount);
  return amount;
}

OPJ_BOOL jp2_seek(OPJ_OFF_T position, void* user_data) {
  auto* input = static_cast<Jp2Input*>(user_data);
  if (input == nullptr || position < 0 ||
      static_cast<uint64_t>(position) > input->bytes.size())
    return OPJ_FALSE;
  input->position = static_cast<size_t>(position);
  return OPJ_TRUE;
}

void jp2_message(const char*, void*) {}

struct OpenJpegStreamDeleter {
  void operator()(opj_stream_t* value) const noexcept {
    if (value != nullptr) opj_stream_destroy(value);
  }
};

struct OpenJpegCodecDeleter {
  void operator()(opj_codec_t* value) const noexcept {
    if (value != nullptr) opj_destroy_codec(value);
  }
};

struct OpenJpegImageDeleter {
  void operator()(opj_image_t* value) const noexcept {
    if (value != nullptr) opj_image_destroy(value);
  }
};

uint8_t normalized_component(const opj_image_comp_t& component, size_t index) {
  int64_t minimum = 0;
  int64_t maximum = 0;
  if (component.sgnd != 0) {
    const int64_t half = int64_t{1} << (component.prec - 1U);
    minimum = -half;
    maximum = half - 1;
  } else {
    maximum = (int64_t{1} << component.prec) - 1;
  }
  const int64_t value = std::clamp<int64_t>(component.data[index], minimum,
                                            maximum);
  return static_cast<uint8_t>(((value - minimum) * 255 +
                               (maximum - minimum) / 2) /
                              (maximum - minimum));
}

size_t component_index(const opj_image_t& image,
                       const opj_image_comp_t& component,
                       uint32_t x, uint32_t y) {
  const uint64_t reference_x = static_cast<uint64_t>(image.x0) + x;
  const uint64_t reference_y = static_cast<uint64_t>(image.y0) + y;
  const uint64_t sample_x =
      (reference_x + component.dx - 1U) / component.dx - component.x0;
  const uint64_t sample_y =
      (reference_y + component.dy - 1U) / component.dy - component.y0;
  const uint64_t clamped_x = std::min<uint64_t>(sample_x, component.w - 1U);
  const uint64_t clamped_y = std::min<uint64_t>(sample_y, component.h - 1U);
  return static_cast<size_t>(clamped_y * component.w + clamped_x);
}

bool load_jpeg2000_bytes(std::span<const uint8_t> encoded,
                         plainroot_image* output, std::string* error) {
  if (encoded.empty()) {
    if (error != nullptr) *error = "JPEG 2000 decoding failed: empty input";
    return false;
  }
  const bool is_jp2 = encoded.size() >= 12 &&
                      std::memcmp(encoded.data(),
                                  "\0\0\0\x0cjP  \r\n\x87\n", 12) == 0;
  const OPJ_CODEC_FORMAT format = is_jp2 ? OPJ_CODEC_JP2 : OPJ_CODEC_J2K;
  std::unique_ptr<opj_codec_t, OpenJpegCodecDeleter> codec(
      opj_create_decompress(format));
  if (!codec) {
    if (error != nullptr) *error = "JPEG 2000 decoding failed: unable to initialize codec";
    return false;
  }
  opj_set_error_handler(codec.get(), jp2_message, nullptr);
  opj_set_warning_handler(codec.get(), jp2_message, nullptr);
  opj_dparameters_t parameters{};
  opj_set_default_decoder_parameters(&parameters);
  parameters.cp_reduce = 0;
  parameters.cp_layer = 0;
  if (!opj_setup_decoder(codec.get(), &parameters) ||
      !opj_decoder_set_strict_mode(codec.get(), OPJ_TRUE) ||
      !opj_codec_set_threads(codec.get(), 1)) {
    if (error != nullptr) *error = "JPEG 2000 decoding failed: decoder setup failed";
    return false;
  }
  Jp2Input input{encoded};
  std::unique_ptr<opj_stream_t, OpenJpegStreamDeleter> stream(
      opj_stream_create(64U * 1024U, OPJ_STREAM_READ));
  if (!stream) {
    if (error != nullptr) *error = "JPEG 2000 decoding failed: out of memory";
    return false;
  }
  opj_stream_set_user_data(stream.get(), &input, nullptr);
  opj_stream_set_user_data_length(stream.get(), encoded.size());
  opj_stream_set_read_function(stream.get(), jp2_read);
  opj_stream_set_skip_function(stream.get(), jp2_skip);
  opj_stream_set_seek_function(stream.get(), jp2_seek);
  opj_image_t* raw_image = nullptr;
  if (!opj_read_header(stream.get(), codec.get(), &raw_image) ||
      raw_image == nullptr) {
    if (raw_image != nullptr) opj_image_destroy(raw_image);
    if (error != nullptr) *error = "JPEG 2000 decoding failed: invalid image header";
    return false;
  }
  std::unique_ptr<opj_image_t, OpenJpegImageDeleter> decoded(raw_image);
  if (decoded->x1 <= decoded->x0 || decoded->y1 <= decoded->y0) {
    if (error != nullptr) *error = "JPEG 2000 decoding failed: invalid dimensions";
    return false;
  }
  const uint32_t width = decoded->x1 - decoded->x0;
  const uint32_t height = decoded->y1 - decoded->y0;
  size_t output_size = 0;
  if (!checked_image_byte_count(width, height, "JPEG 2000", &output_size,
                                error))
    return false;
  if ((decoded->numcomps != 1 && decoded->numcomps != 3 &&
       decoded->numcomps != 4) || decoded->comps == nullptr ||
      decoded->icc_profile_len != 0 ||
      (decoded->color_space != OPJ_CLRSPC_SRGB &&
       decoded->color_space != OPJ_CLRSPC_GRAY &&
       decoded->color_space != OPJ_CLRSPC_SYCC &&
       decoded->color_space != OPJ_CLRSPC_UNSPECIFIED)) {
    if (error != nullptr)
      *error = "JPEG 2000 decoding failed: unsupported color or component profile";
    return false;
  }
  for (uint32_t i = 0; i < decoded->numcomps; ++i) {
    const auto& component = decoded->comps[i];
    if (component.w == 0 || component.h == 0 || component.dx == 0 ||
        component.dy == 0 || component.prec == 0 ||
        component.prec > 16 || component.dx > 8 || component.dy > 8) {
      if (error != nullptr)
        *error = "JPEG 2000 decoding failed: unsupported component layout";
      return false;
    }
  }
  if (!opj_decode(codec.get(), stream.get(), decoded.get()) ||
      !opj_end_decompress(codec.get(), stream.get())) {
    if (error != nullptr) *error = "JPEG 2000 decoding failed: corrupt image data";
    return false;
  }
  for (uint32_t i = 0; i < decoded->numcomps; ++i) {
    if (decoded->comps[i].data == nullptr) {
      if (error != nullptr)
        *error = "JPEG 2000 decoding failed: missing decoded components";
      return false;
    }
  }

  const bool grayscale = decoded->numcomps == 1;
  const bool has_alpha = decoded->numcomps == 4 && decoded->comps[3].alpha != 0;
  if (decoded->numcomps == 4 && !has_alpha) {
    if (error != nullptr)
      *error = "JPEG 2000 decoding failed: four-component images require an alpha channel";
    return false;
  }
  output->rgba.resize(output_size);
  for (uint32_t y = 0; y < height; ++y) {
    for (uint32_t x = 0; x < width; ++x) {
      std::array<uint8_t, 3> color{};
      if (grayscale) {
        color.fill(normalized_component(
            decoded->comps[0], component_index(*decoded, decoded->comps[0], x, y)));
      } else {
        for (uint32_t channel = 0; channel < 3; ++channel) {
          color[channel] = normalized_component(
              decoded->comps[channel],
              component_index(*decoded, decoded->comps[channel], x, y));
        }
        if (decoded->color_space == OPJ_CLRSPC_SYCC) {
          const float luma = color[0];
          const float cb = static_cast<float>(color[1]) - 128.0F;
          const float cr = static_cast<float>(color[2]) - 128.0F;
          color[0] = static_cast<uint8_t>(std::clamp(luma + 1.402F * cr, 0.0F, 255.0F));
          color[1] = static_cast<uint8_t>(std::clamp(luma - 0.344136F * cb -
                                                        0.714136F * cr,
                                                    0.0F, 255.0F));
          color[2] = static_cast<uint8_t>(std::clamp(luma + 1.772F * cb, 0.0F, 255.0F));
        }
      }
      const size_t offset = (static_cast<size_t>(y) * width + x) * 4U;
      output->rgba[offset] = color[0];
      output->rgba[offset + 1U] = color[1];
      output->rgba[offset + 2U] = color[2];
      output->rgba[offset + 3U] =
          has_alpha
              ? normalized_component(decoded->comps[3],
                                     component_index(*decoded, decoded->comps[3],
                                                    x, y))
              : 255;
    }
  }
  output->width = width;
  output->height = height;
  return true;
}

template <typename Decoder>
bool load_encoded_with(plainroot_core_stream_reader* reader,
                       plainroot_image* image, std::string* error,
                       std::string_view label, Decoder&& decode) {
  std::vector<uint8_t> encoded;
  if (!read_encoded_input(reader, &encoded, label, error)) return false;
  if (encoded.empty()) {
    if (error != nullptr) *error = std::string(label) + " decoding failed: empty input";
    return false;
  }
  return decode(std::span<const uint8_t>(encoded), image, error);
}

}  // namespace

bool load_avif(plainroot_core_stream_reader* reader, plainroot_image* image,
               std::string* error) {
  return load_encoded_with(reader, image, error, "AVIF", load_avif_bytes);
}

bool load_heif(plainroot_core_stream_reader* reader, plainroot_image* image,
               std::string* error) {
  return load_encoded_with(reader, image, error, "HEIF", load_heif_bytes);
}

bool load_jpeg2000(plainroot_core_stream_reader* reader,
                   plainroot_image* image, std::string* error) {
  return load_encoded_with(reader, image, error, "JPEG 2000",
                           load_jpeg2000_bytes);
}

}  // namespace plainroot::image::internal
