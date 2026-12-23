// Plaats of adres -> coördinaten. Eén tekstveld voor allebei: "Mol", "Mol, Nederland" of "Kerkstraat 12, Mol".
//  - plaatsen: Open-Meteo geocoding;
//  - adressen: Nominatim (OpenStreetMap). De regels daar (operations.osmfoundation.org/policies/nominatim):
//    hoogstens 1 vraag per seconde, een herkenbare User-Agent, bronvermelding, geen automatisch aanvullen tijdens
//    het typen, en dezelfde vraag niet blijven herhalen. Het scherm vraagt elke minuut een beeld, dus elk
//    antwoord wordt in Blob bewaard, onder een hash: de straat zelf staat nergens in de opslag.
import { createHash } from "node:crypto";
import { get, put } from "@vercel/blob";

const UA = "overhead/1.0 (+https://overhead-liart.vercel.app/)";
const DAY = 86400000;
const mem = new Map(); // tekst -> { at, ttl, v }
const blobOn = () => !!process.env.BLOB_READ_WRITE_TOKEN;
const pathFor = (key) => `geo/v1/${createHash("sha256").update(key).digest("hex").slice(0, 32)}.json`;
const r4 = (x) => Math.round(Number(x) * 1e4) / 1e4;
const low = (s) => String(s || "").trim().toLowerCase();

async function towns(name) {
  const r = await fetch(`https://geocoding-api.open-meteo.com/v1/search?name=${encodeURIComponent(name)}&count=10&language=nl&format=json`, { signal: AbortSignal.timeout(4000) });
  if (!r.ok) throw new Error(`open-meteo ${r.status}`);
  return (await r.json()).results || [];
}
const asTown = (p) => p && { lat: r4(p.latitude), lon: r4(p.longitude), name: p.name };
const nearest = (list) => list.find((p) => p.country_code === "BE") || list.find((p) => p.country_code === "NL") || list[0];

let turn = Promise.resolve();
function nominatim(params) {
  const run = async () => {
    const r = await fetch(`https://nominatim.openstreetmap.org/search?${new URLSearchParams({ format: "jsonv2", addressdetails: "1", limit: "5", "accept-language": "nl", ...params })}`, {
      headers: { "User-Agent": UA },
      signal: AbortSignal.timeout(5000),
    });
    if (!r.ok) throw new Error(`nominatim ${r.status}`);
    return r.json();
  };
  const p = turn.then(run);
  turn = p.catch(() => {}).then(() => new Promise((ok) => setTimeout(ok, 1100))); // hoogstens 1 per seconde
  return p;
}

// Adressen zoeken; België eerst. label = straat en gemeente, name = alleen de gemeente (die komt op het scherm)
export async function findAddresses(text) {
  let list = await nominatim({ q: text, countrycodes: "be,nl" });
  if (!list.length) list = await nominatim({ q: text });
  const typed = text.split(",").slice(1).map(low);
  return list
    .map((x) => {
      const a = x.address || {};
      const names = [a.village, a.town, a.city, a.municipality].filter(Boolean);
      const name = names.find((n) => typed.some((t) => t.replace(/^\d{4}\s*\w{0,2}\s+/, "") === low(n))) || names[0] || "";
      const street = [a.road || a.pedestrian || a.hamlet, a.house_number].filter(Boolean).join(" ");
      return { lat: r4(x.lat), lon: r4(x.lon), name, label: [street, name, a.country].filter(Boolean).join(", "), cc: a.country_code };
    })
    .sort((p, q) => (q.cc === "be") - (p.cc === "be"));
}

async function lookup(text) {
  const parts = text.split(",").map((s) => s.trim()).filter(Boolean);
  if (parts.length === 1) {
    const t = nearest(await towns(parts[0]));
    if (t) return asTown(t);
  } else {
    // "Mol, Nederland": plaats met een land erachter
    const want = low(parts.at(-1));
    const list = parts.length === 2 ? await towns(parts[0]) : [];
    const t = list.find((p) => low(p.country) === want);
    if (t) return asTown(t);
  }
  let failed = false;
  try {
    const a = (await findAddresses(text))[0];
    if (a) return { lat: a.lat, lon: a.lon, name: a.name || parts.at(-1) };
  } catch (e) {
    failed = true;
    console.warn("adres opzoeken", String(e)); // bewust zonder het adres
  }
  // Adres niet gevonden: dan de gemeente zelf, met een melding op het scherm
  for (const p of parts.slice(1).reverse()) {
    const t = nearest(await towns(p.replace(/^\d{4}\s*(?:[a-z]{2}\s+)?/i, "")));
    if (t) return { ...asTown(t), approx: true, failed };
  }
  return { missing: true, failed };
}

// { lat, lon, name, approx? } of { missing: true }
export async function resolvePlace(input) {
  const text = String(input || "").replace(/\s+/g, " ").trim().slice(0, 120), key = low(text);
  if (!key) return { missing: true };
  const hit = mem.get(key);
  if (hit && Date.now() - hit.at < hit.ttl) return hit.v;
  const keep = (v, ttl) => {
    mem.set(key, { at: Date.now(), ttl, v });
    if (mem.size > 500) mem.delete(mem.keys().next().value);
    return v;
  };
  if (blobOn()) {
    try {
      const r = await get(pathFor(key), { access: "private" });
      if (r && r.statusCode === 200) {
        const s = JSON.parse(await new Response(r.stream).text());
        if (!(s.v.approx || s.v.missing) || Date.now() - s.at < 7 * DAY) return keep(s.v, DAY);
      }
    } catch (e) { /* nog niet bewaard */ }
  }
  let v;
  try {
    v = await lookup(text);
  } catch (e) {
    console.warn("plaats opzoeken", String(e));
    return keep({ missing: true }, 5 * 60000);
  }
  const { failed, ...res } = v;
  if (failed) return keep(res, 10 * 60000); // storing: straks opnieuw proberen
  if (blobOn()) {
    await put(pathFor(key), JSON.stringify({ at: Date.now(), v: res }), { access: "private", contentType: "application/json", addRandomSuffix: false, allowOverwrite: true })
      .catch((e) => console.warn("plaats bewaren", String(e)));
  }
  return keep(res, DAY);
}
