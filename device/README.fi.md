# OpenHolter-nauhuri: oma pyöreä laite

🇬🇧 [In English](README.md)

Pieni erillinen EKG-nauhuri Polar H10 -vyölle. Se toimii Wavesharen ESP32-S3-Touch-AMOLED-1.75C-levyllä, joka on valmis
kehityslevy pyöreällä kosketusnäytöllä. Laite yhdistää vyöhön Bluetoothilla, näyttää EKG:n ja sykkeen ja tallentaa
mittauksen omaan muistiinsa. Lopuksi tallenne siirretään USB-kaapelilla tietokoneelle, ja OpenHolter analysoi sen.

![Live-näkymä, oiremerkintä ja himmeä teema](docs/device.png)

*Kuvat ovat simulaattorista, eivät oikeaa potilasdataa.*

> [!IMPORTANT]
> **Beta, tutkimus- ja omaan käyttöön. Ei lääkinnällinen laite.** Laite ei tee diagnooseja, ei hälytä eikä korvaa lääkärin arviota.
> Hätätilanteessa soita 112.
>
> Tämä on itsenäinen projekti. Se ei ole Wavesharen eikä Polarin tuote, eivätkä ne ole hyväksyneet sitä.

## Miksi erillinen nauhuri

Tietokoneen pitää pysyä vyön Bluetooth-kantaman sisällä. Pieni laite kulkee mukana, joten voit nauhoittaa myös töissä, kävelyllä
tai matkalla ilman, että tietokone on lähellä tai puhelimen akku kuluu. Levy sopii tähän hyvin:

- **Kaikki samalla levyllä:** näyttö, kosketus, Bluetooth, muisti ja akunhallinta. Juottamista tai erillisiä osia ei tarvita.
- **Tilaa tallenteelle:** tallenteille on varattu 27 Mt. Tunti vie noin 2 Mt, joten kerralla mahtuu noin 15 tuntia. Täysi vuorokausi ei mahdu.
- **Näyttö, jonka lukee vilkaisulla:** tallennuksen tila, syke ja EKG sekä painike oireen merkitsemiseen.
- **Avoin:** tallennemuoto on [dokumentoitu](../docs/FORMAT.md) ja laiteohjelmisto on tässä kansiossa, joten voit muuttaa molempia.

| Osa | |
|---|---|
| Levy | Waveshare ESP32-S3-Touch-AMOLED-1.75C |
| Suoritin | ESP32-S3, 32 Mt flash-muistia, 8 Mt PSRAM-muistia |
| Näyttö | 1,75 tuuman pyöreä AMOLED, 466 × 466, CO5300 |
| Kosketus | CST9217 |
| Virranhallinta | AXP2101 |
| Vyö | Polar H10 (EKG 130 Hz, kiihtyvyys 50 Hz, syke) |

**Akunkesto:** emme ilmoita vielä lukemaa. Kesto riippuu akusta, kirkkaudesta ja siitä, kuinka usein näyttö on päällä.
Jos rakennat laitteen, kerro [GitHubin issueissa](https://github.com/JoonasFI/OpenHolter/issues), mitä akkua käytit ja kuinka kauan se kesti.
Älä julkaise EKG:täsi tai muita terveystietojasi.

## Käyttö

1. Kostuta vyön elektrodit ja pue vyö. Valitse oma vyösi laitteen asetuksista.
2. Paina aloituspainiketta tai anna tallennuksen alkaa itsestään, kun ihokontakti on ollut vakaa 10 sekuntia.
3. Paina *Merkitse oire*, kun tunnet jotain. Merkinnän voi perua viiden sekunnin ajan.
4. Lopeta pitämällä yläreunan tilariviä pohjassa ja vahvistamalla. Näyttö lukittuu tallennuksen aikana: avaa se pitämällä lukkoa pohjassa.
5. Kytke laite tietokoneeseen USB-datakaapelilla. Se näkyy levynä nimeltä **OPENHOLTER**.
6. Vedä tallenteen kansio levyltä OpenHolterin Tallenteet-sivulle tai valitse siellä tuonti. Poista levy tietokoneelta ennen
   kuin irrotat kaapelin.

Levy on käytettävissä vain, kun tallennus ei ole käynnissä.

Laitetta voi kokeilla ilman vyötä kytkemällä asetusten lopusta päälle *Demovyön*. Se näyttää simuloitua EKG:tä, ja sen tallenteissa
lukee "Demo".

## Tunnetut rajoitukset

- **Testaus on vielä suppeaa.** Paritusta, datan kulkua ja lyhyitä tallenteita on kokeiltu oikealla laitteella ja oikealla H10:llä.
  Vielä varmistamatta ovat oikean vyön tallenteen siirto laitteesta OpenHolteriin, monen tunnin tallennus, vyön uudelleenyhdistyminen kesken tallennuksen, sammutus asetuksista ja akun
  loppuminen. Älä luota laitteeseen ainoana tallentimena.
- PWR-painikkeen pitkä painallus katkaisee virran sulkematta tallennetta. Tallennus jatkuu tai suljetaan seuraavassa käynnistyksessä,
  ja viimeiset hetket voivat puuttua.
- Jos poistat levyn tietokoneelta ja tallennat kaapeli kiinni, levy palaa vasta, kun kytket kaapelin uudelleen.
- Tallenteet ovat laitteessa salaamattomina. Kuka tahansa, joka kytkee laitteen tietokoneeseen, voi lukea ne.
- Laitteen käyttöliittymä on toistaiseksi vain suomeksi.
- Levyssä ei ole reaaliaikakelloa. Virtakatkon jälkeen aika pitää asettaa uudelleen tietokoneelta tai käsin. Jos tallennus alkoi
  ennen ajan asettamista, OpenHolter merkitsee kellonajat arvioiksi. Kesto on silti oikein.
- Liikkeen (paikallaan, kävely, juoksu) ja pystyasennon rajoja ei ole tarkistettu kunnolla oikealla vyöllä.
- Laiteohjelmisto pitää kääntää ja asentaa lähdekoodista.

## Kääntäminen ja asennus

Tarvitset macOS:n tai Linuxin ja [ESP-IDF:n](https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32s3/get-started/) version 5.5
kansiossa `~/esp/esp-idf-v5.5`. `tools/flash.sh`-komentoa on käytetty vain macOS:llä. Hae ensin LVGL-grafiikkakirjasto, jota ei säilytetä tässä repossa:

```bash
cd device
tools/get_lvgl.sh
```

Käännä sitten:

```bash
. ~/esp/esp-idf-v5.5/export.sh
idf.py -C firmware set-target esp32s3
idf.py -C firmware build
```

**Ensimmäisellä kerralla** levyssä on vielä tehtaan ohjelma. Vie se lataustilaan: irrota kaapeli, pidä PWR pohjassa, kunnes näyttö
sammuu, pidä BOOT pohjassa ja paina PWR noin sekunnin ajan, vapauta molemmat ja kytke kaapeli. Asenna komennolla
`idf.py -C firmware flash`. Kun USB-liitin on alaspäin ja näyttö sinuun päin, PWR on kello kahden ja BOOT kello viiden kohdalla.

**Sen jälkeen** painikkeita ei tarvita:

```bash
tools/flash.sh               # käännä, vapauta USB-liitäntä ja asenna
python3 tools/set_clock.py   # aseta kello tietokoneelta
python3 tools/band.py '?'    # kello, muisti, tallennus
python3 tools/band.py L      # tallenteet ja niiden koot
```

Python-työkalut tarvitsevat `pyserial`-kirjaston, joka on ESP-IDF:n Pythonissa valmiina. Jos sovellus on jumissa, käytä yllä olevaa lataustilaa
ja aja `tools/flash.sh`.

Asennus korvaa tehtaan ohjelman. Siirrä tallenteet tietokoneelle ennen päivitystä.

## Kokeile ilman laitetta

Sama käyttöliittymä ja tallennin toimivat tietokoneen ikkunassa simuloidulla vyöllä:

```bash
brew install cmake pkg-config sdl2
tools/get_lvgl.sh
cmake -S . -B build && cmake --build build -j8
./build/holter_sim
```

Näppäimet ja rakenteen kuvaus ovat [englanninkielisellä sivulla](README.md#try-it-without-the-device).

## Lisenssit

Nauhurin oma koodi on samalla lisenssillä kuin muu OpenHolter, AGPL-3.0-or-later. Kolmansien osapuolten osat on lueteltu
tiedostossa [THIRD_PARTY.md](THIRD_PARTY.md).
