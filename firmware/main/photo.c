// Foto's van Planespotters.net op het overzicht en de detailkaart.
// De server zegt via "X-Photos: x,y,w,h[,1];https://...|..." welke foto's waar mogen (of, voor
// oudere servers, X-Photo met één foto). Volgens de voorwaarden van Planespotters haalt het scherm de foto's zelf
// op, toont het ze ongewijzigd en houdt het ze alleen in het geheugen zolang ze op het scherm staan.
// Lukt een foto niet, dan blijft daar de tekening van de server staan.
// ",1" achter de plek: de foto verkleinen en bijsnijden tot het vak vol is (zoals object-fit: cover op de website),
// zodat de foto's op schaal van de toestellen staan.
#include <string.h>
#include <stdio.h>
#include "app.h"
#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "stb_image.h"

static const char *TAG = "foto";
#define IN_MAX (256 * 1024)
#define OUT_MAX (640 * 480 * 2)
#define SLOTS 8

typedef struct {
    char src[256];       // "" = vrij
    uint8_t *px;         // uitgepakte pixels (RGB565)
    size_t cap;
    int w, h, stride;
    bool used;           // staat op het huidige beeld
} slot_t;

static slot_t slots[SLOTS];
static uint8_t *pin;
static size_t pin_cap;

static size_t download(const char *url)
{
    esp_http_client_config_t c = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 5000, // het beeld wacht op de foto's: niet te lang
        .user_agent = APP_UA,
    };
    esp_http_client_handle_t h = esp_http_client_init(&c);
    size_t got = 0;
    if (esp_http_client_open(h, 0) == ESP_OK) {
        esp_http_client_fetch_headers(h);
        int status = esp_http_client_get_status_code(h);
        if (status == 200) {
            int n;
            while (got < pin_cap && (n = esp_http_client_read(h, (char *)pin + got, pin_cap - got)) > 0) got += n;
            if (got >= pin_cap) got = 0;
        } else {
            ESP_LOGW(TAG, "antwoord %d", status);
        }
    }
    esp_http_client_cleanup(h);
    return got;
}

static void forget(slot_t *s)
{
    if (s->src[0] && s->px) memset(s->px, 0, s->cap); // niet meer op het scherm: ook niet meer bijhouden
    s->src[0] = 0;
}

// Uitpakken in software (stb_image): voor "progressive" jpg's, zoals die van Planespotters.net.
// Zelfde pixelformaat als de hardwaredecoder en het scherm: RGB565, rood in de hoogste bits.
static bool soft_decode(slot_t *s, size_t len)
{
    int w, h, ch;
    uint8_t *rgb = stbi_load_from_memory(pin, (int)len, &w, &h, &ch, 3);
    if (!rgb) { ESP_LOGW(TAG, "software: %s", stbi_failure_reason()); return false; }
    bool ok = (size_t)w * h * 2 <= s->cap && w <= APP_W && h <= APP_H;
    if (ok) {
        uint16_t *out = (uint16_t *)s->px;
        for (size_t i = 0, n = (size_t)w * h; i < n; i++) {
            const uint8_t *p = rgb + i * 3;
            out[i] = (uint16_t)(((p[0] >> 3) << 11) | ((p[1] >> 2) << 5) | (p[2] >> 3));
        }
        s->w = w; s->h = h; s->stride = w;
    }
    stbi_image_free(rgb);
    return ok;
}

// Zoekt de foto (al in het geheugen, of ophalen en uitpakken). NULL als het niet lukt.
static slot_t *get(const char *src)
{
    for (int i = 0; i < SLOTS; i++) if (!strcmp(slots[i].src, src)) return &slots[i];
    slot_t *s = NULL;
    for (int i = 0; i < SLOTS && !s; i++) if (!slots[i].src[0]) s = &slots[i];
    for (int i = 0; i < SLOTS && !s; i++) if (!slots[i].used) { forget(&slots[i]); s = &slots[i]; }
    if (!s) return NULL;
    if (!pin) pin = display_alloc(IN_MAX, true, &pin_cap);
    if (!s->px) s->px = display_alloc(OUT_MAX, false, &s->cap);
    if (!pin || !s->px) { ESP_LOGW(TAG, "geen geheugen"); return NULL; }
    size_t len = download(src);
    if (!len) return NULL;
    // "Progressive" jpg (SOF2-marker): de hardwaredecoder kan die niet lezen, meteen in software
    bool prog = false;
    for (size_t i = 0; i + 1 < len && !(pin[i] == 0xFF && pin[i + 1] == 0xDA); i++)
        if (pin[i] == 0xFF && pin[i + 1] == 0xC2) { prog = true; break; }
    bool ok = prog ? soft_decode(s, len)
                   : display_decode(pin, len, s->px, s->cap, &s->w, &s->h, &s->stride) == ESP_OK || soft_decode(s, len);
    if (!ok) {
        ESP_LOGW(TAG, "kon de foto niet uitpakken");
        return NULL;
    }
    strlcpy(s->src, src, sizeof(s->src));
    ESP_LOGI(TAG, "foto %dx%d (%u bytes)", s->w, s->h, (unsigned)len);
    return s;
}

// Foto verkleinen en bijsnijden tot w x h vol is (midden van de foto). Elke doelpixel is het gemiddelde van
// de bronpixels eronder, zodat verkleinen niet korrelig wordt.
static uint16_t *scratch;
static const uint16_t *cover(const slot_t *s, int w, int h)
{
    if (!scratch) scratch = heap_caps_malloc(OUT_MAX, MALLOC_CAP_SPIRAM);
    if (!scratch || (size_t)w * h * 2 > OUT_MAX) return NULL;
    // schaal = max(w / bw, h / bh), in 1/65536 bronpixels per doelpixel
    int64_t sx = ((int64_t)s->w << 16) / w, sy = ((int64_t)s->h << 16) / h;
    int64_t st = sx < sy ? sx : sy;
    int64_t ox = (((int64_t)s->w << 16) - st * w) / 2, oy = (((int64_t)s->h << 16) - st * h) / 2;
    const uint16_t *src = (const uint16_t *)s->px;
    for (int dy = 0; dy < h; dy++) {
        int y0 = (oy + st * dy) >> 16, y1 = (oy + st * (dy + 1)) >> 16;
        if (y1 <= y0) y1 = y0 + 1;
        if (y1 > s->h) y1 = s->h;
        for (int dx = 0; dx < w; dx++) {
            int x0 = (ox + st * dx) >> 16, x1 = (ox + st * (dx + 1)) >> 16;
            if (x1 <= x0) x1 = x0 + 1;
            if (x1 > s->w) x1 = s->w;
            uint32_t a = 0, b = 0, c = 0, n = 0;
            for (int yy = y0; yy < y1; yy++) {
                const uint16_t *row = src + yy * s->stride;
                for (int xx = x0; xx < x1; xx++) {
                    uint16_t v = row[xx];
                    a += v >> 11; b += (v >> 5) & 63; c += v & 31; n++;
                }
            }
            scratch[dy * w + dx] = n ? (uint16_t)(((a / n) << 11) | ((b / n) << 5) | (c / n)) : 0;
        }
    }
    return scratch;
}

static void show_one(const char *e, size_t n)
{
    char buf[300];
    if (n >= sizeof(buf)) return;
    memcpy(buf, e, n);
    buf[n] = 0;
    int x, y, w, h, fill = 0;
    char *semi = strchr(buf, ';');
    if (!semi || sscanf(buf, "%d,%d,%d,%d,%d", &x, &y, &w, &h, &fill) < 4 || strncmp(semi + 1, "https://", 8)) return;
    const char *src = semi + 1;
    if (strlen(src) >= sizeof(slots[0].src)) return;
    slot_t *s = get(src);
    if (!s) return;
    s->used = true;
    if (fill == 1 && w > 0 && h > 0) {
        const uint16_t *px = cover(s, w, h);
        if (px) display_blit(px, w, w, h, x, y);
        return;
    }
    // Anders ongewijzigd: alleen tonen als hij in de voorziene plek past
    if (s->w > w || s->h > h) { ESP_LOGW(TAG, "foto past niet (%dx%d in %dx%d)", s->w, s->h, w, h); return; }
    display_blit((const uint16_t *)s->px, s->stride, s->w, s->h, x + (w - s->w) / 2, y + (h - s->h) / 2);
}

void photo_show(const char *hdr)
{
    for (int i = 0; i < SLOTS; i++) slots[i].used = false;
    for (const char *p = hdr; p && *p;) {
        const char *bar = strchr(p, '|');
        size_t n = bar ? (size_t)(bar - p) : strlen(p);
        show_one(p, n);
        p = bar ? bar + 1 : NULL;
    }
    for (int i = 0; i < SLOTS; i++) if (!slots[i].used) forget(&slots[i]);
}
