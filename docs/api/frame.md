---
type: API Endpoint
title: GET /api/frame
description: Server-side renderer that draws the whole screen as one image (SVG → resvg → PNG/JPEG) for the ESP32-P4 frame, with control headers and touch hotspots.
resource: https://overhead-liart.vercel.app/api/frame
tags: [api, frame, rendering, screen]
generated: { by: claude-code/claude-opus-5-5, at: 2026-12-04T13:00:00Z }
---
Source: `api/frame.js` (~940 lines). Biggest and most delicate file in the repo.
Uses [adsb](/lib/adsb.md), [art](/lib/art.md), [sky + scenery](/lib/scenery.md), [book](/lib/book.md),
[painting](/api/painting.md) and [changelog](/lib/changelog.md).

# Parameters

| Param | Values / default |
|-------|------------------|
| `lat`, `lon` | default 51.2387, 5.1159 (Dessel) |
| `straal` (or `radius`) | km, 5–250, default 40 |
| `plaats`, `titel` | place label (max 40), title (max 60, default "Nu in de lucht") |
| `w`, `h` | 200–2400, default 1024 × 600 (portrait: `w=600&h=1024`) |
| `weergave` | `schilderij` (default; falls back to illustration until a painting exists) or `illustratie` |
| `nacht` | `auto` (sun phase at the place), `aan`, `uit` |
| `decor` | `straat` (default: live sky + street band) or `effen` |
| `format` | `png` (default), `jpg` (screen, ≈ 75 KB, q88), `rgb565`, `rgb565be`, `svg` |
| `pagina` | none = overview; `detail` (+`hex`), `radar`, `boek`, `update` (+`naar`, `stap` = vraag/bezig/mislukt) |

# Pages

- **overzicht**: all aircraft (max 40) laid out to scale; badges *zeldzaam* (`RARE` set), *militair*; alert border when one is in view.
- **detail**: big image, route on a zoomed map with country borders (`lib/world.json`, great-circle path), altitude, speed, look direction + elevation angle, dimensions, first flight.
- **radar**: range rings, nearby airports, aircraft with headings.
- **boek**: collection book of types seen this year at this place + wish list (`WISH`).
- **update**: firmware update prompt (*Later* / *Installeren*), progress, failure message; release notes from `lib/changelog.js` between current (from User-Agent) and `naar`.

# Response headers (contract with the firmware)

| Header | Meaning |
|--------|---------|
| `X-Night` | `1` at night |
| `X-Refresh` | seconds until next fetch: 60 by day, 900 at night, 30 on error, page-specific otherwise |
| `X-Brightness` | backlight 0–100: day 45 (60 with alert), night 3 (8 with alert) |
| `X-Aircraft` | aircraft count |
| `X-Page` | rendered page name |
| `X-Hotspots` | `id:x,y,w,h;…` touch zones. ids: hex code → detail, `@boek`, `@radar`, `@terug`, `@later`, `@installeren` |
| `X-Photos` | All photos on this image, `x,y,w,h[,1];https://…` joined by `|`; `,1` = scale and centre-crop to fill the box (firmware ≥ 1.5.0, browser `object-fit: cover`). The client (firmware ≥ 1.4.0, browser preview) fetches each Planespotters.net photo itself and places it unchanged. The SVG holds a placeholder with the drawing and the photographer credit; tapping the credit (hotspot `@b<hex>`) opens `pagina=b<hex>`, a source page with a large QR code to the photo. |
| `X-Photo-Links` | Planespotters.net pages of those photos, same order, joined by `|`. |
| `X-Photo` / `X-Photo-Link` | Detail page only: the first photo, for firmware 1.3.x. |

The firmware parses these in `firmware/main/main.c` (`on_http`, `parse_hotspots`, `open_hotspot`); see
[firmware](/firmware/overview.md). Changing header names or hotspot ids is a **breaking change** for deployed screens.

# Screen-specific behaviour

When the User-Agent is `overhead-scherm/<ver>`: daytime background is mixed toward paper colour `#cdc5b6`,
JPEG gets a gamma LUT (`GAMMA` 1.45, ceiling 232) for the IPS panel, and the version is drawn small bottom-right.
`Vary: User-Agent`; `Cache-Control: public, s-maxage=20, stale-while-revalidate=40`.

Paintings are turned into cut-outs (`paintings/cut-v2/` in Blob); at most 2 missing paintings are started per
frame in the background via `waitUntil`. Rendering the overview also records sightings in the [book](/lib/book.md).

# Examples

```
/api/frame?lat=51.2387&lon=5.1159&straal=40&plaats=Dessel&titel=Nu%20in%20de%20lucht&w=1024&h=600&format=jpg
```

# Photos (lib/photos.js)
Planespotters.net photo API terms (https://www.planespotters.net/photo/api) drive the design: the server may only fetch
and cache the JSON (24 h); the displaying client must fetch the image itself, show it unchanged (no resize/crop/re-host,
no storing beyond display), show the photographer next to it and, on a device without clickable surface, a QR code to
the photo page; non-browser clients send a descriptive User-Agent with a contact URL. Only `thumbnail_large`
(280 px high) on the detail page and `thumbnail` (200 px wide) on the overview, both at native size.
`weergave=foto` is the default view. Firmware ≥ 1.5.0 and browsers get the to-scale layout like the website (photo
width = length × k / 0.75, cropped to fill, max 420 px). The layout is chosen dynamically: 1–5 rows × photo ratio 3:2 / 1.75 / 2 / 2.3 × caption
under or beside the photo; the candidate whose photos cover the most screen area wins. Leftover space is spread
evenly between cards (max 140 px) and rows (max 70 px).. Photo cards are aligned to the photo edges: the photo is at least as wide as the details beneath it (so small
aircraft lose some of their relative size), details and credit start at its left edge, the compass ends at its right edge. Details on the left: name (coloured
star for special aircraft), model, route (airport codes when city names are long), altitude with
climb/descend/cruise arrow; on the right edge of the card a large compass (arrow = where to look, green approaching,
orange overhead) with the distance small beneath; then the photographer credit. Each photo item sits on a paper card (same paper as the boarding pass, dark at night);
with a known route the first line is FROM ✈ TO in airport codes, then model, then the callsign small. Items sit 30 px
apart (rows 26 px) to leave room for the card edge.. Firmware 1.4.x
gets a grid of up to 8 unscaled cards (4 × 2 on 1024 × 600), special
aircraft first, then nearest; the rest is counted in a line below. Firmware < 1.4.0 gets `schilderij` instead.
Bram chose not to show a QR code next to every photo: the credit line carries a small QR icon and a tap opens the
source page with the QR (5 px per module, ECC L). Whether "tap to reveal" counts as an obvious way to reach the
original under the Planespotters terms is an interpretation, not confirmed with Planespotters.

Bram chose to scale and crop photos like the website does (2026-12-04), knowing the terms may require them unchanged.

# Detail page as a boarding pass (pageDetail)
Firmware ≥ 1.5.0 and browsers (landscape only) get the detail page as a boarding pass: paper ticket with a coloured
band (airline or operator; badge colour for special aircraft), big FROM → TO airport codes with city names and a
progress line with the aircraft at its position along the route, the photo (2:1, cropped, `,1` in `X-Photos`) with
altitude/speed/size beside it, a bottom strip (type, registration, callsign, first flight), a perforation with
notches, and a stub with the route map, a compass (where to look) and a decorative barcode from the callsign.
Older firmware and portrait screens keep `pageDetailClassic`.

# Logbook (pagina=boek) with photos
Book records now store the `hex` of the first sighting (older records get it the next time that type is seen; one
extra Blob write per type). Firmware ≥ 1.5.0 and browsers show the Planespotters photo of that aircraft on the first
8 cards (the screen keeps 8 photos in memory), cropped to the card; the date line carries "foto <photographer>"
(first name abbreviated when needed). Tapping a card with a photo opens its source page (`@b<hex>`). Cards are taller
(118 px), so 2 rows (12 cards) fit instead of 3.

# Radar list with photos
Firmware ≥ 1.5.0 and browsers: each list row starts with a 68 × 34 photo (cropped) of that aircraft for the first 8
rows (screen photo limit), a drawing otherwise; a coloured bar left of it shows climb/descend/cruise; the photographer
follows the model. Rows are 44 px instead of 38.

# Place or address (lib/geo.js)
Without lat/lon, `plaats` may be a town ("Mol"), town + country ("Mol, Nederland") or an address ("Kerkstraat 12, Mol").
Towns: Open-Meteo. Addresses: Nominatim (max 1 request/s, own User-Agent, no autocomplete, attribution on the website).
Each answer is stored in Blob as `geo/v1/<sha256 of the text>.json` (coordinates and town only), because the screen asks
every minute; not found is retried after 7 days, an outage after 10 minutes. The screen only ever shows the town.
Unknown street: the town is used and the header says ADRES NIET GEVONDEN.
