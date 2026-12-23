// Instelportaal op http://192.168.4.1 (via het toegangspunt "Overhead-scherm").
// Een kleine DNS-server stuurt elke naam naar het scherm, zodat gsm's het portaal vanzelf openen.
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <stdio.h>
#include <strings.h>
#include "app.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_http_server.h"
#include "lwip/sockets.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "portal";
static char nets[16][33];
static int nnets;

/* ---------- DNS: elk A-verzoek -> 192.168.4.1 ---------- */
static void dns_task(void *arg)
{
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(53), .sin_addr.s_addr = htonl(INADDR_ANY) };
    bind(s, (struct sockaddr *)&a, sizeof(a));
    uint8_t b[512];
    for (;;) {
        struct sockaddr_in from;
        socklen_t fl = sizeof(from);
        int n = recvfrom(s, b, sizeof(b) - 16, 0, (struct sockaddr *)&from, &fl);
        if (n < 12) continue;
        b[2] |= 0x80;            // antwoord
        b[3] = 0x80;             // recursie beschikbaar, geen fout
        b[7] = 1;                // 1 antwoord
        b[8] = b[9] = b[10] = b[11] = 0;
        const uint8_t ans[] = { 0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 0, 30, 0, 4, 192, 168, 4, 1 };
        memcpy(b + n, ans, sizeof(ans));
        sendto(s, b, n + sizeof(ans), 0, (struct sockaddr *)&from, fl);
    }
}

/* ---------- Het adres van het beeld: parameters lezen en schrijven ---------- */
static void urldecode(char *s);
// Waarde van ?key=... uit een adres (gedecodeerd), "" als hij er niet is
static void qget(const char *url, const char *key, char *out, size_t cap)
{
    out[0] = 0;
    const char *q = strchr(url, '?');
    size_t kl = strlen(key);
    for (const char *p = q ? q + 1 : NULL; p && *p;) {
        const char *amp = strchr(p, '&');
        if (!strncmp(p, key, kl) && p[kl] == '=') {
            size_t n = amp ? (size_t)(amp - p - kl - 1) : strlen(p + kl + 1);
            if (n >= cap) n = cap - 1;
            memcpy(out, p + kl + 1, n);
            out[n] = 0;
            urldecode(out);
            return;
        }
        p = amp ? amp + 1 : NULL;
    }
}

static void qput(char *url, size_t cap, const char *key, const char *val)
{
    if (!val || !val[0]) return;
    size_t k = strlen(url);
    k += snprintf(url + k, cap > k ? cap - k : 0, "%s%s=", strchr(url, '?') ? "&" : "?", key);
    for (const unsigned char *v = (const unsigned char *)val; *v && k + 4 < cap; v++) {
        if (isalnum(*v) || strchr("-_.~", *v)) url[k++] = *v;
        else if (*v == ' ') url[k++] = '+';
        else k += snprintf(url + k, cap - k, "%%%02X", *v);
    }
    url[k < cap ? k : cap - 1] = 0;
}

static const char *sel(const char *a, const char *b) { return strcmp(a, b) ? "" : " selected"; }

/* ---------- HTML ---------- */
static void esc(char *out, size_t cap, const char *in)
{
    size_t k = 0;
    for (; *in && k + 7 < cap; in++) {
        const char *r = NULL;
        switch (*in) {
        case '&': r = "&amp;"; break;
        case '<': r = "&lt;"; break;
        case '>': r = "&gt;"; break;
        case '"': r = "&quot;"; break;
        }
        if (r) { strcpy(out + k, r); k += strlen(r); }
        else out[k++] = *in;
    }
    out[k] = 0;
}

static const char *HEAD =
    "<!doctype html><html lang=nl><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
    "<title>Overhead-scherm</title><style>"
    "body{font:16px system-ui,-apple-system,sans-serif;margin:0;background:#f6f4f0;color:#111316}"
    "main{max-width:440px;margin:0 auto;padding:24px 16px}h1{font-size:24px;margin:8px 0 4px}"
    "p{color:#6a717a;margin:0 0 18px;line-height:1.45}label{display:block;font-weight:600;font-size:14px;margin:16px 0 6px}"
    "input,select{width:100%;box-sizing:border-box;font:16px system-ui;padding:12px;border:1px solid #d8d4cd;border-radius:10px;background:#fff}"
    "button{margin-top:22px;width:100%;font:600 16px system-ui;padding:14px;border:0;border-radius:10px;background:#111316;color:#fff}"
    "h2{font-size:18px;margin:28px 0 0}details{margin-top:18px;color:#6a717a;font-size:14px}small{color:#6a717a}a{color:#111316}"
    ".nets{border:1px solid #d8d4cd;border-radius:10px;background:#fff;overflow:hidden}"
    ".net{display:flex;align-items:center;gap:10px;margin:0;padding:12px;font-weight:500;border-bottom:1px solid #eee}"
    ".net input{width:auto;margin:0}.nets>input{border:0;border-radius:0}</style><main>";

// De pagina wordt eerst helemaal opgebouwd en dan in één keer verstuurd: in kleine stukjes brak ze op een iPhone
// halverwege af (na "Ander netwerk").
typedef struct { char *b; size_t n, cap; } buf_t;
static void put(buf_t *o, const char *t)
{
    size_t l = strlen(t);
    if (o->n + l + 1 > o->cap) return;
    memcpy(o->b + o->n, t, l + 1);
    o->n += l;
}

static esp_err_t page(httpd_req_t *r)
{
    buf_t o = { .cap = 12 * 1024 };
    o.b = malloc(o.cap);
    if (!o.b) return httpd_resp_send_500(r);
    o.b[0] = 0;
    settings_t s;
    settings_load(&s);
    put(&o, HEAD);
    put(&o,
        "<h1>Overhead-scherm</h1><p>Kies het wifi-netwerk van het huis en vul het wachtwoord in. "
        "Het scherm herstart daarna en toont de vliegtuigen.</p><form method=post action=/save>"
        "<label>Wifi-netwerk</label><div class=nets>");
    char e[600];
    // Gevonden netwerken als keuzes (een datalist toont op veel gsm's niets)
    bool picked = false;
    for (int i = 0; i < nnets; i++) {
        esc(e, sizeof(e), nets[i]);
        bool sel = !picked && s.ssid[0] && !strcmp(s.ssid, nets[i]);
        picked |= sel;
        put(&o, sel ? "<label class=net><input type=radio name=ssid checked value=\"" : "<label class=net><input type=radio name=ssid value=\"");
        put(&o, e);
        put(&o, "\"><span>");
        put(&o, e);
        put(&o, "</span></label>");
    }
    put(&o, "<label class=net><input type=radio id=other name=ssid value=\"\"");
    put(&o, (!picked && (s.ssid[0] || !nnets)) ? " checked>" : ">");
    put(&o, "<span>Ander netwerk:</span></label><input name=ssid2 onfocus=\"other.checked=true\" placeholder=\"naam van het netwerk\" autocomplete=off autocapitalize=none value=\"");
    if (!picked) { esc(e, sizeof(e), s.ssid); put(&o, e); }
    put(&o, "\"></div>");
    put(&o, nnets ? "<small><a href=/scan>Opnieuw zoeken</a></small>"
                                      : "<small>Geen netwerken gevonden. <a href=/scan>Opnieuw zoeken</a> of typ de naam hierboven.</small>");
    put(&o, "<label for=pass>Wachtwoord</label><input id=pass name=pass type=password autocomplete=off>");

    // Weergave: uit het huidige adres, zodat je alleen aanpast wat je wilt
    char v[96], straal[8], weer[16], decor[12], nacht[8];
    qget(s.url, "plaats", v, sizeof(v));
    put(&o, "<h2>Weergave</h2><label for=plaats>Plaats of adres</label><input id=plaats name=plaats maxlength=90 placeholder=\"Kerkstraat 12, Mol\" autocomplete=off value=\"");
    esc(e, sizeof(e), v); put(&o, e);
    put(&o, "\"><small>Alleen de gemeente (\"Mol\"), of met de straat ervoor (\"Kerkstraat 12, Mol\"). Op het scherm komt enkel de gemeente.</small>");
    qget(s.url, "straal", straal, sizeof(straal));
    if (!straal[0]) strcpy(straal, "40");
    put(&o, "<label for=straal>Hoe ver rondom (km)</label><select id=straal name=straal>");
    static const char *R[] = { "10", "20", "30", "40", "60", "80", "120" };
    for (int i = 0; i < 7; i++) {
        put(&o, "<option"); put(&o, sel(straal, R[i])); put(&o, ">"); put(&o, R[i]); put(&o, "</option>");
    }
    put(&o, "</select>");
    qget(s.url, "weergave", weer, sizeof(weer));
    put(&o, "<label for=weergave>Toestellen tonen als</label><select id=weergave name=weergave>");
    put(&o, "<option value=foto"); put(&o, weer[0] && strcmp(weer, "foto") ? "" : " selected"); put(&o, ">Foto's</option>");
    put(&o, "<option value=schilderij"); put(&o, sel(weer, "schilderij")); put(&o, ">Schilderijen</option>");
    put(&o, "<option value=illustratie"); put(&o, sel(weer, "illustratie")); put(&o, ">Tekeningen</option></select>");
    qget(s.url, "titel", v, sizeof(v));
    put(&o, "<label for=titel>Titel</label><input id=titel name=titel placeholder=\"Nu in de lucht\" autocomplete=off value=\"");
    esc(e, sizeof(e), v); put(&o, e); put(&o, "\">");
    qget(s.url, "decor", decor, sizeof(decor));
    put(&o, "<label for=decor>Onderaan</label><select id=decor name=decor><option value=straat>Straat met huizen</option>");
    put(&o, "<option value=effen"); put(&o, sel(decor, "effen")); put(&o, ">Niets (effen)</option></select>");
    qget(s.url, "nacht", nacht, sizeof(nacht));
    put(&o, "<label for=nacht>Donker 's nachts</label><select id=nacht name=nacht><option value=auto>Vanzelf (zonsondergang)</option>");
    put(&o, "<option value=aan"); put(&o, sel(nacht, "aan")); put(&o, ">Altijd donker</option>");
    put(&o, "<option value=uit"); put(&o, sel(nacht, "uit")); put(&o, ">Altijd licht</option></select>");

    put(&o, "<details><summary>Adres van het beeld (gevorderd)</summary><label for=url>Adres</label><input id=url name=url value=\"");
    esc(e, sizeof(e), s.url);
    put(&o, e);
    put(&o, "\"><input type=hidden name=url0 value=\"");
    put(&o, e);
    put(&o,
        "\"><small>Pas je dit adres aan, dan geldt het in plaats van de weergave hierboven.</small></details>"
        "<button type=submit>Bewaren en herstarten</button></form></main>");
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_send(r, o.b, o.n);
    ESP_LOGI(TAG, "pagina %s verstuurd (%u bytes): %s", r->uri, (unsigned)o.n, esp_err_to_name(err));
    free(o.b);
    return err;
}

static void urldecode(char *s)
{
    char *o = s;
    for (; *s; s++) {
        if (*s == '+') *o++ = ' ';
        else if (*s == '%' && isxdigit((unsigned char)s[1]) && isxdigit((unsigned char)s[2])) {
            char h[3] = { s[1], s[2], 0 };
            *o++ = (char)strtol(h, NULL, 16);
            s += 2;
        } else *o++ = *s;
    }
    *o = 0;
}

static void field(char *body, const char *key, char *out, size_t cap)
{
    size_t kl = strlen(key);
    for (char *p = body; p && *p;) {
        char *amp = strchr(p, '&');
        if (!strncmp(p, key, kl) && p[kl] == '=') {
            size_t n = amp ? (size_t)(amp - p - kl - 1) : strlen(p + kl + 1);
            static char tmp[1200]; // gecodeerd is een adres tot drie keer zo lang
            if (n >= sizeof(tmp)) n = sizeof(tmp) - 1;
            memcpy(tmp, p + kl + 1, n);
            tmp[n] = 0;
            urldecode(tmp);
            strlcpy(out, tmp, cap);
            return;
        }
        p = amp ? amp + 1 : NULL;
    }
}

static void restart_later(void *arg)
{
    vTaskDelay(pdMS_TO_TICKS(1500));
    esp_restart();
}

static esp_err_t save(httpd_req_t *r)
{
    static char body[4096]; // twee adressen (url en url0) plus de keuzes; static: te groot voor de stack
    memset(body, 0, sizeof(body));
    int got = 0;
    while (got < r->content_len && got < (int)sizeof(body) - 1) {
        int n = httpd_req_recv(r, body + got, sizeof(body) - 1 - got);
        if (n <= 0) return ESP_FAIL;
        got += n;
    }
    settings_t s;
    settings_load(&s);
    char ssid[33] = "", ssid2[33] = "";
    field(body, "ssid", ssid, sizeof(ssid));
    field(body, "ssid2", ssid2, sizeof(ssid2));
    strlcpy(s.ssid, ssid[0] ? ssid : ssid2, sizeof(s.ssid)); // gekozen netwerk, anders de getypte naam
    field(body, "pass", s.pass, sizeof(s.pass));
    char url[384] = "", url0[384] = "";
    field(body, "url", url, sizeof(url));
    field(body, "url0", url0, sizeof(url0));
    bool okurl = !strncmp(url, "https://", 8) || !strncmp(url, "http://", 7);
    if (okurl && strcmp(url, url0)) {
        strlcpy(s.url, url, sizeof(s.url)); // adres zelf aangepast
    } else {
        // Adres opbouwen uit de keuzes; zelfde server en pad als nu
        char base[384], plaats[96] = "", oldp[96], straal[8] = "", weer[16] = "foto", titel[96] = "", decor[12] = "", nacht[8] = "auto", lat[16], lon[16];
        strlcpy(base, s.url[0] ? s.url : DEFAULT_URL, sizeof(base));
        char *qm = strchr(base, '?');
        if (qm) *qm = 0;
        field(body, "plaats", plaats, sizeof(plaats));
        field(body, "straal", straal, sizeof(straal));
        field(body, "weergave", weer, sizeof(weer));
        field(body, "titel", titel, sizeof(titel));
        field(body, "decor", decor, sizeof(decor));
        field(body, "nacht", nacht, sizeof(nacht));
        qget(s.url, "plaats", oldp, sizeof(oldp));
        qget(s.url, "lat", lat, sizeof(lat));
        qget(s.url, "lon", lon, sizeof(lon));
        char nu[384];
        strlcpy(nu, base, sizeof(nu));
        // Zelfde plaats als voorheen: de exacte coördinaten houden; anders zoekt de server de plaats op
        if (!strcasecmp(plaats, oldp) && lat[0] && lon[0]) { qput(nu, sizeof(nu), "lat", lat); qput(nu, sizeof(nu), "lon", lon); }
        qput(nu, sizeof(nu), "plaats", plaats);
        qput(nu, sizeof(nu), "straal", straal);
        if (strcmp(weer, "foto")) qput(nu, sizeof(nu), "weergave", weer);
        qput(nu, sizeof(nu), "titel", titel);
        if (!strcmp(decor, "effen")) qput(nu, sizeof(nu), "decor", decor);
        if (strcmp(nacht, "auto")) qput(nu, sizeof(nu), "nacht", nacht);
        qput(nu, sizeof(nu), "w", "1024");
        qput(nu, sizeof(nu), "h", "600");
        if (plaats[0]) strlcpy(s.url, nu, sizeof(s.url));
    }
    ESP_LOGI(TAG, "beeld: %s", s.url);
    settings_save(&s);
    ESP_LOGI(TAG, "wifi bewaard: %s", s.ssid);
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    httpd_resp_sendstr_chunk(r, HEAD);
    httpd_resp_sendstr_chunk(r, "<h1>Bewaard</h1><p>Het scherm herstart en maakt verbinding. Na een halve minuut verschijnen de vliegtuigen. "
                                "Lukt het niet, dan verschijnt deze uitleg opnieuw op het scherm.</p></main>");
    httpd_resp_sendstr_chunk(r, NULL);
    xTaskCreate(restart_later, "restart", 2048, NULL, 5, NULL);
    return ESP_OK;
}

static esp_err_t to_root(httpd_req_t *r, httpd_err_code_t e);
static esp_err_t rescan(httpd_req_t *r)
{
    int n = net_scan(nets, 16);
    if (n > 0 || !nnets) nnets = n; // niets gevonden: de vorige lijst houden
    return to_root(r, HTTPD_404_NOT_FOUND);
}

static esp_err_t to_root(httpd_req_t *r, httpd_err_code_t e)
{
    httpd_resp_set_status(r, "302 Found");
    httpd_resp_set_hdr(r, "Location", "http://192.168.4.1/");
    return httpd_resp_send(r, NULL, 0);
}

void portal_start(void)
{
    static bool on;
    if (on) return;
    on = true;
    nnets = net_scan(nets, 16);
    if (!nnets) { vTaskDelay(pdMS_TO_TICKS(1500)); nnets = net_scan(nets, 16); } // de wifi-chip is soms nog niet klaar
    net_start_ap();
    httpd_handle_t h;
    httpd_config_t c = HTTPD_DEFAULT_CONFIG();
    c.lru_purge_enable = true;
    c.stack_size = 8192;
    c.send_wait_timeout = 20; // trage wifi-verbinding via het toegangspunt
    c.recv_wait_timeout = 20;
    c.max_open_sockets = 7;
    if (httpd_start(&h, &c) != ESP_OK) {
        ESP_LOGE(TAG, "webserver start niet");
        return;
    }
    const httpd_uri_t get = { .uri = "/", .method = HTTP_GET, .handler = page };
    const httpd_uri_t post = { .uri = "/save", .method = HTTP_POST, .handler = save };
    httpd_register_uri_handler(h, &get);
    httpd_register_uri_handler(h, &post);
    const httpd_uri_t scan = { .uri = "/scan", .method = HTTP_GET, .handler = rescan };
    httpd_register_uri_handler(h, &scan);
    httpd_register_err_handler(h, HTTPD_404_NOT_FOUND, to_root);
    xTaskCreate(dns_task, "dns", 3072, NULL, 4, NULL);
    ESP_LOGI(TAG, "portaal op http://192.168.4.1");
}
