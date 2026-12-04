// stb_image (publiek domein, github.com/nothings/stb) voor jpg's die de hardwaredecoder niet kan lezen:
// de foto's van Planespotters.net zijn "progressive". Alleen jpg, uit het geheugen, buffers in het PSRAM.
#include "esp_heap_caps.h"
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_MALLOC(sz) heap_caps_malloc((sz), MALLOC_CAP_SPIRAM)
#define STBI_REALLOC(p, sz) heap_caps_realloc((p), (sz), MALLOC_CAP_SPIRAM)
#define STBI_FREE(p) heap_caps_free(p)
#define STBI_MAX_DIMENSIONS 2048
#include "stb_image.h"
