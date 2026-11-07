#include "encoded_input.hpp"
#include "internal.hpp"

#include <OpenEXR/ImfChannelList.h>
#include <OpenEXR/ImfFrameBuffer.h>
#include <OpenEXR/ImfIO.h>
#include <OpenEXR/ImfInputFile.h>
#include <OpenEXR/ImfStandardAttributes.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <exception>
#include <limits>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace plainroot::image::internal {
namespace {

namespace Imf = OPENEXR_IMF_NAMESPACE;
namespace Imath = IMATH_NAMESPACE;

constexpr uint64_t kMaxOpenExrPixels = 16ULL * 1024ULL * 1024ULL;
constexpr uint64_t kMaxOpenExrPaddingPixels = 2ULL * 1024ULL * 1024ULL;
constexpr uint64_t kMaxOpenExrWorkingBytes = 512ULL * 1024ULL * 1024ULL;

class MemoryInputStream final : public Imf::IStream {
 public:
  explicit MemoryInputStream(std::span<const uint8_t> bytes)
      : Imf::IStream("plainroot-memory.exr"), bytes_(bytes) {}

  bool read(char destination[], int count) override {
    if (count < 0 || static_cast<uint64_t>(count) > bytes_.size() - position_)
      throw std::runtime_error("OpenEXR input is truncated");
    if (count != 0)
      std::memcpy(destination, bytes_.data() + position_,
                  static_cast<size_t>(count));
    position_ += static_cast<size_t>(count);
    return position_ < bytes_.size();
  }

  uint64_t tellg() override { return position_; }

  int64_t size() override { return static_cast<int64_t>(bytes_.size()); }

  void seekg(uint64_t position) override {
    if (position > bytes_.size())
      throw std::runtime_error("OpenEXR seek is outside the encoded input");
    position_ = static_cast<size_t>(position);
  }

  void clear() override {}

 private:
  std::span<const uint8_t> bytes_;
  size_t position_ = 0;
};

bool is_srgb_chromaticities(const Imf::Header& header) {
  const auto* attribute =
      header.findTypedAttribute<Imf::ChromaticitiesAttribute>("chromaticities");
  if (attribute == nullptr) return true;
  const auto& value = attribute->value();
  const auto close = [](float actual, float expected) {
    return std::abs(actual - expected) <= 0.0001F;
  };
  return close(value.red.x, 0.64F) && close(value.red.y, 0.33F) &&
         close(value.green.x, 0.30F) && close(value.green.y, 0.60F) &&
         close(value.blue.x, 0.15F) && close(value.blue.y, 0.06F) &&
         close(value.white.x, 0.3127F) && close(value.white.y, 0.3290F);
}

bool supported_channel(const Imf::Channel* channel) {
  return channel != nullptr && channel->xSampling == 1 &&
         channel->ySampling == 1 &&
         (channel->type == Imf::HALF || channel->type == Imf::FLOAT);
}

float tone_map(float value) {
  if (std::isnan(value) || value <= 0.0F) return 0.0F;
  if (std::isinf(value)) return 1.0F;
  return value / (1.0F + value);
}

uint8_t encode_srgb(float linear) {
  const float encoded = linear <= 0.0031308F
                            ? linear * 12.92F
                            : 1.055F * std::pow(linear, 1.0F / 2.4F) - 0.055F;
  return static_cast<uint8_t>(std::clamp(encoded * 255.0F + 0.5F, 0.0F,
                                         255.0F));
}

bool load_openexr_bytes(std::span<const uint8_t> encoded,
                        plainroot_image* image, std::string* error) {
  try {
    MemoryInputStream stream(encoded);
    Imf::InputFile input(stream, 1);
    const Imath::Box2i window = input.header().dataWindow();
    const int64_t width64 = static_cast<int64_t>(window.max.x) -
                            static_cast<int64_t>(window.min.x) + 1;
    const int64_t height64 = static_cast<int64_t>(window.max.y) -
                             static_cast<int64_t>(window.min.y) + 1;
    if (width64 <= 0 || height64 <= 0 ||
        width64 > kMaxImageDimension || height64 > kMaxImageDimension ||
        static_cast<uint64_t>(width64) * static_cast<uint64_t>(height64) >
            kMaxOpenExrPixels) {
      if (error != nullptr) *error = "OpenEXR dimensions are too large";
      return false;
    }
    const uint32_t width = static_cast<uint32_t>(width64);
    const uint32_t height = static_cast<uint32_t>(height64);
    const uint64_t pixel_count = static_cast<uint64_t>(width) * height;
    if (!is_srgb_chromaticities(input.header())) {
      if (error != nullptr)
        *error = "OpenEXR decoding failed: non-sRGB chromaticities are unsupported";
      return false;
    }

    const auto& channels = input.header().channels();
    const Imf::Channel* red = channels.findChannel("R");
    const Imf::Channel* green = channels.findChannel("G");
    const Imf::Channel* blue = channels.findChannel("B");
    const Imf::Channel* gray = channels.findChannel("Y");
    const Imf::Channel* alpha = channels.findChannel("A");
    const bool rgb = red != nullptr || green != nullptr || blue != nullptr;
    if ((rgb && (red == nullptr || green == nullptr || blue == nullptr)) ||
        (!rgb && gray == nullptr) || (rgb && gray != nullptr) ||
        !supported_channel(rgb ? red : gray) ||
        (rgb && (!supported_channel(green) || !supported_channel(blue))) ||
        (alpha != nullptr && !supported_channel(alpha))) {
      if (error != nullptr)
        *error = "OpenEXR decoding failed: expected flat RGB(A) or grayscale HALF/FLOAT channels";
      return false;
    }

    size_t output_size = 0;
    if (!checked_image_byte_count(width, height, "OpenEXR", &output_size,
                                  error))
      return false;

    // OpenEXR's frame buffer addresses samples using absolute data-window
    // coordinates. This profile bounds the prefix needed to keep those
    // addresses inside ordinary vector storage, including cropped windows.
    const int64_t origin = static_cast<int64_t>(window.min.y) * width +
                           static_cast<int64_t>(window.min.x);
    const int64_t prefix_signed =
        std::max<int64_t>(0, std::max(origin, static_cast<int64_t>(window.min.x)));
    const uint64_t prefix = static_cast<uint64_t>(prefix_signed);
    const uint64_t base_index = static_cast<uint64_t>(
        static_cast<int64_t>(prefix) - origin);
    const uint64_t tail = window.max.x < 0
                              ? static_cast<uint64_t>(-(static_cast<int64_t>(window.max.x)))
                              : 0;
    const uint64_t nominal_size = prefix + pixel_count + tail;
    const uint64_t extra_for_base = base_index >= nominal_size
                                        ? base_index - nominal_size + 1U
                                        : 0;
    const uint64_t padding = prefix + tail + extra_for_base;
    if (padding > kMaxOpenExrPaddingPixels) {
      if (error != nullptr)
        *error = "OpenEXR data-window origin requires excessive padding";
      return false;
    }
    const uint64_t channel_count = alpha == nullptr ? (rgb ? 3U : 1U)
                                                    : 4U;
    if (pixel_count > std::numeric_limits<uint64_t>::max() - padding ||
        channel_count * (pixel_count + padding) * sizeof(float) + output_size >
            kMaxOpenExrWorkingBytes ||
        base_index >= pixel_count + padding) {
      if (error != nullptr)
        *error = "OpenEXR decoded working set exceeds 512 MiB";
      return false;
    }

    const size_t storage_size = static_cast<size_t>(pixel_count + padding);
    std::vector<float> r(storage_size, 0.0F);
    std::vector<float> g(rgb ? storage_size : 0, 0.0F);
    std::vector<float> b(rgb ? storage_size : 0, 0.0F);
    std::vector<float> a(alpha != nullptr ? storage_size : 0, 1.0F);
    char* base_r = reinterpret_cast<char*>(r.data() + base_index);
    const size_t x_stride = sizeof(float);
    const size_t y_stride = static_cast<size_t>(width) * sizeof(float);
    Imf::FrameBuffer frame_buffer;
    frame_buffer.insert(rgb ? "R" : "Y",
                        Imf::Slice(Imf::FLOAT, base_r, x_stride, y_stride));
    if (rgb) {
      frame_buffer.insert("G", Imf::Slice(
                                   Imf::FLOAT,
                                   reinterpret_cast<char*>(g.data() + base_index),
                                   x_stride, y_stride));
      frame_buffer.insert("B", Imf::Slice(
                                   Imf::FLOAT,
                                   reinterpret_cast<char*>(b.data() + base_index),
                                   x_stride, y_stride));
    }
    if (alpha != nullptr)
      frame_buffer.insert("A", Imf::Slice(
                                   Imf::FLOAT,
                                   reinterpret_cast<char*>(a.data() + base_index),
                                   x_stride, y_stride));
    input.setFrameBuffer(frame_buffer);
    input.readPixels(window.min.y, window.max.y);

    image->rgba.resize(output_size);
    for (size_t i = 0; i < static_cast<size_t>(pixel_count); ++i) {
      const size_t destination = i * 4U;
      const float raw_green = rgb ? g[prefix + i] : r[prefix + i];
      const float raw_blue = rgb ? b[prefix + i] : r[prefix + i];
      float raw_alpha = alpha == nullptr ? 1.0F : a[prefix + i];
      if (std::isnan(raw_alpha)) raw_alpha = 0.0F;
      const float alpha_value = std::clamp(raw_alpha, 0.0F, 1.0F);
      // OpenEXR's channel convention is premultiplied. Convert to the
      // straight-alpha contract while preserving nonzero color at alpha 0,
      // which OpenEXR permits for emissive pixels.
      const float inverse_alpha = raw_alpha > 0.0F ? 1.0F / raw_alpha : 1.0F;
      const float red_value = tone_map(r[prefix + i] * inverse_alpha);
      const float green_value = tone_map(raw_green * inverse_alpha);
      const float blue_value = tone_map(raw_blue * inverse_alpha);
      image->rgba[destination] = encode_srgb(red_value);
      image->rgba[destination + 1U] = encode_srgb(green_value);
      image->rgba[destination + 2U] = encode_srgb(blue_value);
      image->rgba[destination + 3U] = static_cast<uint8_t>(
          alpha_value * 255.0F + 0.5F);
    }
    image->width = width;
    image->height = height;
    return true;
  } catch (const std::bad_alloc&) {
    throw;
  } catch (const std::exception& exception) {
    if (error != nullptr)
      *error = std::string("OpenEXR decoding failed: ") + exception.what();
    return false;
  } catch (...) {
    if (error != nullptr) *error = "OpenEXR decoding failed: unknown error";
    return false;
  }
}

}  // namespace

bool load_openexr(plainroot_core_stream_reader* reader,
                  plainroot_image* image, std::string* error) {
  std::vector<uint8_t> encoded;
  if (!read_encoded_input(reader, &encoded, "OpenEXR", error)) return false;
  if (encoded.empty()) {
    if (error != nullptr) *error = "OpenEXR decoding failed: empty input";
    return false;
  }
  return load_openexr_bytes(encoded, image, error);
}

}  // namespace plainroot::image::internal
