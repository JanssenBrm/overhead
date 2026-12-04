// Echte foto's van toestellen via de foto-API van Planespotters.net (https://www.planespotters.net/photo/api).
//
// De voorwaarden bepalen hoe dit werkt:
//  - wij (de server) halen alleen de JSON op (mag 24 uur bewaard worden);
//  - de foto zelf haalt het toestel dat hem toont rechtstreeks op (scherm of browser), ongewijzigd;
//    wij mogen hem niet ophalen, bewaren, verkleinen of in ons beeld verwerken;
//  - naam van de fotograaf zichtbaar naast de foto, en een link naar de foto (op het scherm: een QR-code);
//  - een herkenbare User-Agent met een adres.
// Daarom tekent de server alleen een plek (met de tekening als reserve) en zegt hij via X-Photo welke foto
// het scherm daar zelf mag neerzetten.

export const PHOTO_UA = "overhead/1.0 (+https://overhead-liart.vercel.app/)";
const DAY = 24 * 3600 * 1000;
const mem = new Map(); // hex -> { at, ttl, value }

const okUrl = (s, hosts) => {
  try {
    const u = new URL(s);
    return u.protocol === "https:" && hosts.some((h) => u.hostname === h || u.hostname.endsWith("." + h)) && s.length < 300 && !/[\s;,|]/.test(s);
  } catch (e) {
    return false;
  }
};

// { src, w, h (groot), small: { src, w, h }, link, by } of null als er geen (bruikbare) foto is
export async function photoFor(hex) {
  hex = String(hex || "").toLowerCase();
  if (!/^[0-9a-f]{6}$/.test(hex)) return null;
  const m = mem.get(hex);
  if (m && Date.now() - m.at < m.ttl) return m.value;
  let value = null, ttl = DAY;
  try {
    const r = await fetch(`https://api.planespotters.net/pub/photos/hex/${hex}`, {
      headers: { "User-Agent": PHOTO_UA, Accept: "application/json" },
      signal: AbortSignal.timeout(4000),
    });
    if (!r.ok) {
      console.warn("planespotters", hex, r.status);
      ttl = 10 * 60 * 1000; // niet blijven aandringen
    } else {
      const j = await r.json();
      const p = Array.isArray(j.photos) ? j.photos[0] : null;
      // Groot (280 px hoog) voor de detailkaart, klein (200 px breed) voor het overzicht
      const pick = (t) => {
        const w = Number(t?.size?.width), h = Number(t?.size?.height);
        return t && okUrl(t.src, ["plnspttrs.net", "planespotters.net"]) && w > 0 && h > 0 ? { src: t.src, w, h } : null;
      };
      const big = pick(p?.thumbnail_large), small = pick(p?.thumbnail);
      if ((big || small) && okUrl(p.link, ["planespotters.net"])) {
        value = { ...(big || {}), small, link: p.link, by: String(p.photographer || "").slice(0, 60) };
      }
    }
  } catch (e) {
    console.warn("planespotters", hex, String(e));
    ttl = 10 * 60 * 1000;
  }
  mem.set(hex, { at: Date.now(), ttl, value });
  if (mem.size > 2000) mem.delete(mem.keys().next().value);
  return value;
}
