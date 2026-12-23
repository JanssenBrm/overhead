// Overhead-scherm: toont elke minuut het beeld van /api/frame (jpg, 1024 x 600).
//
// Verloop:
//  1. scherm aan, "Even geduld"
//  2. wifi uit NVS; geen wifi of na 45 s geen verbinding -> toegangspunt "Overhead-scherm" + instelportaal
//     (blijft ondertussen proberen met de bewaarde wifi)
//  3. beeld ophalen, tonen, X-Refresh seconden wachten; X-Night=1 -> verlichting gedimd
//  4. af en toe nagaan of er nieuwe firmware is
//  Tik op een toestel: detail; op de titel: verzamelboek; op de klok: radarkaart.
//  Kort tikken elders: balk voor de helderheid (links donkerder, rechts lichter).
//  Lang (5 s) aanraken: wifi vergeten en herstarten met het portaal.
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include "app.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_ota_ops.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "nvs_flash.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <stdio.h>

static const char *TAG = "overhead";
static settings_t cfg;
static volatile bool setup_mode;
static void apply_brightness(void);

#define BRIGHT_DAY 60
#define BRIGHT_NIGHT 12

static void show_setup(void)
{
    setup_mode = true;
    display_show_jpeg(setup_jpg_start, setup_jpg_end - setup_jpg_start);
    apply_brightness();
    portal_start();
}

/* ---------- Pagina's en aanraakzones ---------- */
// De server stuurt bij elk beeld "X-Hotspots: id:x,y,w,h;...". Een tik in een zone opent een pagina:
//   een hexcode -> detail van dat toestel, @boek -> verzamelboek, @radar -> radarkaart, @terug -> overzicht
typedef struct { char id[10]; int16_t x, y, w, h; } hotspot_t;
#define MAX_HS 48
static hotspot_t hs[MAX_HS];
static int n_hs;
static char page_q[64];              // extra parameters voor de huidige pagina ("" = overzicht)
static int64_t page_until;           // na deze tijd terug naar het overzicht
static SemaphoreHandle_t page_lock;
static TaskHandle_t frame_handle;
#define PAGE_SECONDS 60
static char pending[24];             // nieuwere versie die klaarstaat ("" = geen)
static int64_t ask_after;            // niet opnieuw vragen voor dit moment
static volatile bool install_req;

static void parse_hotspots(const char *v)
{
    hotspot_t tmp[MAX_HS];
    int k = 0;
    while (v && *v && k < MAX_HS) {
        const char *colon = strchr(v, ':');
        if (!colon) break;
        size_t il = colon - v;
        if (il >= sizeof(tmp[k].id)) il = sizeof(tmp[k].id) - 1;
        memcpy(tmp[k].id, v, il);
        tmp[k].id[il] = 0;
        int x, y, w, h;
        if (sscanf(colon + 1, "%d,%d,%d,%d", &x, &y, &w, &h) == 4) {
            tmp[k].x = x; tmp[k].y = y; tmp[k].w = w; tmp[k].h = h;
            k++;
        }
        const char *semi = strchr(colon, ';');
        v = semi ? semi + 1 : NULL;
    }
    xSemaphoreTake(page_lock, portMAX_DELAY);
    memcpy(hs, tmp, sizeof(hotspot_t) * k);
    n_hs = k;
    xSemaphoreGive(page_lock);
}

// Zoekt de zone onder (x, y) en stelt de pagina in. Geeft true als er een zone was.
static bool open_hotspot(int x, int y)
{
    bool hit = false;
    xSemaphoreTake(page_lock, portMAX_DELAY);
    for (int i = 0; i < n_hs; i++) {
        const hotspot_t *z = &hs[i];
        if (x < z->x || y < z->y || x >= z->x + z->w || y >= z->y + z->h) continue;
        if (!strcmp(z->id, "@terug")) page_q[0] = 0;
        else if (!strcmp(z->id, "@later")) {
            page_q[0] = 0;
            ask_after = esp_timer_get_time() + 24LL * 3600 * 1000000; // morgen opnieuw vragen
        } else if (!strcmp(z->id, "@installeren")) {
            snprintf(page_q, sizeof(page_q), "&pagina=update&stap=bezig&naar=%s", pending);
            install_req = true;
        }
        else if (z->id[0] == '@') snprintf(page_q, sizeof(page_q), "&pagina=%s", z->id + 1);
        else snprintf(page_q, sizeof(page_q), "&pagina=detail&hex=%s", z->id);
        page_until = esp_timer_get_time() + (int64_t)PAGE_SECONDS * 1000000;
        n_hs = 0; // tot het nieuwe beeld er is: geen dubbele tikken
        hit = true;
        ESP_LOGI(TAG, "tik op %s", z->id);
        break;
    }
    xSemaphoreGive(page_lock);
    if (hit && frame_handle) xTaskNotifyGive(frame_handle); // meteen ophalen
    return hit;
}

// Antwoordheaders van de server. Let op: esp_http_client_get_header leest de headers van het VERZOEK;
// die van het antwoord komen alleen binnen via HTTP_EVENT_ON_HEADER.
typedef struct {
    int refresh, bright;
    bool night;
    char hs[1024];
    bool has_hs;
    char photo[1400];   // X-Photos (of X-Photo bij een oudere server)
    bool has_photos;
} reply_t;
static reply_t rep;

static esp_err_t on_http(esp_http_client_event_t *e)
{
    reply_t *r = e->user_data;
    if (e->event_id != HTTP_EVENT_ON_HEADER || !r || !e->header_key || !e->header_value) return ESP_OK;
    if (!strcasecmp(e->header_key, "X-Refresh")) r->refresh = atoi(e->header_value);
    else if (!strcasecmp(e->header_key, "X-Night")) r->night = e->header_value[0] == '1';
    else if (!strcasecmp(e->header_key, "X-Brightness")) r->bright = atoi(e->header_value);
    else if (!strcasecmp(e->header_key, "X-Hotspots")) { strlcpy(r->hs, e->header_value, sizeof(r->hs)); r->has_hs = true; }
    else if (!strcasecmp(e->header_key, "X-Photos")) { strlcpy(r->photo, e->header_value, sizeof(r->photo)); r->has_photos = true; }
    else if (!strcasecmp(e->header_key, "X-Photo") && !r->has_photos) strlcpy(r->photo, e->header_value, sizeof(r->photo));
    return ESP_OK;
}

// Haalt het beeld op in de invoerbuffer van de decoder. Geeft de lengte terug (0 bij een fout).
static size_t fetch(int *refresh, bool *night, int *bright)
{
    char url[360];
    strlcpy(url, cfg.url, sizeof(url));
    if (!strstr(url, "format=")) strlcat(url, strchr(url, '?') ? "&format=jpg" : "?format=jpg", sizeof(url));
    xSemaphoreTake(page_lock, portMAX_DELAY);
    if (page_q[0] && esp_timer_get_time() > page_until) page_q[0] = 0; // lang genoeg op een pagina: terug
    strlcat(url, page_q, sizeof(url));
    xSemaphoreGive(page_lock);

    memset(&rep, 0, sizeof(rep));
    rep.refresh = *refresh;
    rep.bright = -1;
    size_t cap;
    uint8_t *buf = display_jpeg_buffer(&cap);
    esp_http_client_config_t c = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 20000,
        .buffer_size = 4096,
        .buffer_size_tx = 2048, // de url kan lang zijn
        .user_agent = APP_UA,
        .event_handler = on_http,
        .user_data = &rep,
    };
    esp_http_client_handle_t h = esp_http_client_init(&c);
    size_t got = 0;
    if (esp_http_client_open(h, 0) == ESP_OK) {
        esp_http_client_fetch_headers(h);
        int status = esp_http_client_get_status_code(h);
        if (status == 200) {
            int n;
            while (got < cap && (n = esp_http_client_read(h, (char *)buf + got, cap - got)) > 0) got += n;
            if (got >= cap) { ESP_LOGW(TAG, "beeld te groot"); got = 0; }
            *refresh = rep.refresh;
            *night = rep.night;
            *bright = rep.bright;
            parse_hotspots(rep.has_hs ? rep.hs : NULL);
            ESP_LOGI(TAG, "beeld %u bytes, wacht %d s, nacht %d, helderheid %d, %d zones", (unsigned)got, rep.refresh, rep.night, rep.bright, n_hs);
        } else {
            ESP_LOGW(TAG, "server antwoordt %d", status);
        }
    } else {
        ESP_LOGW(TAG, "geen verbinding met %s", url);
    }
    esp_http_client_cleanup(h);
    return got;
}

/* ---------- Helderheid: de server geeft een basis (dag/nacht), de gebruiker schuift er een niveau op ---------- */
static const int OFFS[] = { -15, -10, -5, 0, 5, 10, 15, 25, 35, 50 };
#define LEVELS (int)(sizeof(OFFS) / sizeof(OFFS[0]))
#define LEVEL_DEFAULT 3
static int level = LEVEL_DEFAULT, srv_bright = -1;
static bool srv_night;

static void apply_brightness(void)
{
    int base = srv_bright >= 0 ? srv_bright : srv_night ? BRIGHT_NIGHT : BRIGHT_DAY;
    int off = OFFS[level];
    if (srv_night) off /= 4; // 's nachts maar een beetje bijsturen
    int b = base + off;
    display_brightness(b < 1 ? 1 : b > 100 ? 100 : b);
}

// Aanraken:
//  - kort tikken toont de balk voor de helderheid; tik dan links (donkerder) of rechts (lichter)
//  - 5 s vasthouden: wifi vergeten en herstarten met het portaal
static void touch_task(void *arg)
{
    bool down = false;
    int64_t since = 0, last_seen = 0, bar_until = 0;
    int x = 0, y = 0, tx = 0, ty = 0;
    for (;;) {
        int64_t now = esp_timer_get_time();
        int r = touch_read(&x, &y);
        if (r == 1) {
            if (!down) { down = true; since = now; }
            last_seen = now;
            tx = x;
            ty = y;
        }
        bool released = down && (r == 0 || now - last_seen > 300000);
        if (down && !released && now - since > 5000000 && !setup_mode) {
            ESP_LOGI(TAG, "lang aangeraakt: wifi vergeten en opnieuw instellen");
            settings_forget_wifi();
            esp_restart(); // start zonder wifi, dus met het portaal
        }
        if (released) {
            down = false;
            if (last_seen - since < 1000000) { // een tik
                if (now >= bar_until && open_hotspot(tx, ty)) {
                    display_busy(tx, ty);
                    continue;
                }
                if (now < bar_until) {
                    int d = tx < APP_W / 3 ? -1 : tx > APP_W * 2 / 3 ? 1 : 0;
                    int nl = level + d;
                    if (nl >= 0 && nl < LEVELS && nl != level) {
                        level = nl;
                        settings_set_int("bright", level);
                        apply_brightness();
                        ESP_LOGI(TAG, "helderheid: niveau %d", level);
                    }
                }
                display_level(level, LEVELS);
                bar_until = now + 4000000;
            }
        }
        if (bar_until && now > bar_until) {
            bar_until = 0;
            display_redraw();
        }
        vTaskDelay(pdMS_TO_TICKS(30));
    }
}

static void frame_task(void *arg)
{
    int fails = 0;
    bool shown = false;
    int64_t last_ota = -1;
    for (;;) {
        if (!net_connected()) {
            if (!net_wait_connected(30000)) {
                if (!setup_mode && !shown) show_setup();
                continue;
            }
        }
        if (setup_mode) {
            // Verbonden terwijl het portaal openstaat: opnieuw starten in de gewone stand
            ESP_LOGI(TAG, "wifi is er (weer), herstarten zonder portaal");
            vTaskDelay(pdMS_TO_TICKS(1000));
            esp_restart();
        }
        int refresh = 60;
        bool night = false;
        int bright = -1;
        size_t len = fetch(&refresh, &night, &bright);
        // Eerst het hele beeld met de foto's in het geheugen opbouwen, dan in één keer tonen (anders flikkert het)
        if (len && display_decode_frame(len) == ESP_OK) {
            photo_show(rep.photo[0] ? rep.photo : NULL);
            display_present();
            if (!shown) {
                improv_set_state(4, cfg.url);
                // Deze versie werkt (wifi, server, scherm): na een update niet terugdraaien
                esp_ota_mark_app_valid_cancel_rollback();
            }
            shown = true;
            fails = 0;
            srv_bright = bright;
            srv_night = night;
            apply_brightness();
        } else {
            refresh = 30;
            if (++fails == 10) { // ± 5 minuten niets: toon het, maar het laatste goede beeld blijft tot dan staan
                display_show_jpeg(offline_jpg_start, offline_jpg_end - offline_jpg_start);
                shown = false;
            }
        }
        if (refresh < 10) refresh = 10;
        if (refresh > 3600) refresh = 3600;

        // Updates: kort na het opstarten en daarna om de 6 uur
        // Nieuwe software: kort na het opstarten en daarna elk uur nakijken; installeren pas na een tik
        int64_t now = esp_timer_get_time() / 1000000;
        if (install_req && strstr(page_q, "stap=bezig")) {
            install_req = false;
            if (ota_install(cfg.url, display_progress) != ESP_OK) { // geeft alleen terug als het mislukt
                xSemaphoreTake(page_lock, portMAX_DELAY);
                snprintf(page_q, sizeof(page_q), "&pagina=update&stap=mislukt");
                page_until = esp_timer_get_time() + 60LL * 1000000;
                xSemaphoreGive(page_lock);
                pending[0] = 0;
                ask_after = esp_timer_get_time() + 6LL * 3600 * 1000000;
                continue;
            }
        }
        if (last_ota < 0 ? now > 60 : now - last_ota > 3600) {
            last_ota = now;
            ota_available(cfg.url, pending, sizeof(pending));
        }
        if (pending[0] && !page_q[0] && esp_timer_get_time() > ask_after) {
            // Vragen; blijft 10 minuten staan, en wie niet antwoordt krijgt de vraag over 6 uur opnieuw
            xSemaphoreTake(page_lock, portMAX_DELAY);
            snprintf(page_q, sizeof(page_q), "&pagina=update&naar=%s", pending);
            page_until = esp_timer_get_time() + 600LL * 1000000;
            xSemaphoreGive(page_lock);
            ask_after = esp_timer_get_time() + 6LL * 3600 * 1000000;
            continue;
        }
        // Op een pagina: niet langer wachten dan tot ze verloopt
        int64_t left = page_q[0] ? (page_until - esp_timer_get_time()) / 1000000 + 1 : refresh;
        if (left < refresh) refresh = left < 1 ? 1 : (int)left;
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(refresh * 1000));
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "Overhead-scherm %s (%s)", CONFIG_OVERHEAD_VERSION, CONFIG_OVERHEAD_VARIANT);
    page_lock = xSemaphoreCreateMutex();
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }
    ESP_LOGI(TAG, "reden van opstart: %d", (int)esp_reset_reason());
    if (display_init() != ESP_OK) {
        // Zonder scherm heeft doorgaan geen zin: dan bleef het zwart terwijl de wifi wel draaide
        ESP_LOGE(TAG, "scherm start niet, opnieuw opstarten");
        vTaskDelay(pdMS_TO_TICKS(1000));
        esp_restart();
    }
    display_show_jpeg(start_jpg_start, start_jpg_end - start_jpg_start);
    level = settings_get_int("bright", LEVEL_DEFAULT);
    if (level < 0 || level >= LEVELS) level = LEVEL_DEFAULT;
    apply_brightness();
    if (touch_init() == ESP_OK) xTaskCreate(touch_task, "touch", 3072, NULL, 3, NULL);

    settings_load(&cfg);
    ESP_LOGI(TAG, "beeld: %s", cfg.url);

    // De wifi-chip (ESP32-C6) zelf resetten via zijn EN-pin (GPIO32 volgens het schema). Na een herstart van
    // de P4 (update, herstart na instellen) blijft de C6 anders in de vorige sessie hangen en komt de wifi niet op.
    // Kort laag trekken en daarna loslaten: de weerstand op het bord trekt EN weer hoog.
    gpio_config_t en = { .pin_bit_mask = 1ULL << 32, .mode = GPIO_MODE_OUTPUT };
    gpio_config(&en);
    gpio_set_level(32, 0);
    vTaskDelay(pdMS_TO_TICKS(50));
    gpio_set_direction(32, GPIO_MODE_INPUT);
    vTaskDelay(pdMS_TO_TICKS(300));
    ESP_LOGI(TAG, "wifi-chip gereset");

    if (net_init() != ESP_OK) {
        // De wifi-chip antwoordde niet (komt soms voor vlak na het insteken): nog eens van voren af aan
        ESP_LOGE(TAG, "wifi-chip start niet, opnieuw opstarten");
        vTaskDelay(pdMS_TO_TICKS(2000));
        esp_restart();
    }
    improv_start();

    if (cfg.ssid[0]) {
        net_connect(cfg.ssid, cfg.pass);
        if (!net_wait_connected(45000)) show_setup(); // blijft het ondertussen proberen
    } else {
        show_setup();
    }
    xTaskCreate(frame_task, "frame", 16384, NULL, 5, &frame_handle); // ruim: ook foto's uitpakken
}
