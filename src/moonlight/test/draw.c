#include <stdint.h>
#include <string.h>
void draw(uint8_t *dst, const uint8_t *panel, int n, int width) {
  int color = width == 2560 || width == 2304;
  int k = n % 120;
  int x = 40 + 10 * (k > 60 ? 120 - k : k);
  for (int y = 0; y < 780; y++) {
    uint8_t *line = dst + width * (y + 130);
    memset(line, 46, x);
    memcpy(line + x, panel + ((y + n * (color ? 4 : 3)) % 780) * 1200, 1200);
    unsigned r = 127773u * (unsigned)(n * 780 + y + 1);
    for (int j = 0; j < 88; j++) {
      r = r * 1664525u + 1013904223u;
      line[x + j + 800] = 60 + (r >> 25);
    }
    memset(line + x + 1200, 46, width - x - 1200);
  }
  if (color) {
    for (int y = 0; y < 390; ++y) {
      uint8_t *uv = dst + width * (1440 + 65 + y);
      memset(uv, 128, x);
      memcpy(uv + x, panel + 1200 * (780 + (y + n * 2) % 390), 1200);
      memset(uv + x + 1200, 128, width - x - 1200);
    }
  }
}
