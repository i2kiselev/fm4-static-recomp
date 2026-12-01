// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.

#include "online/thumbnail.h"

#include <cstdint>
#include <cstring>
#include <vector>

// stb_image is built by the SDK (PNG); miniz (public domain) comes with the SDK's SDL3 and is compiled here with its
// own static functions (MINIZ_STATIC_FUNCTIONS in it): only its PNG writer is used.
extern "C" {
unsigned char* stbi_load_from_memory(const unsigned char* buffer, int len, int* x, int* y, int* channels_in_file,
                                     int desired_channels);
void stbi_image_free(void* retval_from_stbi_load);
}
#include <cstdlib>
// (SDL's copy calls SDL's allocator: the C runtime's here)
#define SDL_malloc std::malloc
#define SDL_realloc std::realloc
#define SDL_free std::free
#define SDL_MALLOC
#define SDL_NOUNUSED
#define MINIZ_NO_ARCHIVE_APIS
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#define MINIZ_LITTLE_ENDIAN 1
#define MINIZ_USE_UNALIGNED_LOADS_AND_STORES 0
#include "miniz.h"

namespace fm4_static_recomp::online {

std::string ShrinkThumbnail(const std::string& png) {
  int w = 0, h = 0, channels = 0;
  unsigned char* pixels = stbi_load_from_memory(reinterpret_cast<const unsigned char*>(png.data()), int(png.size()), &w,
                                                &h, &channels, 4);
  if (!pixels) return png;
  std::string out = png;
  if (w >= 64 && h >= 32 && w <= 4096 && h <= 4096) {
    const int sw = w / 2, sh = h / 2;
    std::vector<unsigned char> half(size_t(sw) * size_t(sh) * 4);
    for (int y = 0; y < sh; ++y)
      for (int x = 0; x < sw; ++x)
        for (int c = 0; c < 4; ++c) {
          const auto at = [&](int xx, int yy) { return int(pixels[(size_t(yy) * size_t(w) + size_t(xx)) * 4 + size_t(c)]); };
          half[(size_t(y) * size_t(sw) + size_t(x)) * 4 + size_t(c)] =
              uint8_t((at(2 * x, 2 * y) + at(2 * x + 1, 2 * y) + at(2 * x, 2 * y + 1) + at(2 * x + 1, 2 * y + 1) + 2) / 4);
        }
    size_t size = 0;
    void* encoded = tdefl_write_image_to_png_file_in_memory_ex(half.data(), sw, sh, 4, sw * 4, &size, 9, 0, nullptr, 0, nullptr, 0);
    if (encoded && size > 0 && size < png.size()) out.assign(static_cast<const char*>(encoded), size);
    if (encoded) mz_free(encoded);
  }
  stbi_image_free(pixels);
  return out;
}

}  // namespace fm4_static_recomp::online
