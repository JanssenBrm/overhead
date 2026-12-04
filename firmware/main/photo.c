// Foto's van Planespotters.net op de detailpagina.
// De server zegt via "X-Photo: x,y,w,h;https://..." welke foto waar mag. Volgens de voorwaarden van Planespotters
// haalt het scherm de foto zelf op, toont hij hem ongewijzigd en bewaart hij hem niet: alleen in het geheugen
// zolang hij op het scherm staat. Lukt het niet, dan blijft de tekening van de server staan.
#include <string.h>
#include <stdio.h>
#include "app.h"
#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"

static const char *TAG = "foto";
#define IN_MAX (256 * 1024)
#define OUT_MAX (640 * 480 * 2)

static uint8_t *pin, *pout;
static size_t pin_cap, pout_cap;
static char cur[320];          // foto die nu in pout staat ("" = geen)
static int cw, chh, cstride;

static size_t download(const char *url)
{
    esp_http_client_config_t c = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 10000,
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

void photo_show(const char *hdr)
{
    if (!hdr || !hdr[0]) {
        if (cur[0] && pout) memset(pout, 0, pout_cap); // niet meer op het scherm: ook niet meer bijhouden
        cur[0] = 0;
        return;
    }
    int x, y, w, h;
    const char *semi = strchr(hdr, ';');
    if (!semi || sscanf(hdr, "%d,%d,%d,%d", &x, &y, &w, &h) != 4 || strncmp(semi + 1, "https://", 8)) return;
    const char *src = semi + 1;
    if (strlen(src) >= sizeof(cur)) return;
    if (!pin) pin = display_alloc(IN_MAX, true, &pin_cap);
    if (!pout) pout = display_alloc(OUT_MAX, false, &pout_cap);
    if (!pin || !pout) { ESP_LOGW(TAG, "geen geheugen"); return; }
    if (strcmp(src, cur)) {
        cur[0] = 0;
        size_t len = download(src);
        if (!len) return;
        if (display_decode(pin, len, pout, pout_cap, &cw, &chh, &cstride) != ESP_OK) {
            ESP_LOGW(TAG, "kon de foto niet uitpakken");
            return;
        }
        strlcpy(cur, src, sizeof(cur));
        ESP_LOGI(TAG, "foto %dx%d (%u bytes)", cw, chh, (unsigned)len);
    }
    // Niet verkleinen of bijsnijden: alleen tonen als hij in de voorziene plek past
    if (cw > w || chh > h) { ESP_LOGW(TAG, "foto past niet (%dx%d in %dx%d)", cw, chh, w, h); return; }
    display_blit((const uint16_t *)pout, cstride, cw, chh, x + (w - cw) / 2, y + (h - chh) / 2);
}
