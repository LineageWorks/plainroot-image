#include "internal.hpp"

#include <librsvg/rsvg.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace plainroot::image::internal {

namespace {

constexpr size_t kMaxSvgSourceBytes = 16U * 1024U * 1024U;

struct SvgHandleDeleter {
  void operator()(RsvgHandle* handle) const noexcept {
    if (handle != nullptr) g_object_unref(handle);
  }
};

struct CairoSurfaceDeleter {
  void operator()(cairo_surface_t* surface) const noexcept {
    if (surface != nullptr) cairo_surface_destroy(surface);
  }
};

struct CairoContextDeleter {
  void operator()(cairo_t* context) const noexcept {
    if (context != nullptr) cairo_destroy(context);
  }
};

bool read_svg(plainroot_core_stream_reader* reader,
              std::vector<uint8_t>* data, std::string* error) {
  if (reader == nullptr || data == nullptr) {
    if (error != nullptr) *error = "SVG input or output is null";
    return false;
  }

  std::array<uint8_t, 8192> buffer{};
  while (true) {
    size_t count = 0;
    int32_t native_error = 0;
    const auto result = plainroot_core_stream_reader_read_v1(
        reader, buffer.data(), buffer.size(), &count, &native_error);
    if (result == PLAINROOT_CORE_STREAM_END_OF_STREAM) break;
    if (result != PLAINROOT_CORE_STREAM_OK || count == 0 ||
        count > buffer.size()) {
      if (error != nullptr) *error = "unable to read SVG image stream";
      return false;
    }
    if (count > kMaxSvgSourceBytes - data->size()) {
      if (error != nullptr) *error = "SVG source is too large";
      return false;
    }
    data->insert(data->end(), buffer.begin(), buffer.begin() + count);
  }
  if (data->empty()) {
    if (error != nullptr) *error = "SVG source is empty";
    return false;
  }
  return true;
}

bool svg_natural_size(RsvgHandle* handle, uint32_t* width, uint32_t* height,
                      std::string* error) {
  double width_px = 0.0;
  double height_px = 0.0;
  if (!rsvg_handle_get_intrinsic_size_in_pixels(handle, &width_px,
                                                 &height_px)) {
    gboolean has_viewbox = FALSE;
    RsvgRectangle viewbox{};
    rsvg_handle_get_intrinsic_dimensions(handle, nullptr, nullptr, nullptr,
                                         nullptr, &has_viewbox, &viewbox);
    if (!has_viewbox || !std::isfinite(viewbox.width) ||
        !std::isfinite(viewbox.height) || viewbox.width <= 0.0 ||
        viewbox.height <= 0.0) {
      if (error != nullptr)
        *error = "SVG needs a positive intrinsic size or viewBox";
      return false;
    }
    width_px = viewbox.width;
    height_px = viewbox.height;
  }

  if (!std::isfinite(width_px) || !std::isfinite(height_px) ||
      width_px <= 0.0 || height_px <= 0.0 ||
      width_px > static_cast<double>(kMaxImageDimension) ||
      height_px > static_cast<double>(kMaxImageDimension)) {
    if (error != nullptr) *error = "SVG dimensions are too large";
    return false;
  }
  *width = static_cast<uint32_t>(std::ceil(width_px));
  *height = static_cast<uint32_t>(std::ceil(height_px));
  size_t ignored_bytes = 0;
  return checked_image_byte_count(*width, *height, "SVG", &ignored_bytes,
                                  error);
}

uint8_t unpremultiply(uint8_t channel, uint8_t alpha) {
  if (alpha == 0) return 0;
  const unsigned value =
      (static_cast<unsigned>(channel) * 255U + alpha / 2U) / alpha;
  return static_cast<uint8_t>(std::min(value, 255U));
}

}  // namespace

bool load_svg(plainroot_core_stream_reader* reader, plainroot_image* image,
              uint32_t target_width_px, uint32_t target_height_px,
              std::string* error) {
  if (reader == nullptr || image == nullptr) {
    if (error != nullptr) *error = "SVG input or output is null";
    return false;
  }

  std::vector<uint8_t> source;
  if (!read_svg(reader, &source, error)) return false;

  GError* parse_error = nullptr;
  std::unique_ptr<RsvgHandle, SvgHandleDeleter> handle(
      rsvg_handle_new_from_data(source.data(), source.size(), &parse_error));
  if (!handle) {
    if (error != nullptr) {
      *error = parse_error == nullptr || parse_error->message == nullptr
                   ? "SVG parsing failed"
                   : "SVG parsing failed: " + std::string(parse_error->message);
    }
    if (parse_error != nullptr) g_error_free(parse_error);
    return false;
  }
  if (parse_error != nullptr) g_error_free(parse_error);
  rsvg_handle_set_dpi(handle.get(), 96.0);

  uint32_t width = target_width_px;
  uint32_t height = target_height_px;
  if (width == 0 && height == 0) {
    if (!svg_natural_size(handle.get(), &width, &height, error)) return false;
  } else if (width == 0 || height == 0) {
    if (error != nullptr)
      *error = "SVG target width and height must both be set";
    return false;
  }

  size_t byte_count = 0;
  if (!checked_image_byte_count(width, height, "SVG", &byte_count, error))
    return false;

  std::unique_ptr<cairo_surface_t, CairoSurfaceDeleter> surface(
      cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
                                 static_cast<int>(width),
                                 static_cast<int>(height)));
  if (cairo_surface_status(surface.get()) != CAIRO_STATUS_SUCCESS) {
    if (error != nullptr) *error = "unable to allocate SVG render surface";
    return false;
  }
  std::unique_ptr<cairo_t, CairoContextDeleter> context(
      cairo_create(surface.get()));
  if (cairo_status(context.get()) != CAIRO_STATUS_SUCCESS) {
    if (error != nullptr) *error = "unable to initialize SVG renderer";
    return false;
  }

  cairo_set_operator(context.get(), CAIRO_OPERATOR_SOURCE);
  cairo_set_source_rgba(context.get(), 0.0, 0.0, 0.0, 0.0);
  cairo_paint(context.get());
  cairo_set_operator(context.get(), CAIRO_OPERATOR_OVER);

  const RsvgRectangle viewport{0.0, 0.0, static_cast<double>(width),
                               static_cast<double>(height)};
  GError* render_error = nullptr;
  const gboolean rendered = rsvg_handle_render_document(
      handle.get(), context.get(), &viewport, &render_error);
  if (!rendered) {
    if (error != nullptr) {
      *error = render_error == nullptr || render_error->message == nullptr
                   ? "SVG rendering failed"
                   : "SVG rendering failed: " +
                         std::string(render_error->message);
    }
    if (render_error != nullptr) g_error_free(render_error);
    return false;
  }
  if (render_error != nullptr) g_error_free(render_error);

  cairo_surface_flush(surface.get());
  const int stride = cairo_image_surface_get_stride(surface.get());
  const uint8_t* pixels = cairo_image_surface_get_data(surface.get());
  if (stride < 0 || pixels == nullptr ||
      static_cast<uint64_t>(stride) < static_cast<uint64_t>(width) * 4U) {
    if (error != nullptr) *error = "SVG renderer returned invalid pixel data";
    return false;
  }

  image->width = width;
  image->height = height;
  image->rgba.resize(byte_count);
  for (uint32_t y = 0; y < height; ++y) {
    const auto* row = pixels + static_cast<size_t>(y) *
                                   static_cast<size_t>(stride);
    for (uint32_t x = 0; x < width; ++x) {
      uint32_t argb = 0;
      std::memcpy(&argb, row + static_cast<size_t>(x) * 4U, sizeof(argb));
      const uint8_t alpha = static_cast<uint8_t>(argb >> 24);
      const size_t destination =
          (static_cast<size_t>(y) * width + x) * 4;
      image->rgba[destination] =
          unpremultiply(static_cast<uint8_t>(argb >> 16), alpha);
      image->rgba[destination + 1] =
          unpremultiply(static_cast<uint8_t>(argb >> 8), alpha);
      image->rgba[destination + 2] =
          unpremultiply(static_cast<uint8_t>(argb), alpha);
      image->rgba[destination + 3] = alpha;
    }
  }
  return true;
}

}  // namespace plainroot::image::internal
