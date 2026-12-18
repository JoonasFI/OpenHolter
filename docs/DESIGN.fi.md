# Yksi ilme kaikilla näytöillä

🇬🇧 [In English](DESIGN.md)

OpenHolter 0.8.0:ssa on uusi design-system. Samaa tallennetta seurataan hyvin erilaisilta näytöiltä: tietokoneen ikkunasta, puhelimen
selaimesta ja 1,75 tuuman pyöreältä näytöltä. Niillä on nyt yhteiset värit, kirjaintyyli, liike ja sanat, joten yhdellä näytöllä opittu toimii muillakin.

![Live-näkymä tietokoneella](screenshots/fi/live.png)

![Pyöreä nauhuri: Live-näkymä, oiremerkintä ja himmeä teema](../device/docs/device.png)

*Kaikki kuvat ovat simulaattorista, eivät oikeaa potilasdataa.*

## Periaatteet

1. **Yksi asia kerrallaan.** Jokaisessa näkymässä on yksi pääasia. Akut ja katkot tulevat näkyviin, kun niissä on jotain vialla.
2. **Täyttö on mittaus, merkki on löydös.** Ruudun väri kertoo, mikä suure on kyseessä, ei koskaan sitä, onko tulos hyvä.
   Lisälyönnit, oireet ja signaalin laatu ovat pieniä merkkejä, joissa on kirjain, kuvake tai sana.
3. **Väri tarkoittaa aina samaa.** Väri ei ole koskaan ainoa merkki.
4. **EKG on neutraali:** valkoinen tummalla ja lähes musta vaalealla. Ei koskaan vihreä tai punainen.
5. **Liike vastaa sinulle tai kehollesi.** Painike vastaa painallukseen, ja sydänkuvake lyö sydämen tahdissa.
6. **Luettavuus ensin.** Generointi pysähtyy, jos tekstin kontrasti jää alle WCAG AA -tason (4,5 : 1).

| Väri | Merkitys |
|---|---|
| Sininen | syke |
| Violetti | sykevälivaihtelu |
| Sinivihreä | hengitys |
| Kupari | asento |
| Harmaa | tallenne itse |
| Punainen | tallennus, lopetus, poisto, VES ja heikko signaali |
| Keltainen | SVES ja varoitukset |
| Magenta | oireet |
| Vihreä | hyvä signaali |

## Yksi lähde, monta pintaa

Värit, koot ja kestot ovat yhdessä tiedostossa, [`design/tokens.json`](../design/tokens.json). Pieni skripti muuntaa ne kunkin pinnan tarvitsemaan muotoon:

| Pinta | Saa tiedoston | Miten se mukautuu |
|---|---|---|
| Työpöytäsovellus ja selain | `openholter/static/tokens.css` | tumma, vaalea ja silmiä säästävä teema, kolme ruututyyliä, taustat |
| [Pyöreä nauhuri](../device/README.fi.md) | `device/ui/oh_tokens.h` | täysin musta pohja AMOLED-näytölle, iso teksti, aurinkoteema ja himmeä teema |
| iPhone-nauhuri (tulossa) | samat arvot | |

```bash
python3 design/generate.py           # kirjoita molemmat tiedostot
python3 design/generate.py --check   # tarkista vain, että ne ovat ajan tasalla
```

## Sama ajatus, eri näyttö

- **Oireen merkitseminen** toimii kaikkialla samoin: yksi painallus merkitsee, ja viiden sekunnin ajan merkinnän voi perua.
  Tietokoneella jäljellä olevan ajan näyttää viiva painikkeen alla, pyöreällä näytöllä rengas reunalla.
- **Lopettaminen** kysyy aina varmistuksen, jotta tallennus ei pääty vahingossa.
- **Pyöreä reuna:** nauhurissa kaikki teksti pysyy lasin sisällä, eikä mikään teksti ole alle 20 pikseliä.
- **Tumma syystä:** AMOLED-näytön musta pikseli on sammuksissa. Tallennuksen aikana lepotilassa näkyvät vain himmeä piste ja kesto, ja ne
  siirtyvät hitaasti, jottei mikään pikseli pala koko ajan.
- **Samat sanat** tarkoittavat samoja asioita kaikilla pinnoilla.

## Muiden tekemät osat

Kirjaintyyppi on [Montserrat](https://github.com/JulietaUla/Montserrat) (SIL Open Font License), ja sovelluksen kuvakkeet ovat
[Lucide](https://lucide.dev)-kirjastosta (ISC). Lisenssit ovat tiedostojen vieressä kansiossa `openholter/static/`.
