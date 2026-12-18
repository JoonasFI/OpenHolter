# Muutosloki

🇬🇧 [In English](CHANGELOG.md)

OpenHolterilla on kaksi versionumeroa: **sovellusversio** (alla) ja **analyysiversio**, joka muuttuu, kun lyöntianalyysin tulokset voivat muuttua.
Tallenteet analysoidaan aina raakadatasta, joten uusi analyysiversio koskee myös vanhoja tallenteita.

Luvut ovat herkkyys / osuvuus. Heikentyneet tulokset kerrotaan yhtä tarkasti kuin parantuneet. Menetelmä ja tallennekohtaiset taulukot: [docs/VALIDATION.md](docs/VALIDATION.md).

## 0.8.0: Hyvää joulua! Uusi ilme ja oma nauhuri

**Analyysiversio 8:** vähemmän vääriä lisälyöntejä häiriöisessä EKG:ssä. VES- ja SVES-määrät voivat muuttua. Vanhat tallenteet analysoidaan uudelleen automaattisesti.

**Pyöreä nauhuri (beta)**
- Pienen erillisen EKG-nauhurin lähdekoodi on nyt kansiossa [`device/`](device/README.fi.md). Se toimii Wavesharen ESP32-S3-Touch-AMOLED-1.75C-levyllä, joka on valmis kehityslevy pyöreällä kosketusnäytöllä. Nauhoittaa voi siis myös liikkeellä ilman, että tietokone on lähellä.
- Laite näyttää EKG:n ja sykkeen, merkitsee oireet ja tallentaa mittauksen omaan muistiinsa. USB-kaapelilla se näkyy levynä, ja tallenteen kansion voi vetää OpenHolteriin.
- Laiteohjelmisto käännetään ja asennetaan itse. Käyttöliittymä on toistaiseksi vain suomeksi. Akunkestoa ei vielä ilmoiteta: kokemukset ovat tervetulleita.

**Uusi ilme**
- Kaikille pinnoille yhteinen design-system: työpöytäsovellus, selain ja pyöreä nauhuri käyttävät samoja värejä, kirjaintyyliä, liikettä ja sanoja. [Miten se tehtiin](docs/DESIGN.fi.md).
- Live-näkymä, tallenteet, tallenteen sivu, asetukset, asennon kalibrointi ja PDF-raportti on piirretty uudelleen. Asetuksista voi valita teeman (automaattinen, tumma, vaalea), silmiä säästävän tilan, ruutujen tyylin ja taustan.

**Lisälyönnit häiriöisessä EKG:ssä**
- Kaksi uutta tarkistusta jättää pois löydökset, jotka ovat todennäköisesti häiriötä: häiriö viereisten lyöntien ympärillä ja muoto, joka esiintyy vain kerran. Kolmantena tarkistuksena käytetään vyön omia RR-välejä. Suodattimen voi ottaa pois asetuksista.
- **Mikä parani ja mikä heikkeni:** MIT-BIH-aineistossa VES 82,4 / 90,8 % → 80,6 / 92,1 %, eli vääriä merkintöjä on vähemmän, mutta noin 2 prosenttiyksikköä oikeista VES-lyönneistä jää pois. SVES ei muutu (32,9 / 69,4 %). Voimakkaassa häiriössä moni merkintä on yhä väärä, ja lihashäiriössä (6 dB) VES-herkkyys laski 11 prosenttiyksikköä. Tälle versiolle ei ole puhdasta testiä, eikä INCART-, SVDB- ja AFDB-aineistoja ajettu uudelleen. Ks. [validointi](docs/VALIDATION.md).
- **Merkintöjen tarkistus käsin:** merkitse EKG:n tarkastelussa löydös varmaksi tai häiriöksi, ja näkymä siirtyy seuraavaan. Samanmuotoisia voi ehdottaa häiriöksi yhdellä kertaa. Määrät ja PDF-raportti noudattavat merkintöjäsi, ja raportti kertoo, onko tulos tarkistettu.
- Lisälyönnit tunnissa lasketaan ajalta, jolloin signaali oli arviointiin riittävän puhdas.

**Tallenteiden tuonti**
- Tallenteen voi tuoda ZIP-tiedostona tai kansiona, yhden tai useita kerralla: Tallenteet-sivun painikkeella, vetämällä sovellukseen tai komennolla `python -m openholter import`.
- Tallenne kertoo, millä se on tehty. Simuloidussa tallenteessa lukee "Demo", ja jos laitteen kelloa ei ollut asetettu, kellonajat merkitään arvioiksi.

**Muut muutokset**
- **Asento toimii ilman kalibrointia.** Vyö istuu kaikilla samoin päin, joten sisäänrakennettuja akseleita käytetään, kunnes kalibroit. Ylösalaisin puettu vyö tunnistetaan.
- **Merkitse oire** korvaa "Tunsin lisälyönnin" -painikkeen, ja merkinnän voi perua viiden sekunnin ajan.
- **Vyön haun voi ottaa pois** asetuksista, jolloin vyö on vapaana toiselle tallentimelle.
- Mac-sovellus näkyy aina vain tällä koneella. Taustapalvelu varoittaa lokissa, jos se näkyy lähiverkossa ilman salasanaa.

**Tulossa:** iPhone-nauhuri, joka toimii yhdessä tietokoneen OpenHolterin kanssa.

## 0.7.0: Mac-sovellus, vaalea teema, tarkempi sykevälivaihtelu

**Analyysiversio 7:** lisälyöntien määrät ja luokat eivät muutu. Sykevälivaihtelu (RMSSD, SDNN) lasketaan uudella tavalla, joten sen luvut voivat muuttua erityisesti jaksoissa, joissa on paljon lisälyöntejä. Vanhat tallenteet analysoidaan uudelleen automaattisesti.

- **Mac-sovellus:** allekirjoitettu ja Applen notarisoima OpenHolter.app (Apple Silicon). Sovellus asuu valikkorivillä, avaa käyttöliittymän omaan ikkunaansa ilman selaimen palkkeja ja kysyy ensimmäisellä kerralla, käynnistetäänkö se kirjautuessa. Valikosta näkee tilan ja avaa tallenteiden kansion, lokin ja projektin sivun. Lopettaminen kesken tallennuksen kysyy varmistuksen. Uuden asennuksen oletukset: käyttöliittymä näkyy vain tällä koneella, lepotila estetään vain laturissa ja analyysi ajetaan heti tallennuksen päätyttyä.
- **Vaalea teema:** Asetuksissa valinta automaattinen (käyttöjärjestelmän mukaan), tumma tai vaalea.
- **Sykevälivaihtelu EKG:stä:** RMSSD ja SDNN lasketaan nyt EKG:n R-piikeistä, joiden ajankohta tarkennetaan näytteiden välille. Pois jätetään lisälyöntien tunnistuksen löytämät lisälyönnit ja niiden tauot sekä epäsäännöllisen rytmin jaksot. Aiempi 20 %:n suodatin päästi noin joka viidennen lisälyönnin läpi, ja ne kasvattivat RMSSD:tä jaksoissa, joissa lisälyöntejä oli paljon (testitallenteessa jopa 5,5 ms). Lisälyönnittömissä jaksoissa tulos vastaa vyön omia RR-välejä (korrelaatio 0,96).
- **Eteisvärinähuomautus:** jos analyysi löytää epäsäännöllisen rytmin jakson, joka sopii eteisvärinään, tallenteen analyysiin tulee huomautus. Siinä on linkit jaksoihin, muistutus siitä, ettei kyse ole diagnoosista, ja ohje milloin soittaa 112 ja mistä saa neuvoa.
- **Lyöntipiippaus:** Live-näkymän Syke-kohdan kaiutinnapista piippaus jokaisesta lyönnistä EKG-käyrän tahdissa. Oletuksena pois päältä.
- **Lopetuksen varmistus:** tallennuksen Lopeta-nappi kysyy varmistuksen, koska se on puhelimessa lähellä lisälyöntinappia.
- **Puhelimen Live-näkymä tiiviimmäksi:** ylimpänä kontakti ja Bluetooth yhdellä rivillä, sitten tallennus ja Lopeta, lisälyöntinappi ja yksi iso sykeruutu. Toistuvat kortit, otsikko ja tallennuspilleri on piilotettu, ja välilehdet vierivät sivuttain.
- **Kalibroimaton asento** näkyy Live-näkymässä keltaisena, ja Kalibroi-nappi on korostettu.
- **Analyysin ajankohta:** uusi vaihtoehto "heti tallennuksen jälkeen" kellonajan ja käsin ajamisen rinnalle. Lepotilan esto uudella vaihtoehdolla "laturissa".
- Asetuksiin varoitus, jos käyttöliittymä näkyy lähiverkossa ilman salasanaa.
- Menetelmäsivulle ja README:hen: EKG:n kaista (0,7–40 Hz) ei sovellu ST-tason arviointiin, ja vyön kellon ryömintä korjataan yhteyskohtaisesti.
- Analyysi tallentaa jokaisesta viiden minuutin jaksosta sykkeen, sykevälivaihtelun, liikkeen, asennon ja hengitystiheyden. Tämä on pohja tulevalle palautumisen ja kuormituksen arviolle, eikä sitä vielä näytetä.

## 0.6.1: hengitystiheys analyysiin

- Tallenteen analyysiin hengitystiheys: keskiarvo, keskihajonta, vaihteluväli (10.–90. persentiili), mediaani ja kuinka suuri osa minuuteista sai arvion. Menetelmäsivulle selitys hengitystiheyden laskemisesta.

## 0.6.0: hengitystiheys

- **Hengitystiheys:** arvio minuutin jaksoissa kolmesta lähteestä (rintakehän liike, R-piikin korkeus, RR-välit). Tarkastelunäkymään hengityskaista koko yön osioon, hengitys keskiviivan kohdan tietoihin ja yhteenvetoon. Validoitu avoimesti BIDMC- ja CEBS-aineistoilla (`python -m openholter validate --bidmc … --cebs …`), CEBS:n pitkillä mittauksilla, jotka avattiin vasta menetelmän lukitsemisen jälkeen, arvio saatiin 64 %:iin minuuteista ja arvioista 92 % oli enintään 2 /min vertailusta, ks. docs/VALIDATION.md. Julkaistussa CEBS-aineistossa 19 lepomittauksen datatiedostoa on kopioita toisista tallenteista; ne jätetään pois, ja validointi tarkistaa tiedostot otsakkeen tarkistussummaa vasten. Lasketaan kerran tallennetta kohden ja tallennetaan välimuistiin.
- Korjattu: kun tallenteen yhteenvetoa pyydettiin kahdesti yhtä aikaa (esimerkiksi tallenne ja tallennelista avautuessa), toinen pyyntö saattoi kaatua, koska molemmat kirjoittivat samaan väliaikaistiedostoon.

## 0.5.3: siistimpi loki

- Lepoaikana tila pysyy "vyö lepää" eikä vaihdu viiden sekunnin välein "etsitään"-tilaan ja takaisin (turhat lokirivit ja vilkkuminen käyttöliittymässä).
- macOS:n hetkellinen "Bluetooth device is turned off" kirjataan lyhyenä varoituksena eikä koko virhetulosteena. Haku jatkuu 5 sekunnin päästä kuten ennenkin.

## 0.5.2: riisuttu vyö saa levätä

- Korjattu: Mac tai PC piti yhteyden riisuttuun vyöhön auki ja vyö lähetti EKG:tä tuntikausia, mikä tyhjensi pariston yön aikana. Nyt vyö vapautetaan, kun siinä ei ole ollut ihokontaktia 2 minuuttiin eikä tallennus ole käynnissä, ja siihen ei yhdistetä uudelleen 3 minuuttiin, jotta se ehtii mennä lepoon. Kun vyö puetaan, yhteys ja automaattinen tallennus alkavat kuten ennenkin (enintään noin 3 minuutin viiveellä, jos vyö puetaan juuri lepoajan aikana). Käsin aloitettu tallennus pitää yhteyden aina auki. Asetukset `release_unworn_s` ja `rest_after_release_s`.

## 0.5.1: Windows-korjaukset

Kiitos koskrik, joka testasi OpenHolteria Windows 11:llä ja raportoi virheen korjausehdotuksineen ([#1](https://github.com/JoonasFI/OpenHolter/issues/1)).

- Korjattu: `openholter run` kaatui Windowsilla heti käynnistyessä (`NotImplementedError`), koska asyncion signaalinkäsittely toimii vain macOS:llä ja Linuxilla. Windowsilla käytetään nyt tavallista signaalinkäsittelijää, joten Ctrl+C pysäyttää ohjelman siististi.
- Korjattu: analyysin ja PDF-raportin taustaprosessi olisi kaatunut Windowsilla, koska `os.nice` on vain Unixissa.
- `openholter doctor` ei enää näytä Windowsilla ja Linuxilla CoreBluetooth-virhettä. Bluetooth-lupaa kysyy vain macOS.

## 0.5.0: tarkastelunäkymä

Analyysiversio on yhä 6: lisälyöntien määrät ja luokat eivät muutu.

- EKG-näkymään toisto: toista ja tauko (myös välilyönnillä), nopeudet 1×, 2×, 5×, 10× ja 30× sekä valinnainen pysähdys jokaiseen lisälyöntiin ja oiremerkintään.
- EKG-näkymän keskelle pystykatkoviiva, jonka yläpuolella näkyy tarkka kellonaika kymmenyssekunnin tarkkuudella.
- PDF-raportin EKG-liuskoihin sarjat (enintään 6, pisimmät ensin) ja parit (enintään 4, tasaisesti tallenteen ajalta).
- EKG-näkymän alareunaan asentopallo, jonka nuoli näyttää rintakehän suunnan jalkopäästä katsottuna ja kääntyy pehmeästi.
- Toistoon valinta "Hidasta havainnoissa": 1× sekunnin ennen ja jälkeen jokaisen havainnon, pehmeällä hidastuksella ja kiihdytyksellä.
- **Uusi tarkastelunäkymä** (`#/viewer`): koko tallenne yhdellä noin 15 tuuman näytöllä. Numeroidut löydökset suodattimineen ja
  siirtyminen numerolla, keskiviivan kohdan tiedot (syke, RR, lyönnin luokka, ennenaikaisuus), 3D-asento, koko yön asento-, syke- ja
  RR-kaistat (RR pisteinä tai tiheyskarttana), zoomausportaat koko yö → 10 min → 2 min → EKG, lyöntiluokat ja RR-välit EKG:ssä,
  mittain, vahvistus 5/10/20 mm/mV, analyysin yhteenvetorivi, lyöntimuodot (lyönnit ryhmiteltynä QRS-muodon mukaan),
  silmäystävällinen tila, automaattisesti piiloutuva yläpalkki ja pikanäppäimet.
- Analyysi tallentaa jokaisen lyönnin ajan omaan tiedostoonsa. Aiemmin analysoiduille tallenteille lyönnit lasketaan kerran,
  kun tallenne avataan tarkastelussa ensimmäisen kerran.
- Lyöntimuotojen rajat on säädetty tekijän omilla H10-tallenteilla (yksi yö ja neljä lyhyttä tallennetta). Ryhmittely on pelkkää esitystä
  eikä muuta analyysin lukuja tai luokkia.

## 0.4.2: lyöntitunnistin toipuu häiriöpiikeistä

- **Korjattu vakava virhe (0.4.0 ja 0.4.1):** vyön pukemisen häiriöpiikit saattoivat nostaa lyöntitunnistimen kynnyksen pysyvästi liian korkealle, jolloin tallenteen loppuosasta ei löytynyt yhtään lyöntiä. Virhe löytyi oikeasta H10-tallenteesta: 7 000 lyönnin tallenteesta löytyi nolla lyöntiä. Raakadataa virhe ei koskenut.
- Nyt taso arvioidaan uudelleen, jos lyöntiä ei ole tullut 3 sekuntiin ja viime sekunneissa näkyy QRS:n kaltainen huippu.
- Validointi: AFDB:n herkkyys 80,9 → 80,7 %. Muut julkaistut luvut pyöristyvät samoiksi. Analyysiversio on yhä 6, joten jos ajoit version 0.4.0 tai 0.4.1, poista tiedostot `sessions/*/cache/analysis-v6.json`, jotta tallenteet analysoidaan uudelleen.

## 0.4.1: pitkien taukojen analyysi nopeammaksi

- Korjattu: version 0.4.0 lyöntitunnistin hidastui jyrkästi pitkissä jaksoissa ilman lyöntejä, esimerkiksi kun vyö oli pois päältä. Taaksepäin haetaan nyt enintään 5 sekuntia.
- Tulokset eivät muuttuneet: kaikki MIT-BIH-, INCART-, SVDB- ja AFDB-validoinnin tulokset ovat samat kuin versiossa 0.4.0. Vain sovellusversio ja ajoajat eroavat, joten julkaistuja tulostiedostoja ei ajettu uudelleen. AFDB:n analyysiaika putosi 747 sekunnista 197 sekuntiin.

## 0.4.0: analyysiversio 6

Puhdas testi tarkoittaa dataa, joka avattiin vasta parametrien lukitsemisen jälkeen: SVDB (78 tallennetta) ja AFDB (23 tallennetta, 233 tuntia).

**Parani**

| | Aineisto | Versio 5 | Versio 6 |
|---|---|---:|---:|
| Lyöntien (QRS) herkkyys | MIT-BIH | 97,4 % | **99,9 %** |
| Lyöntien (QRS) herkkyys | SVDB, puhdas testi | 99,2 % | **99,9 %** |
| Tyypillinen yksittäinen SVES, herkkyys | SVDB, puhdas testi | 63,1 % | **90,8 %** |
| Eteisvärinä, osuvuus | AFDB, puhdas testi | 95,2 % | **99,1 %** |
| VES kokonaisuutena, herkkyys | MIT-BIH (nähty data, todennäköisesti optimistinen) | 68,0 % | **82,4 %** |

**Ei parantunut tai heikkeni**

| | Aineisto | Versio 5 | Versio 6 |
|---|---|---:|---:|
| VES kokonaisuutena | SVDB, puhdas testi | 61,9 / 82,2 % | 59,6 / 79,5 % |
| Lyöntien (QRS) osuvuus | SVDB, puhdas testi | 99,9 % | 99,4 % |
| Eteisvärinä, herkkyys | AFDB, puhdas testi | 83,3 % | 80,9 % |
| Tallenteita, joista löytyi vähintään puolet eteisvärinästä | AFDB, puhdas testi | 21 / 23 | 18 / 23 |
| Eteisvärinä, osuvuus | MIT-BIH, lyönneittäin | 87,1 % | 75,6 % |

SVES kokonaisuutena parani puhtaassa testissä vain vähän (49,4 / 76,6 → 53,6 / 75,1 %), joten VES- ja SVES-kokonaismäärät ovat edelleen suuntaa antavia.

**Muuttui**

- Uusi QRS-tunnistin: kynnys seuraa viimeisiä lyöntejä, pitkät välit tarkistetaan takaisinhaulla ja T-aallot hylätään.
- Eteisvärinäjakso vaatii epäsäännöllisen rytmin lisäksi sen, ettei toistuvaa P-aaltoa näy.
- Validointiin SVDB:n ja AFDB:n lukijat ja komentorivivalinnat.

**Hyvä tietää**

- Tunnistuksen raja-arvot on testattu vain Holter-tallenteilla, ei vielä oikealla H10-datalla.
- SVDB ja AFDB on nyt nähty, joten seuraava kierros tarvitsee uuden puhtaan testiaineiston.
- Hakemiston `docs/validation/` tulostiedostot ajettiin juuri ennen tämän versionumeron asettamista, joten niissä lukee `openholter_version` 0.3.0. Ne tunnistaa merkinnästä `analysis_version` 6.

## 0.3.0: ensimmäinen julkinen versio, analyysiversio 5

- Tallennus Polar H10:ltä: EKG 130 Hz, kiihtyvyys 50 Hz ja RR-välit, automaattinen käynnistys ja pysäytys.
- Lyöntianalyysi: VES ja SVES, parit, sarjat ja bigeminia, epäsäännöllisen rytmin jaksot, asento ja HRV.
- Selainkäyttöliittymä, trendit, oiremerkinnät, asennon kalibrointi, roskakori ja asetukset.
- PDF-raportti, jossa on koko EKG.
- Suomi ja englanti käyttöliittymässä ja PDF:ssä.
- Avoin validointi MIT-BIH- ja INCART-aineistoilla ANSI/AAMI EC57 -standardin mukaisesti.
