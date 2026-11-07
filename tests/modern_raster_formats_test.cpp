#include "test_support.hpp"

#include <avif/avif.h>
#include <libheif/heif.h>
#include <openjpeg.h>
#include <OpenEXR/ImfChannelList.h>
#include <OpenEXR/ImfFrameBuffer.h>
#include <OpenEXR/ImfHeader.h>
#include <OpenEXR/ImfOutputFile.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

using namespace image_test;

namespace {

namespace Imf = OPENEXR_IMF_NAMESPACE;

class MemoryOutputStream final : public Imf::OStream {
 public:
  explicit MemoryOutputStream(std::vector<uint8_t>* bytes)
      : Imf::OStream("plainroot-test.exr"), bytes_(bytes) {}

  void write(const char source[], int count) override {
    if (bytes_ == nullptr || count < 0 ||
        static_cast<uint64_t>(count) >
            std::numeric_limits<size_t>::max() - position_)
      throw std::runtime_error("invalid OpenEXR test output write");
    const size_t end = position_ + static_cast<size_t>(count);
    if (end > 16U * 1024U * 1024U)
      throw std::runtime_error("OpenEXR fixture exceeded test limit");
    if (end > bytes_->size()) bytes_->resize(end);
    if (count != 0)
      std::memcpy(bytes_->data() + position_, source,
                  static_cast<size_t>(count));
    position_ = end;
  }

  uint64_t tellp() override { return position_; }

  void seekp(uint64_t position) override {
    if (bytes_ == nullptr || position > 16U * 1024U * 1024U)
      throw std::runtime_error("invalid OpenEXR test output seek");
    position_ = static_cast<size_t>(position);
    if (position_ > bytes_->size()) bytes_->resize(position_);
  }

 private:
  std::vector<uint8_t>* bytes_;
  size_t position_ = 0;
};

std::vector<uint8_t> encode_openexr() {
  constexpr int width = 16;
  constexpr int height = 8;
  Imf::Header header(width, height);
  header.channels().insert("R", Imf::Channel(Imf::FLOAT));
  header.channels().insert("G", Imf::Channel(Imf::FLOAT));
  header.channels().insert("B", Imf::Channel(Imf::FLOAT));
  header.channels().insert("A", Imf::Channel(Imf::FLOAT));
  std::vector<float> red(static_cast<size_t>(width) * height);
  std::vector<float> green(red.size());
  std::vector<float> blue(red.size(), 0.25F);
  std::vector<float> alpha(red.size(), 0.5F);
  blue[0] = 2.0F;
  alpha[0] = 0.0F;
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      const size_t index = static_cast<size_t>(y) *
                               static_cast<size_t>(width) +
                           static_cast<size_t>(x);
      red[index] = x < width / 2 ? 2.0F : 0.0F;
      green[index] = x < width / 2 ? 0.0F : 0.5F;
    }
  }

  std::vector<uint8_t> bytes;
  MemoryOutputStream stream(&bytes);
  Imf::OutputFile output(stream, header, 1);
  Imf::FrameBuffer frame_buffer;
  frame_buffer.insert("R", Imf::Slice(Imf::FLOAT,
                                       reinterpret_cast<char*>(red.data()),
                                       sizeof(float), sizeof(float) * width));
  frame_buffer.insert("G", Imf::Slice(Imf::FLOAT,
                                       reinterpret_cast<char*>(green.data()),
                                       sizeof(float), sizeof(float) * width));
  frame_buffer.insert("B", Imf::Slice(Imf::FLOAT,
                                       reinterpret_cast<char*>(blue.data()),
                                       sizeof(float), sizeof(float) * width));
  frame_buffer.insert("A", Imf::Slice(Imf::FLOAT,
                                       reinterpret_cast<char*>(alpha.data()),
                                       sizeof(float), sizeof(float) * width));
  output.setFrameBuffer(frame_buffer);
  output.writePixels(height);
  return bytes;
}

std::vector<uint8_t> encode_openexr_gray_alpha() {
  constexpr int width = 2;
  constexpr int height = 1;
  Imf::Header header(width, height);
  header.channels().insert("Y", Imf::Channel(Imf::FLOAT));
  header.channels().insert("A", Imf::Channel(Imf::FLOAT));
  std::array<float, width> gray{0.25F, 0.5F};
  std::array<float, width> alpha{0.5F, 1.0F};

  std::vector<uint8_t> bytes;
  MemoryOutputStream stream(&bytes);
  Imf::OutputFile output(stream, header, 1);
  Imf::FrameBuffer frame_buffer;
  frame_buffer.insert("Y", Imf::Slice(Imf::FLOAT,
                                       reinterpret_cast<char*>(gray.data()),
                                       sizeof(float), sizeof(float) * width));
  frame_buffer.insert("A", Imf::Slice(Imf::FLOAT,
                                       reinterpret_cast<char*>(alpha.data()),
                                       sizeof(float), sizeof(float) * width));
  output.setFrameBuffer(frame_buffer);
  output.writePixels(height);
  return bytes;
}

std::vector<uint8_t> encode_openexr_offset_window() {
  constexpr int width = 2;
  constexpr int height = 1;
  Imf::Header header(width, height);
  const IMATH_NAMESPACE::Box2i window(IMATH_NAMESPACE::V2i(-2, -1),
                                      IMATH_NAMESPACE::V2i(-1, -1));
  header.displayWindow() = window;
  header.dataWindow() = window;
  header.channels().insert("R", Imf::Channel(Imf::FLOAT));
  header.channels().insert("G", Imf::Channel(Imf::FLOAT));
  header.channels().insert("B", Imf::Channel(Imf::FLOAT));
  std::array<float, 6> red{2.0F, 0.0F};
  std::array<float, 6> green{0.0F, 2.0F};
  std::array<float, 6> blue{};

  std::vector<uint8_t> bytes;
  MemoryOutputStream stream(&bytes);
  Imf::OutputFile output(stream, header, 1);
  Imf::FrameBuffer frame_buffer;
  auto* red_base = reinterpret_cast<char*>(red.data() + 4);
  auto* green_base = reinterpret_cast<char*>(green.data() + 4);
  auto* blue_base = reinterpret_cast<char*>(blue.data() + 4);
  frame_buffer.insert("R", Imf::Slice(Imf::FLOAT,
                                       red_base,
                                       sizeof(float), sizeof(float) * width));
  frame_buffer.insert("G", Imf::Slice(Imf::FLOAT,
                                       green_base,
                                       sizeof(float), sizeof(float) * width));
  frame_buffer.insert("B", Imf::Slice(Imf::FLOAT,
                                       blue_base,
                                       sizeof(float), sizeof(float) * width));
  output.setFrameBuffer(frame_buffer);
  output.writePixels(height);
  return bytes;
}

bool verify_openexr(const plainroot::image::Image& image) {
  if (!image.valid() || image.width() != 16 || image.height() != 8)
    return false;
  const size_t red = (4U * 16U + 3U) * 4U;
  const size_t green = (4U * 16U + 12U) * 4U;
  return image.rgba()[red] > 225 && image.rgba()[red + 1U] < 10 &&
         image.rgba()[red + 2U] > 150 && image.rgba()[red + 3U] >= 127 &&
         image.rgba()[red + 3U] <= 128 && image.rgba()[green] < 10 &&
         image.rgba()[green + 1U] > 180 && image.rgba()[green + 2U] > 150 &&
         image.rgba()[green + 3U] >= 127 && image.rgba()[green + 3U] <= 128;
}

bool verify_openexr_zero_alpha_emission(const plainroot::image::Image& image) {
  const auto* pixels = image.rgba();
  return image.byte_count() >= 4 && pixels[0] > 200 && pixels[2] > 200 &&
         pixels[3] == 0;
}

bool test_openexr_bytes(const std::vector<uint8_t>& encoded) {
  plainroot::core::stream::Reader reader;
  if (!check(plainroot::core::stream::Reader::open_memory(as_bytes(encoded),
                                                          reader) ==
                 PLAINROOT_CORE_STREAM_OK,
             "could not create OpenEXR input reader"))
    return false;
  plainroot::image::Image image;
  std::string error;
  if (!check(plainroot::image::Image::load_reader(
                 reader, plainroot::image::Format::openexr, &image, &error),
             error.c_str()))
    return false;
  return check(verify_openexr(image),
               "OpenEXR tone mapping, alpha, or row order is incorrect") &&
         check(verify_openexr_zero_alpha_emission(image),
               "OpenEXR zero-alpha color information was discarded");
}

bool test_openexr_gray_alpha() {
  const auto encoded = encode_openexr_gray_alpha();
  if (!check(!encoded.empty(), "could not encode OpenEXR gray-alpha fixture"))
    return false;
  plainroot::core::stream::Reader reader;
  if (!check(plainroot::core::stream::Reader::open_memory(as_bytes(encoded),
                                                          reader) ==
                 PLAINROOT_CORE_STREAM_OK,
             "could not create OpenEXR gray-alpha input reader"))
    return false;
  plainroot::image::Image image;
  std::string error;
  if (!check(plainroot::image::Image::load_reader(
                 reader, plainroot::image::Format::openexr, &image, &error),
             error.c_str()))
    return false;
  const auto* pixels = image.rgba();
  return check(image.width() == 2 && image.height() == 1 &&
                   image.byte_count() == 8 && pixels[0] == pixels[1] &&
                   pixels[1] == pixels[2] && pixels[3] == 128 &&
                   pixels[4] == pixels[5] && pixels[5] == pixels[6] &&
                   pixels[7] == 255,
               "OpenEXR grayscale alpha did not convert to straight RGBA8");
}

bool test_openexr_offset_window() {
  const auto encoded = encode_openexr_offset_window();
  if (!check(!encoded.empty(), "could not encode offset OpenEXR fixture"))
    return false;
  plainroot::core::stream::Reader reader;
  if (!check(plainroot::core::stream::Reader::open_memory(as_bytes(encoded),
                                                          reader) ==
                 PLAINROOT_CORE_STREAM_OK,
             "could not create offset OpenEXR input reader"))
    return false;
  plainroot::image::Image image;
  std::string error;
  if (!check(plainroot::image::Image::load_reader(
                 reader, plainroot::image::Format::openexr, &image, &error),
             error.c_str()))
    return false;
  const auto* pixels = image.rgba();
  return check(image.width() == 2 && image.height() == 1 &&
                   pixels[0] > 200 && pixels[1] < 10 &&
                   pixels[4] < 10 && pixels[5] > 200,
               "OpenEXR negative data-window origin mapped pixels incorrectly");
}

bool test_openexr_file(const std::vector<uint8_t>& encoded) {
  char directory_template[] = "/tmp/plainroot-image-exr-XXXXXX";
  char* directory_name = mkdtemp(directory_template);
  if (!check(directory_name != nullptr,
             "could not create OpenEXR test directory"))
    return false;
  const std::filesystem::path directory(directory_name);
  const std::filesystem::path path = directory / "fixture.exr";
  const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC,
                      0600);
  if (fd < 0) {
    std::filesystem::remove_all(directory);
    return check(false, "could not create OpenEXR file fixture");
  }
  const bool written = write_all(fd, encoded.data(), encoded.size());
  const bool closed = close(fd) == 0;
  plainroot::image::Image image;
  std::string error;
  const bool loaded = written && closed &&
                      plainroot::image::Image::load_file(path.native(), &image,
                                                        &error);
  std::filesystem::remove_all(directory);
  return check(loaded, error.c_str()) &&
         check(verify_openexr(image),
               "OpenEXR file loader returned unexpected pixels");
}

bool test_camera_raw_file_extension() {
  char directory_template[] = "/tmp/plainroot-image-raw-XXXXXX";
  char* directory_name = mkdtemp(directory_template);
  if (!check(directory_name != nullptr,
             "could not create Camera RAW test directory"))
    return false;
  const std::filesystem::path directory(directory_name);
  constexpr std::array extensions{
      ".3fr", ".arw", ".bay", ".cap", ".crw", ".cr2", ".cr3", ".crn",
      ".dcr", ".dng", ".erf", ".fff", ".gpr", ".iiq", ".k25", ".kdc",
      ".mdc", ".mef", ".mos", ".mrw", ".nef", ".nrw", ".orf", ".pef",
      ".ptx", ".raf",
      ".raw", ".rwl", ".rw2", ".sr2", ".srf", ".srw", ".sti", ".x3f",
  };
  const std::array<uint8_t, 32> malformed{};
  bool valid = true;
  for (const char* extension : extensions) {
    const std::filesystem::path path =
        directory / (std::string("fixture") + extension);
    const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC,
                        0600);
    if (fd < 0) {
      valid = check(false, "could not create Camera RAW file fixture");
      break;
    }
    const bool written = write_all(fd, malformed.data(), malformed.size());
    const bool closed = close(fd) == 0;
    plainroot::image::Image image;
    std::string error;
    const bool loaded = written && closed &&
                        plainroot::image::Image::load_file(path.native(),
                                                          &image, &error);
    if (!check(!loaded && !image.valid() &&
                   error.find("Camera RAW decoding failed") !=
                       std::string::npos,
               (std::string("RAW suffix did not select LibRaw: ") + extension)
                   .c_str())) {
      valid = false;
      break;
    }
  }
  std::filesystem::remove_all(directory);
  return valid;
}

std::vector<uint8_t> encode_avif() {
  constexpr uint32_t width = 16;
  constexpr uint32_t height = 8;
  avifImage* image = avifImageCreate(width, height, 8, AVIF_PIXEL_FORMAT_YUV444);
  if (image == nullptr) return {};
  image->colorPrimaries = AVIF_COLOR_PRIMARIES_BT709;
  image->transferCharacteristics = AVIF_TRANSFER_CHARACTERISTICS_SRGB;
  image->matrixCoefficients = AVIF_MATRIX_COEFFICIENTS_BT709;
  if (avifImageAllocatePlanes(image, AVIF_PLANES_ALL) != AVIF_RESULT_OK) {
    avifImageDestroy(image);
    return {};
  }
  std::vector<uint8_t> rgba(static_cast<size_t>(width) * height * 4U);
  for (uint32_t y = 0; y < height; ++y) {
    for (uint32_t x = 0; x < width; ++x) {
      const size_t offset = (static_cast<size_t>(y) * width + x) * 4U;
      rgba[offset] = x < width / 2U ? 255 : 0;
      rgba[offset + 1U] = x < width / 2U ? 0 : 255;
      rgba[offset + 2U] = 0;
      rgba[offset + 3U] = 255;
    }
  }
  avifRGBImage rgb{};
  avifRGBImageSetDefaults(&rgb, image);
  rgb.format = AVIF_RGB_FORMAT_RGBA;
  rgb.depth = 8;
  rgb.pixels = rgba.data();
  rgb.rowBytes = width * 4U;
  const auto converted = avifImageRGBToYUV(image, &rgb);
  avifEncoder* encoder = avifEncoderCreate();
  avifRWData output = AVIF_DATA_EMPTY;
  bool valid = converted == AVIF_RESULT_OK && encoder != nullptr;
  if (valid) {
    encoder->maxThreads = 1;
    encoder->speed = AVIF_SPEED_FASTEST;
    encoder->quality = AVIF_QUALITY_BEST;
    encoder->qualityAlpha = AVIF_QUALITY_BEST;
    valid = avifEncoderWrite(encoder, image, &output) == AVIF_RESULT_OK;
  }
  std::vector<uint8_t> encoded;
  if (valid) encoded.assign(output.data, output.data + output.size);
  avifRWDataFree(&output);
  if (encoder != nullptr) avifEncoderDestroy(encoder);
  avifImageDestroy(image);
  return encoded;
}

std::vector<uint8_t> avif_with_generic_major_brand(
    std::vector<uint8_t> encoded) {
  if (encoded.size() < 20 ||
      std::memcmp(encoded.data() + 4, "ftyp", 4) != 0)
    return {};
  const uint32_t box_size =
      (static_cast<uint32_t>(encoded[0]) << 24U) |
      (static_cast<uint32_t>(encoded[1]) << 16U) |
      (static_cast<uint32_t>(encoded[2]) << 8U) | encoded[3];
  if (box_size < 20 || box_size > encoded.size()) return {};
  bool has_avif_compatible_brand = false;
  for (size_t offset = 16; offset + 4U <= box_size; offset += 4U) {
    if (std::memcmp(encoded.data() + offset, "avif", 4) == 0 ||
        std::memcmp(encoded.data() + offset, "avis", 4) == 0) {
      has_avif_compatible_brand = true;
      break;
    }
  }
  if (!has_avif_compatible_brand) {
    bool replaced_brand = false;
    for (size_t offset = 16; offset + 4U <= box_size; offset += 4U) {
      if (std::memcmp(encoded.data() + offset, "mif1", 4) == 0 ||
          std::memcmp(encoded.data() + offset, "miaf", 4) == 0) {
        std::memcpy(encoded.data() + offset, "avif", 4);
        replaced_brand = true;
        break;
      }
    }
    if (!replaced_brand) return {};
  }
  std::memcpy(encoded.data() + 8, "mif1", 4);
  return encoded;
}

struct HeifBytes {
  std::vector<uint8_t> data;
};

heif_error heif_write(heif_context*, const void* data, size_t size,
                      void* userdata) {
  auto* bytes = static_cast<HeifBytes*>(userdata);
  if (bytes == nullptr || (size != 0 && data == nullptr))
    return {heif_error_Encoding_error, heif_suberror_Unspecified,
            "invalid test writer input"};
  const auto* first = static_cast<const uint8_t*>(data);
  bytes->data.insert(bytes->data.end(), first, first + size);
  return {heif_error_Ok, heif_suberror_Unspecified, nullptr};
}

std::vector<uint8_t> encode_heif() {
  const heif_encoder_descriptor* descriptors[4]{};
  const int encoder_count = heif_get_encoder_descriptors(
      heif_compression_HEVC, nullptr, descriptors,
      static_cast<int>(std::size(descriptors)));
  if (encoder_count <= 0) return {};
  heif_context* context = heif_context_alloc();
  heif_image* image = nullptr;
  heif_encoder* encoder = nullptr;
  heif_image_handle* handle = nullptr;
  if (context == nullptr ||
      heif_image_create(16, 8, heif_colorspace_RGB,
                        heif_chroma_interleaved_RGBA, &image)
              .code != heif_error_Ok ||
      heif_image_add_plane(image, heif_channel_interleaved, 16, 8, 8)
              .code != heif_error_Ok ||
      heif_context_get_encoder(context, descriptors[0], &encoder)
              .code != heif_error_Ok) {
    if (handle != nullptr) heif_image_handle_release(handle);
    if (encoder != nullptr) heif_encoder_release(encoder);
    if (image != nullptr) heif_image_release(image);
    if (context != nullptr) heif_context_free(context);
    return {};
  }
  size_t stride = 0;
  uint8_t* pixels = heif_image_get_plane2(image, heif_channel_interleaved,
                                          &stride);
  if (pixels == nullptr || stride < 16U * 4U) {
    heif_encoder_release(encoder);
    heif_image_release(image);
    heif_context_free(context);
    return {};
  }
  for (uint32_t y = 0; y < 8; ++y) {
    for (uint32_t x = 0; x < 16; ++x) {
      const size_t offset = static_cast<size_t>(y) * stride + x * 4U;
      pixels[offset] = x < 8 ? 255 : 0;
      pixels[offset + 1U] = x < 8 ? 0 : 255;
      pixels[offset + 2U] = 0;
      pixels[offset + 3U] = 255;
    }
  }
  bool valid = heif_encoder_set_lossy_quality(encoder, 100).code ==
               heif_error_Ok;
  if (valid)
    valid = heif_context_encode_image(context, image, encoder, nullptr,
                                      &handle).code == heif_error_Ok;
  HeifBytes output;
  heif_writer writer{1, heif_write};
  if (valid)
    valid = heif_context_write(context, &writer, &output).code == heif_error_Ok;
  if (handle != nullptr) heif_image_handle_release(handle);
  heif_encoder_release(encoder);
  heif_image_release(image);
  heif_context_free(context);
  return valid ? output.data : std::vector<uint8_t>{};
}

struct Jp2Output {
  std::vector<uint8_t> data;
  size_t position = 0;
};

OPJ_SIZE_T jp2_write(void* source, OPJ_SIZE_T size, void* user_data) {
  auto* output = static_cast<Jp2Output*>(user_data);
  if (output == nullptr || source == nullptr ||
      size > std::numeric_limits<size_t>::max() - output->position)
    return static_cast<OPJ_SIZE_T>(-1);
  const size_t end = output->position + size;
  if (end > output->data.size()) output->data.resize(end);
  std::memcpy(output->data.data() + output->position, source, size);
  output->position = end;
  return size;
}

OPJ_OFF_T jp2_write_skip(OPJ_OFF_T amount, void* user_data) {
  auto* output = static_cast<Jp2Output*>(user_data);
  if (output == nullptr || amount < 0 ||
      static_cast<uint64_t>(amount) >
          std::numeric_limits<size_t>::max() - output->position)
    return static_cast<OPJ_OFF_T>(-1);
  output->position += static_cast<size_t>(amount);
  if (output->position > output->data.size())
    output->data.resize(output->position);
  return amount;
}

OPJ_BOOL jp2_write_seek(OPJ_OFF_T position, void* user_data) {
  auto* output = static_cast<Jp2Output*>(user_data);
  if (output == nullptr || position < 0 ||
      static_cast<uint64_t>(position) >
          std::numeric_limits<size_t>::max())
    return OPJ_FALSE;
  output->position = static_cast<size_t>(position);
  if (output->position > output->data.size())
    output->data.resize(output->position);
  return OPJ_TRUE;
}

void jp2_message(const char*, void*) {}

std::vector<uint8_t> encode_jpeg2000(bool jp2) {
  constexpr uint32_t width = 16;
  constexpr uint32_t height = 8;
  std::array<opj_image_cmptparm_t, 3> component_parameters{};
  for (auto& component : component_parameters) {
    component.dx = 1;
    component.dy = 1;
    component.w = width;
    component.h = height;
    component.prec = 8;
    component.sgnd = 0;
  }
  opj_image_t* image =
      opj_image_create(3, component_parameters.data(), OPJ_CLRSPC_SRGB);
  if (image == nullptr) return {};
  image->x1 = width;
  image->y1 = height;
  for (uint32_t y = 0; y < height; ++y) {
    for (uint32_t x = 0; x < width; ++x) {
      const size_t offset = static_cast<size_t>(y) * width + x;
      image->comps[0].data[offset] = x < width / 2U ? 255 : 0;
      image->comps[1].data[offset] = x < width / 2U ? 0 : 255;
      image->comps[2].data[offset] = 0;
    }
  }

  const OPJ_CODEC_FORMAT format = jp2 ? OPJ_CODEC_JP2 : OPJ_CODEC_J2K;
  opj_codec_t* codec = opj_create_compress(format);
  if (codec == nullptr) {
    opj_image_destroy(image);
    return {};
  }
  opj_set_error_handler(codec, jp2_message, nullptr);
  opj_set_warning_handler(codec, jp2_message, nullptr);
  opj_cparameters_t parameters{};
  opj_set_default_encoder_parameters(&parameters);
  parameters.numresolution = 3;
  parameters.tcp_numlayers = 1;
  parameters.tcp_rates[0] = 0;
  parameters.cp_disto_alloc = 1;
  bool valid = opj_setup_encoder(codec, &parameters, image) == OPJ_TRUE;
  opj_stream_t* stream =
      opj_stream_create(64U * 1024U, OPJ_STREAM_WRITE);
  Jp2Output output;
  if (stream == nullptr) valid = false;
  if (valid) {
    opj_stream_set_user_data(stream, &output, nullptr);
    opj_stream_set_write_function(stream, jp2_write);
    opj_stream_set_skip_function(stream, jp2_write_skip);
    opj_stream_set_seek_function(stream, jp2_write_seek);
    valid = opj_start_compress(codec, image, stream) == OPJ_TRUE &&
            opj_encode(codec, stream) == OPJ_TRUE &&
            opj_end_compress(codec, stream) == OPJ_TRUE;
  }
  if (stream != nullptr) opj_stream_destroy(stream);
  opj_destroy_codec(codec);
  opj_image_destroy(image);
  return valid ? output.data : std::vector<uint8_t>{};
}

bool verify_lossy_red_green(const plainroot::image::Image& image) {
  if (!image.valid() || image.width() != 16 || image.height() != 8)
    return false;
  const size_t red = (4U * 16U + 3U) * 4U;
  const size_t green = (4U * 16U + 12U) * 4U;
  const bool valid = image.rgba()[red] > 170 && image.rgba()[red + 1U] < 80 &&
                     image.rgba()[red + 2U] < 80 && image.rgba()[red + 3U] > 240 &&
                     image.rgba()[green] < 80 && image.rgba()[green + 1U] > 170 &&
                     image.rgba()[green + 2U] < 80 && image.rgba()[green + 3U] > 240;
  if (!valid)
    std::fprintf(stderr, "modern pixels: %u,%u,%u,%u %u,%u,%u,%u\n",
                 image.rgba()[red], image.rgba()[red + 1U],
                 image.rgba()[red + 2U], image.rgba()[red + 3U],
                 image.rgba()[green], image.rgba()[green + 1U],
                 image.rgba()[green + 2U], image.rgba()[green + 3U]);
  return valid;
}

bool test_format_bytes(const std::vector<uint8_t>& encoded,
                       plainroot::image::Format format,
                       bool seekable = false) {
  plainroot::core::stream::Reader reader;
  if (!check(plainroot::core::stream::Reader::open_memory(as_bytes(encoded),
                                                          reader) ==
                 PLAINROOT_CORE_STREAM_OK,
             "could not create modern-format input reader"))
    return false;
  plainroot::image::Image image;
  std::string error;
  const bool loaded = seekable
                          ? plainroot::image::Image::load_seekable_reader(
                                reader, format, &image, &error)
                          : plainroot::image::Image::load_reader(
                                reader, format, &image, &error);
  if (!loaded) return check(false, error.c_str());
  const bool pixels_valid = verify_lossy_red_green(image);
  if (!pixels_valid)
    std::fprintf(stderr, "modern format value: %u\n",
                 static_cast<unsigned>(format));
  return check(pixels_valid,
               "modern image decoder returned unexpected pixels");
}

bool test_file_loader(const std::vector<uint8_t>& encoded,
                      const char* extension) {
  char directory_template[] = "/tmp/plainroot-image-modern-XXXXXX";
  char* directory_name = mkdtemp(directory_template);
  if (!check(directory_name != nullptr,
             "could not create modern image test directory"))
    return false;
  const std::filesystem::path directory(directory_name);
  const std::filesystem::path path =
      directory / (std::string("fixture") + extension);
  const int fd =
      open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
  if (fd < 0) {
    std::filesystem::remove_all(directory);
    return check(false, "could not create modern-format image fixture");
  }
  const bool written = write_all(fd, encoded.data(), encoded.size());
  const bool closed = close(fd) == 0;
  plainroot::image::Image image;
  std::string error;
  const bool loaded = written && closed &&
                      plainroot::image::Image::load_file(path.native(), &image,
                                                        &error);
  std::filesystem::remove_all(directory);
  return check(loaded, error.c_str()) &&
         check(verify_lossy_red_green(image),
               "file loader selected the wrong modern image decoder");
}

}  // namespace

bool test_modern_raster_formats() {
  const auto avif = encode_avif();
  if (!avif.empty() &&
      (!test_format_bytes(avif, plainroot::image::Format::avif) ||
       !test_file_loader(avif, ".avif")))
    return false;
  const auto generic_major_avif = avif_with_generic_major_brand(avif);
  if (!avif.empty() &&
      (!check(!generic_major_avif.empty(),
              "could not build AVIF compatible-brand fixture") ||
       !test_file_loader(generic_major_avif, ".avif")))
    return false;
  if (avif.empty())
    std::fprintf(stderr,
                 "plainroot-image: AVIF encoder unavailable; decode fixture skipped\n");

  const auto heif = encode_heif();
  if (!heif.empty() &&
      (!test_format_bytes(heif, plainroot::image::Format::heif) ||
       !test_file_loader(heif, ".heic")))
    return false;
  if (heif.empty())
    std::fprintf(stderr,
                 "plainroot-image: HEVC encoder unavailable; decode fixture skipped\n");

  const auto jp2 = encode_jpeg2000(true);
  if (!check(!jp2.empty(), "could not encode JPEG 2000 JP2 fixture") ||
      !test_format_bytes(jp2, plainroot::image::Format::jpeg_2000) ||
      !test_file_loader(jp2, ".jp2") ||
      !test_rejects_truncated(jp2, plainroot::image::Format::jpeg_2000))
    return false;
  const auto j2k = encode_jpeg2000(false);
  if (!check(!j2k.empty(), "could not encode JPEG 2000 codestream fixture") ||
      !test_format_bytes(j2k, plainroot::image::Format::jpeg_2000))
    return false;

  const auto exr = encode_openexr();
  if (!check(!exr.empty(), "could not encode OpenEXR fixture") ||
      !test_openexr_bytes(exr) || !test_openexr_file(exr) ||
      !test_openexr_gray_alpha() ||
      !test_openexr_offset_window() ||
      !test_rejects_truncated(exr, plainroot::image::Format::openexr) ||
      !test_c_api_rejects(std::vector<uint8_t>(32, 0),
                          PLAINROOT_IMAGE_FORMAT_CAMERA_RAW,
                          PLAINROOT_IMAGE_RESULT_DECODE_ERROR))
    return false;
  if (!test_camera_raw_file_extension()) return false;
  return true;
}
