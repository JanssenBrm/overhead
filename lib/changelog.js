// Wat er nieuw is per versie van de software op het scherm. Het scherm toont dit bij de vraag om te updaten.
// Nieuwste bovenaan. Hou het kort: twee à drie regels per versie.
export const CHANGELOG = [
  { v: "1.5.5", notes: ["Bij het instellen kun je ook een adres invullen: straat en gemeente in één veld"] },
  { v: "1.5.4", notes: ["Geen geflikker meer: het beeld verschijnt in één keer, met de foto's erin", "Bij het instellen van de wifi kies je ook de plaats en de weergave"] },
  { v: "1.5.3", notes: ["Wifi instellen met je gsm: de pagina komt nu volledig door"] },
  { v: "1.5.2", notes: ["Wifi instellen met je gsm: de gevonden netwerken staan nu als lijst om aan te tikken"] },
  { v: "1.5.1", notes: ["De foto's van Planespotters worden nu echt getoond"] },
  { v: "1.5.0", notes: ["Foto's op schaal van de toestellen, zoals op de website", "Tik op de fotograaf voor de bron van de foto"] },
  { v: "1.4.0", notes: ["Foto's van de toestellen op het overzicht", "Zeldzame toestellen staan altijd vooraan"] },
  { v: "1.3.0", notes: ["Echte foto van het toestel op de detailkaart", "Met de naam van de fotograaf en een QR-code naar de foto"] },
  { v: "1.2.2", notes: ["Het scherm komt na het insteken van de stroom betrouwbaarder op"] },
  { v: "1.2.1", notes: ["Tikken op toestellen, titel en klok werkt", "Het scherm dimt 's nachts zoals bedoeld"] },
  { v: "1.2.0", notes: ["Nieuwe versies worden eerst gevraagd op het scherm", "Voortgangsbalk tijdens het installeren"] },
  { v: "1.1.0", notes: ["Tik op een vliegtuig voor de detailkaart", "Tik op de titel voor het verzamelboek, op de klok voor de radar"] },
  { v: "1.0.4", notes: ["Helderheid bijregelen door op het scherm te tikken"] },
  { v: "1.0.3", notes: ["De helderheid volgt de server"] },
  { v: "1.0.2", notes: ["De wifi komt na een herstart altijd terug"] },
];

const cmp = (a, b) => {
  const x = String(a).split(".").map(Number), y = String(b).split(".").map(Number);
  for (let i = 0; i < 3; i++) if ((x[i] || 0) !== (y[i] || 0)) return (x[i] || 0) - (y[i] || 0);
  return 0;
};

// Alle notities tussen de huidige versie (exclusief) en de nieuwe (inclusief)
export function notesBetween(from, to) {
  return CHANGELOG.filter((e) => cmp(e.v, from) > 0 && cmp(e.v, to) <= 0).flatMap((e) => e.notes);
}
