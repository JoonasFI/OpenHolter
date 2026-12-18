# Tallennemuoto

🇬🇧 [In English](FORMAT.en.md)

Tämä sivu kuvaa, miten OpenHolter tallentaa Polar H10 -vyön datan levylle. Muoto on avoin. Mikä tahansa
tallennin, esimerkiksi puhelinsovellus tai oma laite, voi tuottaa tallenteita, jotka OpenHolter tuo ja analysoi.
Lukijan ja kirjoittajan koodi on tiedostossa [`openholter/storage.py`](../openholter/storage.py).

Muodon versio on `format: 1`.

## Kansio

Jokainen tallenne on oma kansionsa. Kansion nimi on tallenteen tunnus, eli aloitusaika paikallisena aikana
muodossa `VVVV-KK-PP_hhmmss`.

```
2026-12-10_182415/
  meta.json            tallenteen tiedot, kirjoitetaan uudelleen kokonaan jokaisen muutoksen jälkeen
  chunk-0000.rec.gz    raakadata, yksi tiedosto tallennustuntia kohden
  chunk-0001.rec.gz
  recorder.jsonl       valinnainen: tallentimen oma tapahtumaloki (vanhemmissa phone.jsonl)
  cache/               OpenHolterin johdettua dataa, voi poistaa
```

## Raakadata: `chunk-NNNN.rec.gz`

Gzip-virta, jossa on peräkkäisiä tietueita. Jokaisessa tietueessa on 21 tavun otsake ja sen perässä hyötykuorma:

| Kenttä | Tyyppi | Selitys |
|---|---|---|
| `tag` | u8 | 1 = PMD-datailmoitus, 2 = Heart Rate Measurement -ilmoitus |
| `conn` | u16 | Bluetooth-yhteyden numero tallenteen sisällä (0, 1, 2…) |
| `length` | u16 | hyötykuorman pituus tavuina |
| `wall_ns` | i64 | vastaanottohetki, Unix-aika nanosekunteina |
| `mono_ns` | i64 | vastaanottohetki tallentimen monotonisella kellolla, nanosekunteina |
| hyötykuorma | `length` tavua | ilmoitus täsmälleen sellaisena kuin vyö sen lähetti |

Kaikki luvut ovat little-endian-muotoisia (Pythonin `struct`-muoto `<BHHqq`).

Hyötykuorma tallennetaan muuttamattomana, jotta purkua voidaan parantaa myöhemmin ilman uutta tallennusta.

- **Tag 1, PMD-data:** `[mittaustyyppi, aikaleima u64 (ns, kehyksen viimeinen näyte), kehystyyppi, näytteet…]`.
  EKG:ssä (mittaustyyppi 0) näytteet ovat int24-lukuja mikrovoltteina. Kiihtyvyydessä (mittaustyyppi 2) jokaisella
  näytteellä on x, y ja z milli-G:nä. Ks. Polarin [PMD-määrittely](https://github.com/polarofficial/polar-ble-sdk)
  ja [`openholter/pmd.py`](../openholter/pmd.py).
- **Tag 2, syke:** Bluetoothin standardi Heart Rate Measurement (0x2A37). Siinä ovat syke, RR-välit ja ihokontaktin
  tila.

Näytteiden ajat lasketaan vyön omista PMD-aikaleimoista, jotka sidotaan `wall_ns`-kelloon. Siksi Bluetoothin
viive ei siirrä näytteitä.

**Kirjoittajalle:** tee gzipin synkronointihuuhtelu (`Z_SYNC_FLUSH`) muutaman sekunnin välein. Silloin kaikki siihen
asti kirjoitettu on luettavissa, ja kaatuminen menettää vain viimeiset sekunnit. Lukija sietää katkenneen viimeisen
lohkon. Aloita uusi chunk-tiedosto tunnin välein ja lisää sen nimi `meta.json`-tiedoston `chunks`-listaan.

## `meta.json`

```json
{
  "id": "2026-12-10_182415",
  "format": 1,
  "state": "closed",
  "started_at": "2026-12-10T18:24:15+02:00",
  "started_wall_ns": 1796919855238157000,
  "ended_at": "2026-12-10T20:54:15+02:00",
  "ended_wall_ns": 1796928855238157000,
  "end_reason": "manual stop",
  "manual_start": true,
  "device": {"name": "Polar H10 1234ABCD", "address": "…", "model": "…", "firmware": "…", "battery": 87,
             "features": ["ecg", "acc"]},
  "settings": {"ecg_sample_rate": 130, "acc_sample_rate": 50, "acc_range_g": 4, "acc_resolution": 16},
  "recorder": {"kind": "desktop", "app_version": "0.8.0", "hardware": "arm64", "os": "macOS-15.6-arm64"},
  "connections": [
    {"conn": 0, "connected_at": "…", "connected_wall_ns": 0, "disconnected_at": "…",
     "disconnected_wall_ns": 0, "reason": "session closed"}
  ],
  "events": [
    {"id": "57221655", "kind": "symptom", "t": "…", "wall_ns": 0, "note": "valinnainen teksti"}
  ],
  "chunks": ["chunk-0000.rec.gz", "chunk-0001.rec.gz"]
}
```

| Kenttä | Selitys |
|---|---|
| `id` | sama kuin kansion nimi |
| `format` | muodon versio, nyt `1` |
| `state` | `recording` tai `closed`. Vain suljetun tallenteen voi tuoda. |
| `started_*`, `ended_*` | alku ja loppu ISO 8601 -aikana ja Unix-nanosekunteina. Keskeneräisessä tallenteessa `ended_*` on `null`. |
| `end_reason` | vapaa teksti. OpenHolter suomentaa tunnetut syyt (`manual stop`, `user`, `strap not seen for N min`, `no skin contact`, `write error`, `storage full`, `interrupted`) ja näyttää muut sellaisenaan. |
| `manual_start` | aloitettiinko tallennus käsin vai automaattisesti |
| `device` | vyön tiedot, kaikki kentät valinnaisia |
| `settings` | näytetaajuudet, joilla mittaukset käynnistettiin. Analyysi käyttää `ecg_sample_rate`- ja `acc_sample_rate`-arvoja. |
| `connections` | yksi rivi jokaista Bluetooth-yhteyttä kohden. Numero `conn` vastaa tietueiden `conn`-kenttää. Avoimen yhteyden `disconnected_*` ja `reason` ovat `null`. |
| `recorder` | millä tallenne tehtiin. `kind` on `desktop` (OpenHolter tietokoneella), `ios` (iPhone-sovellus) tai `esp32` (oma tallennin). `app_version`, `hardware` ja `os` ovat vapaata tekstiä. Jos kenttä puuttuu, OpenHolter päättelee lajin: `phone`-objekti tarkoittaa iPhonea, `"recorder": "openholter-band…"`-merkkijono ESP32-tallenninta ja muuten tietokonetta. |
| `events` | tapahtumat. `kind: "symptom"` on oiremerkintä, jolla voi olla `note`. Muut lajit (esim. `resumed`) ovat tiedoksi. |
| `chunks` | chunk-tiedostot aikajärjestyksessä |

Kirjoita `meta.json` atomisesti: ensin väliaikaiseen tiedostoon ja sitten nimeä se. Arvot, joita ei tiedetä,
kirjoitetaan `null`-arvoina eikä niitä jätetä pois.

Tallennin voi lisätä omia kenttiään. OpenHolter ohittaa kentät, joita se ei tunne. Esimerkiksi puhelimella tehdyssä
tallenteessa voi olla `phone`-objekti, jossa on tallentimen tilastoja.

## `recorder.jsonl` (valinnainen)

Tallentimen oma tapahtumaloki, yksi JSON-objekti riviä kohden. Jokaisella rivillä on vähintään `kind`, `t` (ISO 8601)
ja `wall_ns`. Analyysi ei käytä tätä tiedostoa. Se säilytetään tuonnissa, jotta tallentimen ongelmia voi selvittää
jälkikäteen. Vanhemmissa puhelintallenteissa sama loki on nimellä `phone.jsonl`.

## Tuonti

OpenHolter tuo zip-tiedoston tai kansion (Tallenteet-sivun Tuo tallenne- ja Tuo kansio -painikkeet, raahaus mihin
tahansa sovelluksen kohtaan tai `python -m openholter import polku`). Zipissä tai kansiossa voi olla yksi tallennekansio,
sama kerran sisäkkäin tai useita tallenteita, esimerkiksi tallentimen koko `sessions`-kansio. Jokainen kansio, jossa on
`meta.json`, on yksi tallenne, ja sen tunnus luetaan `meta.json`-tiedostosta. Kansion nimellä ei ole väliä, joten
uudelleen nimetty kansio ("… 2") kelpaa. Mukaan otetaan vain `meta.json`, `recorder.jsonl`, `phone.jsonl` ja
chunk-tiedostot. Jo tuodut tallenteet ohitetaan. Tallenne hylätään, jos se on yhä käynnissä (`state` ei ole `closed`)
tai jokin `chunks`-listan tiedosto puuttuu. Lopuksi näytetään yksi yhteenveto kaikista.
