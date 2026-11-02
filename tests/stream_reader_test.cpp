#include "test_suites.hpp"

#include <cstdio>
#include <string_view>

int main(int argc, char **argv) {
  if (argc != 2)
    return 2;
  const std::string_view suite(argv[1]);
  if (suite == "png-jpeg")
    return test_png_jpeg() ? 0 : 1;
  if (suite == "bmp-gif")
    return test_bmp_gif() ? 0 : 1;
  if (suite == "webp-jxl")
    return test_webp_jpeg_xl() ? 0 : 1;
  if (suite == "tiff")
    return test_tiff() ? 0 : 1;
  return 2;
}
