#include "internal.hpp"

#include <jxl/color_encoding.h>
#include <jxl/decode.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace plainroot::image::internal {

namespace {

constexpr size_t kInputChunkSize = 16U * 1024U;
constexpr size_t kPendingInputLimit = 1024U * 1024U;

struct JxlDecoderDeleter {
  void operator()(JxlDecoder* decoder) const noexcept {
    if (decoder != nullptr) JxlDecoderDestroy(decoder);
  }
};

void set_input_error(plainroot_core_stream_result_v1 result,
                     std::string* error) {
  if (error == nullptr) return;
  if (result == PLAINROOT_CORE_STREAM_END_OF_STREAM)
    *error = "JPEG XL decoding failed: unexpected end of stream";
  else
    *error = "unable to read image stream";
}

bool validate_info(const JxlBasicInfo& info, uint32_t* width,
                   uint32_t* height, size_t* image_bytes,
                   std::string* error) {
  if (info.have_animation) {
    if (error != nullptr)
      *error = "animated JPEG XL is not supported by the single-image API";
    return false;
  }
  if (info.intensity_target > 255.0f || info.exponent_bits_per_sample != 0 ||
      info.alpha_exponent_bits != 0) {
    if (error != nullptr)
      *error = "JPEG XL HDR and floating-point samples are not supported";
    return false;
  }
  if (!checked_image_byte_count(info.xsize, info.ysize, "JPEG XL",
                                image_bytes, error))
    return false;
  *width = info.xsize;
  *height = info.ysize;
  return true;
}

}  // namespace

bool load_jxl(plainroot_core_stream_reader* reader, plainroot_image* image,
              std::string* error) {
  if (reader == nullptr || image == nullptr) {
    if (error != nullptr) *error = "image input or output is null";
    return false;
  }

  std::unique_ptr<JxlDecoder, JxlDecoderDeleter> decoder(
      JxlDecoderCreate(nullptr));
  if (!decoder) {
    if (error != nullptr) *error = "unable to initialize JPEG XL decoder";
    return false;
  }
  if (JxlDecoderSubscribeEvents(decoder.get(),
                                JXL_DEC_BASIC_INFO | JXL_DEC_COLOR_ENCODING |
                                    JXL_DEC_FULL_IMAGE) != JXL_DEC_SUCCESS ||
      JxlDecoderSetKeepOrientation(decoder.get(), JXL_FALSE) !=
          JXL_DEC_SUCCESS ||
      JxlDecoderSetUnpremultiplyAlpha(decoder.get(), JXL_TRUE) !=
          JXL_DEC_SUCCESS) {
    if (error != nullptr) *error = "unable to configure JPEG XL decoder";
    return false;
  }

  std::vector<uint8_t> input(kInputChunkSize);
  size_t input_size = 0;
  bool input_set = false;
  bool input_closed = false;
  bool info_ready = false;
  bool image_complete = false;
  JxlPixelFormat pixel_format{4, JXL_TYPE_UINT8, JXL_NATIVE_ENDIAN, 0};

  for (;;) {
    if (!input_set) {
      if (input_size != 0) {
        if (JxlDecoderSetInput(decoder.get(), input.data(), input_size) !=
            JXL_DEC_SUCCESS) {
          if (error != nullptr) *error = "unable to provide JPEG XL input";
          return false;
        }
        input_set = true;
        if (input_closed) JxlDecoderCloseInput(decoder.get());
      } else if (input_closed) {
        JxlDecoderCloseInput(decoder.get());
      } else {
        size_t count = 0;
        int32_t native_error = 0;
        const auto read_result = plainroot_core_stream_reader_read_v1(
            reader, input.data(), input.size(), &count, &native_error);
        if (read_result == PLAINROOT_CORE_STREAM_END_OF_STREAM) {
          input_closed = true;
          JxlDecoderCloseInput(decoder.get());
        } else if (read_result != PLAINROOT_CORE_STREAM_OK || count == 0 ||
                   count > input.size()) {
          set_input_error(read_result == PLAINROOT_CORE_STREAM_OK
                              ? PLAINROOT_CORE_STREAM_IO_ERROR
                              : read_result,
                          error);
          return false;
        } else {
          input_size = count;
          if (JxlDecoderSetInput(decoder.get(), input.data(), input_size) !=
              JXL_DEC_SUCCESS) {
            if (error != nullptr)
              *error = "unable to provide JPEG XL input";
            return false;
          }
          input_set = true;
        }
      }
    }

    const JxlDecoderStatus status = JxlDecoderProcessInput(decoder.get());
    if (status == JXL_DEC_NEED_MORE_INPUT) {
      const size_t remaining = JxlDecoderReleaseInput(decoder.get());
      input_set = false;
      if (remaining > input_size) {
        if (error != nullptr) *error = "JPEG XL decoder returned invalid input";
        return false;
      }
      if (remaining != 0)
        std::memmove(input.data(), input.data() + input_size - remaining,
                     remaining);
      input_size = remaining;
      if (input_closed) {
        if (error != nullptr)
          *error = "JPEG XL decoding failed: incomplete image data";
        return false;
      }
      if (input_size == input.size()) {
        if (input.size() >= kPendingInputLimit) {
          if (error != nullptr) *error = "JPEG XL header is too large";
          return false;
        }
        const size_t old_size = input.size();
        input.resize(std::min(input.size() * 2, kPendingInputLimit));
        if (input.size() == old_size) {
          if (error != nullptr) *error = "JPEG XL header is too large";
          return false;
        }
      }
      size_t count = 0;
      int32_t native_error = 0;
      const auto read_result = plainroot_core_stream_reader_read_v1(
          reader, input.data() + input_size, input.size() - input_size,
          &count, &native_error);
      if (read_result == PLAINROOT_CORE_STREAM_END_OF_STREAM) {
        input_closed = true;
      } else if (read_result != PLAINROOT_CORE_STREAM_OK || count == 0 ||
                 count > input.size() - input_size) {
        set_input_error(read_result == PLAINROOT_CORE_STREAM_OK
                            ? PLAINROOT_CORE_STREAM_IO_ERROR
                            : read_result,
                        error);
        return false;
      } else {
        input_size += count;
      }
      continue;
    }

    if (status == JXL_DEC_BASIC_INFO) {
      JxlBasicInfo info{};
      if (JxlDecoderGetBasicInfo(decoder.get(), &info) != JXL_DEC_SUCCESS) {
        if (error != nullptr)
          *error = "JPEG XL decoding failed: invalid basic information";
        return false;
      }
      size_t image_bytes = 0;
      if (!validate_info(info, &image->width, &image->height, &image_bytes,
                         error))
        return false;
      image->rgba.resize(image_bytes);
      size_t required_size = 0;
      if (JxlDecoderImageOutBufferSize(decoder.get(), &pixel_format,
                                       &required_size) != JXL_DEC_SUCCESS ||
          required_size != image->rgba.size() ||
          JxlDecoderSetImageOutBuffer(decoder.get(), &pixel_format,
                                      image->rgba.data(),
                                      image->rgba.size()) != JXL_DEC_SUCCESS) {
        if (error != nullptr)
          *error = "JPEG XL decoder returned an unsupported output layout";
        return false;
      }
      info_ready = true;
      continue;
    }

    if (status == JXL_DEC_COLOR_ENCODING) {
      JxlColorEncoding source_profile{};
      if (JxlDecoderGetColorAsEncodedProfile(
              decoder.get(), JXL_COLOR_PROFILE_TARGET_ORIGINAL,
              &source_profile) == JXL_DEC_SUCCESS &&
          (source_profile.transfer_function == JXL_TRANSFER_FUNCTION_PQ ||
           source_profile.transfer_function == JXL_TRANSFER_FUNCTION_HLG)) {
        if (error != nullptr)
          *error = "JPEG XL HDR color profiles are not supported";
        return false;
      }
      JxlColorEncoding srgb{};
      srgb.color_space = JXL_COLOR_SPACE_RGB;
      srgb.white_point = JXL_WHITE_POINT_D65;
      srgb.primaries = JXL_PRIMARIES_SRGB;
      srgb.transfer_function = JXL_TRANSFER_FUNCTION_SRGB;
      srgb.rendering_intent = JXL_RENDERING_INTENT_RELATIVE;
      if (JxlDecoderSetPreferredColorProfile(decoder.get(), &srgb) !=
          JXL_DEC_SUCCESS) {
        if (error != nullptr)
          *error = "JPEG XL color profile cannot be converted to sRGB";
        return false;
      }
      continue;
    }

    if (status == JXL_DEC_FULL_IMAGE) {
      image_complete = true;
      continue;
    }

    if (status == JXL_DEC_SUCCESS) {
      if (!info_ready || !image_complete) {
        if (error != nullptr)
          *error = "JPEG XL decoding failed: image data is incomplete";
        return false;
      }
      return true;
    }

    if (status == JXL_DEC_NEED_IMAGE_OUT_BUFFER && info_ready) {
      if (JxlDecoderSetImageOutBuffer(decoder.get(), &pixel_format,
                                      image->rgba.data(),
                                      image->rgba.size()) == JXL_DEC_SUCCESS)
        continue;
    }
    if (error != nullptr) *error = "JPEG XL decoding failed: invalid image data";
    return false;
  }
}

}  // namespace plainroot::image::internal
