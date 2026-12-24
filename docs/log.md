# Directory Update Log

## 2026-12-24
* **Update**: Altitudes in metres everywhere (screen and website); the detail card keeps feet as small secondary text.
* **Update**: Frame render CPU cut from ~500 to ~170 ms (6 aircraft): text widths cached, no PNG round trip for jpg. Needed because one screen at 1/min is 43 200 frames a month and Vercel Hobby includes 4 CPU-hours.
* **Update**: Refresh every minute at night too (was 900 s); the clock looked frozen in the evening.

## 2026-12-23
* **Update**: One field for place or address (`plaats=Kerkstraat 12, Mol`): `lib/geo.js`, firmware 1.5.5, "Zoek als adres" button on the website and /installeer. Fixed uninitialised form fields and a too small decode buffer in the setup portal; URL limit 256 -> 384.
* **Fix**: Firmware 1.5.4: no more flicker each minute: frame decoded into memory, photos blitted there, then shown once (`display_decode_frame` / `display_present`); photo download timeout 5 s.
* **Update**: Setup portal also sets place, radius, view, title, decor and night mode; it builds the frame URL (`plaats` without lat/lon when the place changed). `/api/frame` geocodes `plaats` when lat/lon are missing (Open-Meteo, BE then NL first, "Mol, Nederland" picks the country; cached a day).
* **Fix**: Firmware 1.5.3: setup page stopped after "Ander netwerk" on Bram's iPhone (16 small chunks); now built in one buffer and sent at once with Content-Length, longer send timeout, send result logged.
* **Fix**: Firmware 1.5.2: setup portal lists found networks as radio buttons (a datalist showed nothing on Bram's phone), "Ander netwerk" field, /scan to search again, scan retried once at start and its result logged.

## 2026-12-05
* **Fix**: Aircraft without a photo in the photo view get the same paper card, with the drawing in the photo box (`a.photo = { none: true }`).
* **Update**: Radar list shows a small photo per aircraft (first 8 rows).
* **Update**: Logbook shows photos of the first-sighted aircraft per type; book records store `hex`.
* **Update**: Overview photo items as paper cards matching the boarding pass; route as airport codes with a plane icon.
* **Update**: Detail page redesigned as a boarding pass (firmware ≥ 1.5.0, browser); old layout kept as `pageDetailClassic`.
* **Update**: Photo view layout chosen dynamically (rows × ratio × caption position) to maximise photo area; fixed two-row rule removed.
* **Update**: Photo view: from 4 aircraft at least two rows (Bram's choice, trial); photos cropped 2:1 so two rows fit.
* **Update**: Photo at least as wide as its caption, so everything aligns with the photo edges.
* **Update**: Photo cards left-aligned, compass on the right edge.
* **Update**: Photo caption rebuilt as a block (large compass + distance left, details right); caption-beside-photo layout removed again.
* **Update**: Photo view can put the caption beside the photo; chosen automatically when that gives larger photos.
* **Update**: Photo view caption compacted with icons: direction, distance, trend and altitude on one line; badge becomes a coloured star.
* **Update**: Photo view on the overview shows departure → destination again (only the direction line is left out).

## 2026-12-04
* **Update**: Photos confirmed working on the screen with firmware 1.5.1.
* **Update**: Firmware 1.5.1: Planespotters photos are progressive JPEGs, which the P4 hardware decoder rejects ("Only baseline-DCT is supported", seen on the screen); decoded in software with stb_image (public domain) instead. Grey placeholder boxes removed.
* **Update**: Photos to scale on the overview (like the website): firmware 1.5.0 scales and centre-crops (`,1` in `X-Photos`).
* **Update**: Photo cards without QR codes: tap the photographer credit for a source page with the QR (`pagina=b<hex>`); overview grid now 4 × 2.
* **Update**: Photo view (`weergave=foto`, now the default) on the overview: grid of Planespotters.net thumbnails, `X-Photos` header, firmware 1.4.0 (see `/api/frame.md`).
* **Update**: Real aircraft photos (Planespotters.net) on the detail page: `X-Photo` header, firmware 1.3.0 fetches and places the photo itself; browser preview overlays it (see `/api/frame.md`).

## 2026-11-28
* **Update**: Black screen after replug fixed: flashed firmware 1.2.2 (LDO4 for the panel) on the attached screen, 4/4 power replugs OK.
* **Creation**: OKF v0.2 documentation bundle in `docs/` covering system, API, lib, web pages, firmware and playbooks.
* **Update**: Black screen after replug reproduced on firmware 1.2.1: firmware healthy, backlight on, panel shows nothing (see `/work/status.md`).
* **Update**: Started investigating the intermittent black screen after power replug (see `/work/status.md`).
