## O tomto forku (meshcore-tth)

*English version [below](#about-this-fork-meshcore-tth) -- experimental
firmware, not meant for regular users.*

> [!WARNING]
> **Experimentální firmware – není určený pro běžné uživatele.** Tenhle fork
> i všechny jeho releasy jsou osobní vývojová větev pro uzly jedné malé sítě:
> rolling release nad upstreamovou větví `dev`, sestavovaný automaticky
> zhruba dvakrát denně, bez stabilního kanálu, bez podpory a vyzkoušený jen
> na našich deskách. Může obsahovat chyby, které uzel vyřadí z provozu,
> a vrátit ho pak jde jen s USB nebo BLE v ruce. Pro běžný provoz nahrajte
> oficiální MeshCore ([flasher.meshcore.io](https://flasher.meshcore.io)).

Fork projektu [meshcore-dev/MeshCore](https://github.com/meshcore-dev/MeshCore),
na kterém běží repeatery, senzory a testovací desky malé české sítě na CZ
meshi (869,432 MHz). Upstreamové větve `main` a `dev` se slučují automaticky
dvakrát denně; všechno níže je navíc nad nimi. Náš kód je ve zdrojácích
označený `CUSTOM (TeTeHacko)`. Formát paketů na rádiu zůstává upstreamový;
přibyly jen aditivní typy požadavků `0xF0` (OTA od admina) a `0xF1` (stats
bundle), na které uzel bez forku neodpoví, v JSONu `stats-packets` pole `tx_start_fail`
a `tx_timeout` a KISS `GetDeviceName` vrací i verzi.

Dokumentace forku i upstreamu jako web (anglicky, tahle část česky):
<https://tth-pub.pages.rfa.cz/meshcore-tth/>

### Repeater: antispam (všechno vypínatelné, nic z toho není v upstreamu)

**Po nahrání je zapnutý jen FairnessLimiter**, s limity se zhruba
dvojnásobnou rezervou nad 30 dní skutečného provozu CZ meshe: na kanál dávka
100 zpráv a pak jedna za 30 s, na odesílatele 150 a jedna za 10 s, na
původce advertu 30 a jeden za 10 min. Je to síť na utržené floody, ne kvóta;
`fairness off` ho vypne natrvalo. Okno na adverty, filtry a dry-run jsou
vypnuté, dokud je nezapnete.

* **FairnessLimiter** – token buckety na přeposílané floody podle 1bajtových
  identifikátorů, které jsou v paketu stejně v čitelné podobě (hash kanálu,
  hash odesílatele, původce advertu). Port návrhu Beanowa
  [#1502](https://github.com/meshcore-dev/MeshCore/pull/1502), limity
  přepočítané z 30 dní skutečného provozu CZ meshe.
  `fairness <on|off>`, `fairness cap`, `fairness refill`, `fairness grid`; přímo směrovaný provoz se neomezuje nikdy.
* **Okno na adverty podle původce** – flood advert každého uzlu se přepošle
  nejvýš jednou za N hodin (`fairness advert <hours>`, `fairness advert clear`), převzato
  z AdvertLimiteru [DutchMeshCore](https://github.com/Dutch-MeshCore/MeshCore).
  Míří na uzly, které advertují každou minutu.
* **Dry-run** – `fairness dryrun on` započítá každý verdikt, ale přepošle
  i tak; `fairness air` ukáže ušetřený (nebo ušetřitelný) airtime podle důvodu.
* **Filtr kanálů** – na kanálech, jejichž klíč repeater zná (Public
  a `#hashtag` kanály), přestane přeposílat zprávy uvedených jmen odesílatelů
  (`filter add <name>`, `filter del <name>`, `filter list`). Jméno se dá podvrhnout: je to brzda na utrženého
  bota, ne bezpečnost.
* **Pravidla blokace přeposílání – `filter flow`** (max 24, jen flood, příjem
  se nemění, jen přeposílání, bez klíče, takže funguje i na soukromých
  kanálech): druh `c` bajt kanálu, `r` cíl+zdroj (volitelně + první hop) nebo zdroj+první hop (3 B, libovolný cíl), `n`
  cíl ANON_REQ (login flood), `a` prefix klíče z advertu, `p` repeater v cestě
  (2–4 bajty; jednobajtové hopy se nikdy neshodují). Každé pravidlo má režim
  (`block`, `throttle <s>` = jeden paket za `s` sekund, `dry` = jen počítá),
  vlastní čítače, příznak `auto` a volitelnou expiraci (`ttl`/`expires`;
  platí dřívější z absolutního času a odpočtu od startu). Výpis po stránkách
  (`filter flow list [page]`), `add|del|clear` vrací `crc16` pravidel zvlášť
  pro `auto` a statická. `filter hash add <hex> [secs]` a `filter path add <hex>`
  zůstávají jako aliasy. Popis: [docs/tth-commands.md](docs/tth-commands.md).
* **Statistiky jedním dotazem** – binární požadavek `0xF1` vrátí stav, telemetrii,
  čítače `fairness` a `filter flow`, kontrolní součty pravidel a konfigurace
  (`prefs_crc16`, vč. regionů) v jedné odpovědi do 150 B; víc pravidel se
  stránkuje. Šetří airtime sběru metrik. Formát: [docs/stats-bundle.md](docs/stats-bundle.md).
* **Limit stáří zprávy** – `filter age <minutes>` / `filter age off` (volitelné, 1–10080 min):
  nepřeposílá skupinové zprávy na dešifrovaných kanálech, jejichž čas od
  odesílatele je starší; bez nastavených hodin repeateru neplatí. Posuzuje
  hodiny odesílatele, takže zahodí i companiony bez synchronizace času –
  nastavuj ho na dny.
* `filter dryrun on` započítá každý verdikt `filter`, ale přepošle i tak.

### Diagnostika a provoz

Všechny příkazy forku, kde je který build má a výchozí hodnoty:
[docs/tth-commands.md](docs/tth-commands.md).

Repeater, room server i senzor (všechno s textovou konzolí) mají:

* **Watchdogy rádia.** Hardwarový watchdog (nRF52: 30 s, běží i ve spánku)
  chytí jen zamrzlou smyčku; dva naše uzly ale byly nalezeny hluché s běžící
  smyčkou a pomohl až restart.
  * `set radio.silence <min>` – **hluchý přijímač**: když se za `<min>` minut
    nepohne čítač přijatých rámců (počítá se i rámec s chybou CRC), uzel
    napřed znovu nahodí příjem, a když ani to nepomůže, restartuje se. Každý
    takový restart zdvojnásobí práh pro příští start (až 16×), první přijatý
    rámec ho vrátí, takže tiché místo neskončí ve smyčce restartů. Uloží se;
    **ve výchozím stavu vypnutý** (`0`) – práh volte s rezervou nad nejdelší
    běžné ticho na místě.
  * **Zaseknuté vysílání** (jen repeater): pakety čekají ve frontě a čítač
    odeslaných se nehýbe → znovu nahodí rádio, pak restart. Prázdná fronta se
    nepočítá, jen 4 minuty po zahození neodeslaného paketu (60 s ve frontě) ano.
    **Zapnutý, 15 min** (`RADIO_TXSTALL_MIN`); `set radio.txstall
    <min>|off` platí jen do restartu.
  * `get radio.reboots` – kolik restartů watchdogy udělaly (přežije i výpadek
    napájení); `get boot` – proč se deska naposledy resetovala a záznam
    o hardfaultu (vypíše se i při startu).
  * `stats-hourly [rx|tx|…]` (repeater) – příjem, vysílání, chyby a airtime
    po hodinách za posledních 24 h; jedno pole se vejde do odpovědi přes mesh.
* `dfu [uf2|serial|ota]` – spolehlivý reboot do bootloaderu (jen z lokální
  konzole); `i2c` – sken sběrnice.
* `start ldfu ota [MHz] [token]` (nRF52, i přes mesh jako admin) – předá uzel
  bootloaderu [LDFU](https://github.com/mesh-cz/LDFU), který přijme celý obraz
  rádiem z LDFU updateru; jinému bootloaderu odpoví `ERR`. Padající, ale platný
  obraz tím nezachráníš. Po přerušeném `fw apply` (`-ota`) chce token z odpovědi.
  Podrobnosti: [docs/tth-commands.md](docs/tth-commands.md).

Repeater navíc:

* `blink` (rozbliká LED, i přes mesh – najdete uzel na stožáru), `txpwr`
  (vysílací výkon do restartu, s verdiktem RadioLibu), čítače chyb vysílání
  ve stavové odpovědi.
* Jen observer varianty (`*-observer-ota`): textová konzole přes BLE vedle USB,
  `ble <on|off>` uložené přes reboot (`RPT_BLE_DEFAULT_OFF`: startuje vypnuté),
  vlastní BLE PIN (`ble pin`), uložený vysílací výkon spojení (`blepwr`),
  `bleconn`, neblokující BLE vysílání a parametry spojení, které vydrží i na
  slabém linku.
* Taky jen observer varianty: pasivní analyzátor v konzoli – `nodes`
  (slyšené repeatery a roomy, klíč pro spojení více cest), `rxlog` (každý
  slyšený rámec: typ, cesta, SNR, RSSI), `pktlog` (surové rámce pro feed
  observeru, s `tx` i to, co uzel sám odvysílal), velké stránkované odpovědi.
* Jen vlastní buildy, ne releasy:
  * kanálový bot (`BOT_CHANNEL_PSK`: `!link`, `!path`, `!snr`, `!heard`,
    `!noise`, `!ping`, `!help`, výběr přes `BOT_COMMANDS`, cooldown na
    odesílatele, ignore list) – odpovídá, aniž by přeposílal;
  * `RADIO_DIAG`: `radiostat` (stav přijímače SX1262 bez zásahu) a
    `radiokick <rx|clrirq|standby|agc>` (jeden krok obnovy, od nejjemnějšího –
    první, který pomůže, ukáže rozbitou vrstvu);
  * `PIN_DIAG`: `dio1` (stav přerušení v čipu proti úrovni na pinu – který
    konec mrtvé linky DIO1 je přerušený);
  * `LORA_POLL_IRQ`: provoz bez DIO1 pro desku s mrtvou linkou přerušení.

### Opravy jádra

* **Ochrana proti přehrání admin příkazů přežije reboot.** Upstream si
  poslední timestamp klienta drží jen v RAM, takže po každém restartu projde
  libovolný zachycený příkaz znovu – zachycený `reboot` uzel restartuje
  pořád dokola. Repeater, room server i sensor ho teď zapíšou do flash dřív,
  než příkaz provedou (`/s_acl_ts0|1`, střídavě s kontrolním součtem, takže
  ho nesmaže ani výpadek napájení při zápisu). Timestamp víc než den před
  hodinami uzlu (`ACL_TS_MAX_AHEAD`) se přijme, ale neuloží, aby companion
  s rozhozenými hodinami nezamkl admina. Ukládá se jen u adminů: host smí
  jen číst a s prázdným guest heslem se jím stane kdokoli, takže by každý
  jeho dotaz znamenal zápis do flash. Klientů se to nijak netýká.
  Hned se zapisuje všechno, co může uzel změnit (příkazy, login). Admin
  požadavky, které jen čtou (status, telemetrie, statistiky, `get …`),
  zapisují nejvýš jednou za 24 h (`ACL_TS_LAZY_SECS`) a kusy firmwaru vůbec:
  jeden zápis stojí 4 mazání stránky a 40KiB OTA jich dělala přes tisíc.
  Po výpadku napájení jde tedy znovu přehrát jen čtení z posledního dne –
  uzel na ně jednou znovu odpoví adminovi, zašifrovaně.
* **Hesla nejde hádat přes éter plnou rychlostí.** Upstream kontroluje každý
  login bez omezení a na špatné heslo ani neodpoví. Po 4 špatných heslech
  během 3 minut (`LOGIN_FAIL_MAX`, `LOGIN_FAIL_SECS`) se hesla do konce okna
  nekontrolují. Klient, který už je v ACL jako admin, projde vždy – login
  jeho jménem nikdo jiný poslat nedokáže, takže útok adminy nezamkne.
* **Přehraný login bez hesla už nevyvolá flood odpověď.** Login klienta z ACL
  s prázdným heslem neměl ochranu proti přehrání; útočník tím nic nezískal,
  ale každá kopie donutila uzel poslat odpověď floodem přes celý mesh.
* TRACE už nepřipisuje cestu za konec payloadu; parsování TRACE/PATH
  a `Packet::readFrom` hlídají meze.
* Odběr telemetrie (SUBSCRIBE) s useknutým posledním záznamem se odmítne; dřív
  přepsal až 8 B sousedního klienta v ACL.
* `markSeen` je zase idempotentní (odesílací cesta ujídala okno deduplikace).
* Záložní výpočet v `calcMaxPacketMillis` už nepodteče (uzel na tom ohluchl).
* Výchozí jsou 2bajtové path hashe (`PATH_HASH_MODE_DEFAULT`); zero-hop pakety
  jako v upstreamu nesou `path_len = 0x00`, šířka z prefs jde jen do floodu.
* Nepovedené vysílání se zařadí znovu s odstupem, místo aby se zahodilo.
* **Advert se samými nulami místo klíče už nenechá běžet kryptočip.** Knihovna
  CC310 na nRF52840 po takovém klíči zůstane zapnutá až do restartu; stačí
  jeden podvržený paket. Uzel ho teď odmítne dřív, než knihovnu zavolá.
* **Čas nRF52 uzlu už neposkočí o 4,5 h dopředu.** Obsluha tiku FreeRTOS
  v Adafruit core přičetla 2^24 tiků naráz, když byl počet tiků byť o jeden
  před 24bitovým RTC: `millis()`, uptime, airtime a hodiny uzlu skočily
  o 16 384 s, někdy několikrát za pár minut, a uzel posílal adverty s časem
  až o 18 h napřed. Framework je proto náš fork
  [tth-pub/Adafruit_nRF52_Arduino](https://git.rfa.cz/tth-pub/Adafruit_nRF52_Arduino)
  (meshcore-dev + tahle oprava).
* **Po 48,5 dne běhu už nic neposkočí o 28 h dopředu.** Na nRF52 `millis()`
  přetékal u 4 194 304 000 ms místo u 2^32, takže každý rozdíl `millis()` přes
  ten bod (hodiny, uptime, časovače a airtime Dispatcheru, fronty, antispam
  okna) jednou získal 100 663 296 ms; hodiny jdou jen dopředu, takže chyba
  vydržela do rebootu. Přetečení opravuje náš framework, hodiny a uptime
  repeateru a room serveru počítají přes `MonotonicMillis` (port upstream PR
  #3595) a porovnání s předpočítaným časem (`millis() > x`) na GPS trackerech,
  v ESP32 BLE, sondě DIO1 a čekání na CAD u SX1276 počítají rozdíl – trackerům
  se tak poloha po 48 dnech nepřestane obnovovat.
* **Zaseknutá I2C sběrnice už uzel nezamrazí.** Když čidlo drží linku dole,
  `Wire` dřív čekal navždy. Teď vrátí chybu (probe po 100 ms, čtení do ~0,3 s;
  ne falešné „zařízení odpovědělo“) a sběrnici obnoví, takže čidla po uvolnění zase odpovídají bez
  restartu. Adafruit PR #873, který převzal i naši opravu; ověřeno na XIAO se
  SCL na GND.
* **Výpadek napájení při ukládání už nesmaže identitu ani nastavení (nRF52).**
  Celý souborový systém má 7 stránek flash po 4 kB a uložení čehokoli některou
  z nich smaže a zapíše znovu, i s cizími soubory, které v ní leží; samotný
  soubor se navíc nejdřív smazal a pak psal. Náš framework teď každou stránku
  nejdřív zapíše do žurnálu (2 stránky na `0xEB000`, u companionů s ExtraFS na
  `0xD2000`) a po výpadku ji při startu dokončí, a soubory se píšou vedle
  (`<soubor>.tmp`) a pak přejmenují (port upstream PR #3763; i `/ble_pin`
  a `/ble_pwr`). V simulaci výpadku po každém kroku se neztratilo nic, dokud
  je na nový soubor místo; když není, přepíše se jako dřív na místě. Uložení
  nastavení trvá asi 2 s místo 0,5 s a na OTA deltu zbylo 56 kB místo 64.
  U companionu to chrání identitu a nastavení; kontakty a kanály leží na ExtraFS
  nebo QSPI a píšou se jako dřív, na žurnál se zapisují moc často.
* **Nastavení, které se neuložilo, už neodpoví `OK` (repeater, room server,
  senzor).** Když zápis do flash selže, `set`, `password`, `setperm` a
  `region default` odpoví `Error: not saved, applies only until reboot`: hodnota
  platí, ale po restartu se vrátí stará nebo výchozí. U hodnot, které platí až
  po restartu (`set radio`, `set freq`, nový klíč), je to `Error: not saved` – ty
  neplatí vůbec. `setperm` se kvůli tomu ukládá hned, ne až za 5 s.
* **Companion neukládá kontakty po každém slyšeném advertu.** Dřív 5 s po
  každém advertu od známého kontaktu přepsal celý soubor. Co změnil jen advert
  (jméno, poloha, časy), teď ukládá nejvýš jednou za hodinu a před restartem
  a vypnutím, které dělá firmware sám; výpadek napájení
  mimo ukládání tak vrátí nejvýš poslední hodinu. Nový kontakt, změna
  z aplikace, smazání a nová cesta se ukládají jako dřív po 5 s.
  Stejně čekají (nRF52) uložené adverty pro sdílení a export kontaktu: až 32
  jich je v RAM, aplikace je dostane hned, a když se místo zaplní dřív než za
  hodinu, zapíšou se dřív. Advert nového kontaktu se zapíše ihned.
* Limit vysílání (`set dutycycle`) platí i pro dlouhé pakety. Uzel s plnou
  frontou dřív při nastavených 10 % vysílal až 16 % času, protože se paket smí
  začít vysílat, i když na něj zbývá jen část rozpočtu, a rozdíl se odpouštěl.
  Teď ho uzel před dalším paketem dočeká. Po klidnější době smí uzel rozpočet
  ušetřený za poslední hodinu utratit najednou, takže jediná hodina může mít
  až dvojnásobek limitu.
* RSSI každého paketu se zaznamená při příjmu.
* Přehnaně dlouhý `set radio …` se odmítne, místo aby přepsal zásobník.
* Kontakt, který aplikace přidá bez polohy, už nedostane jako polohu smetí ze
  zásobníku (`ContactInfo` se před vyplněním vynuluje); v poli to vypadalo
  jako room server bez polohy na 0.255433, 0.0. Šifrování DM se to netýkalo:
  `shared_secret_valid` nuluje `BaseChatMesh::addContact()` sám.

### Napájení, hodiny, GPS

Každá úspora proti upstreamu s naměřeným proudem a vlivem na příjem je v jedné
tabulce: [docs/power.md](docs/power.md#summary-every-option-against-stock-firmware).
Změřeno proti upstreamu na stejné desce (XIAO, 3,3 V): náš repeater **6,87 mA**, upstream
v1.19.0, jak ho dostanete, **10,13 mA** (−32 %; [protokol](docs/measurements/2026-12-04-stock-vs-tth/protocol.md)).
Kolik to dá pro váš uzel (deska, firmware, nastavení, provoz, baterie, panel):
[kalkulačka spotřeby](docs/power-calculator.md#cs).

* GPS duty cycle (`gps duty`), i na T1000-E, kde nebyl: přijímač běží jen
  kolem synchronizace hodin (jednou denně, po neúspěšném okně znovu za 6 h).
  Dotaz na polohu přijímač probudí pro příští dotaz.
* Uzel bez GPS startuje na čase sestavení firmwaru, ne v roce 2024; hodiny
  a záznam o hardfaultu přežijí teplý reset (`.noinit`); `clkreboot`.
* Na solárních uzlech žádná blikající LED a pomalejší BLE advertising.
* Stav baterie jako ikona na konci advertovaného jména: `set batt.icon on`,
  prahy `set batt.icon.lo <mV>` a `set batt.icon.hi <mV>` (výchozí vypnuté; dlouhé jméno ikonu
  nepojme a příkaz na to upozorní).
* Volitelný RX duty cycle (`set radio.rxps <off|on|balanced|max>`, jemněji
  `set radio.rxps level <level>` 1–10; port PowerSaving z EasySkyMesh): SX1262 mezi krátkými okny
  poslechu spí. Ve veřejných buildech je zabudovaný a **vypnutý**; ušetří ~2 mA
  (na SenseCAP Solar 2,9–3,7 mA, 29–38 %), ale **může ztrácet slabé pakety**: na
  provozu meshe při SNR pod nulou 13–28 % příjmu (4. 12. 2026), řízená lavice
  12. 12. to nepotvrdila ([docs/power.md](docs/power.md)); náš stožár na ostrém
  meshi ztratil 16 %. Dokud to neodpoví soak, na stožár ne. Jen
  SX1262, ne LR1110 (T1000-E).
* Opravy RX duty cycle: `set radio.rxps off` přepne rádio zpět okamžitě i ve
  stavu, kdy se dřív zaseklo, a příjem po kalibraci šumu se znovu nastartuje –
  stožár s rxps tak nepřestane vysílat.
* Hlavní smyčka na nRF52 (`powersaving on`) spí bez pravidelného tiku místo
  ~1000 probuzení za sekundu; na XIAO −0,35 mA ([docs/power.md](docs/power.md)).
  Přijatý paket ji probudí hned.
* Adaptivní úspora podle baterie (výchozí vypnutá): `set pwr.rxgain <mV> [mV]`
  vypne zesílení příjmu a `set pwr.rxps <mV> [mV]` zapne `rxps balanced`, když
  napětí klesne pod práh, a vrátí je nad horní mezí; `get pwr` ukáže stav.
  Ruční `set radio.rxgain`/`radio.rxps` mezitím jen uloží nastavení, platit
  začne až po zotavení baterie (opakovaný běh Ansiblu úsporu nezruší).
  Napájení z USB a nesmyslné čtení baterie (deska bez článku) se ignorují.
  Když se práh nepodaří uložit do flash, `set pwr.*` (i `bootlock`/`cutoff`
  níž) neodpoví `OK`, ale `Error: not saved…` – platí jen do restartu.
* Podpěťová pojistka při startu (`PWRMGT_VOLTAGE_BOOTLOCK`) je na nRF52
  **vypnutá**, stejně jako v upstreamu od v1.18.0
  ([#2377](https://github.com/meshcore-dev/MeshCore/pull/2377)): pevný práh
  3,3 V nepouštěl k životu uzly na LiFePO4 nebo LTO. Firmware tak naběhne na
  jakékoli chemii článku; před hlubokým vybitím má chránit BMS nebo ochranná
  destička článku. Konfigurovatelná pojistka podle chemie čeká na upstream
  ([#2088](https://github.com/meshcore-dev/MeshCore/pull/2088)). Výjimkou je
  `SenseCap_Solar_repeater` (Li-ion, naše stožáry): pojistka je zapnutá
  a oba prahy jdou nastavit za běhu, i přes mesh jako admin –
  `set pwr.bootlock <mV>` nebo `off` (výchozí 3300, pod ním uzel nenaběhne a spí,
  dokud se článek nezotaví; hlídá se ještě před startem rádia, takže usne
  i uzel, kterému rádio nenaběhne) a `set pwr.cutoff <mV>` nebo `off` (výchozí vypnuto,
  pod ním se běžící uzel vypne); `get pwr` ([docs/power.md](docs/power.md)).

### Senzory a companiony

* `simple_sensor`: telemetrie z externí stanice po UART
  (`BudkaLinkSensorManager`, jeden LPP kanál na veličinu), `sensor read`.
* Senzory, které jinak měří nepřetržitě (INA219, INA226, INA260, INA3221,
  BMP280), mezi čteními telemetrie spí a měří jen na vyžádání; SHTC3 spí už
  od startu, ne až po prvním čtení. Na lavici bez PR stál INA226 0,34 mA
  a BMP280 0,42 mA navíc (nápad a první patch pro INA219: Alkel Brostl;
  upstream PR meshcore-dev/MeshCore#4017). Čipy INA se rozlišují podle ID, takže
  INA226 už se nedetekuje jako INA219. Odpor bočníku (INA219, INA226, INA3221; INA260 ho má uvnitř) se
  nastavuje za běhu a ukládá se: `sensor set ina.shunt <mOhm>`. INA226 zapojený
  do přívodu baterie umí počítat náboj: `sensor set ina.coulomb 1` sčítá mAh
  z baterie a do ní od startu (ve stats bundlu, v exportéru
  `meshcore_battery_charge_{out,in}_mah_total`); stojí vlastní odběr čipu ~0,33 mA.
* Nové čidlo **BMP388 / BMP390** (tlak, teplota, výška; adresa 0x77, se SDO na GND
  0x76; `ENV_INCLUDE_BMP3XX`, výchozí adresa `TELEM_BMP3XX_ADDRESS`). Měří jen na
  vyžádání a mezi čteními spí; první měření po startu, které je u tohoto čipu
  nesmyslné, se zahodí už při inicializaci.
* Companion s SX1262 (vydávané BLE obrazy XIAO nRF52840, SenseCAP Solar, RAK4631
  a Heltec T114): **pošle celý obraz uzlu s bootloaderem LDFU**, z počítače
  `tools/ldfu_send.py`. Experimentální, odeslání vyzkoušeno jen na XIAO; během
  přenosu companion není na meshi: [docs/ldfu-companion.md](docs/ldfu-companion.md).
* Companion: `gps duty` přežije reboot, kopie data sestavení má hlídanou
  délku. Export privátního klíče, čtení BLE PINu a jeho změna (i přes CLI
  `set pin`) jdou jen přes spárované BLE, ne přes USB, UART ani WiFi/TCP,
  a odpověď s klíčem či PINem jde jen tam, odkud přišel dotaz. (Merge v1.17
  tu kontrolu potichu vyřadil; build bez BLE bere své jediné rozhraní dál
  jako důvěryhodné.) KISS modem: oprava o jedna vedle při zkracování jména.

### Veřejné buildy: výchozí nastavení pro český mesh

Releasy z tohoto repozitáře (`pub-release`) jsou přednastavené pro český
mesh podle wiki [meshcore.cz](https://meshcore.cz/), takže čerstvě nahraný
uzel nepotřebuje obvyklé kolečko nastavování:

* rádio 869,432 MHz / 62,5 kHz / SF7 / CR5 (všechny buildy);
* repeater a room server: zero-hop advert vypnutý, flood advert každých 25 h,
  duty cycle 10 % (`get dutycycle` → `10.0%`; zastaralé `af` je 9);
* repeater: regiony `cz` a `cs` vedle `*` – vlastní `cz-<kraj>` přidáš přes
  `region put cz-xxx cz` + `region save`;
* 2bajtové path hashe (výchozí v tomto forku);
* repeater: filtr kanálů (`filter add <jméno>`) je zabudovaný pro Public,
  `#meshcore` a `#test`, s prázdným seznamem – nedělá nic, dokud do něj
  nepřidáš jméno.

Platí jen pro uzel bez uloženého nastavení (nový nebo po `erase`): nové
nahrání ponechá, co už uzel má, a regiony, které jsi smazal a uložil,
zůstanou smazané. Jméno a admin heslo si nastav sám.

**BLE PIN companionu je veřejný `123456`** (desky s displejem si losují
vlastní a ukážou ho). Kdo se s ním spáruje, má companion celý: zprávy,
kontakty, export privátního klíče. Po prvním spárování ho proto změň
v aplikaci. A s deskou v ruce nechrání nic ani PIN, ani heslo: flash není
zamčená a bootloader přijme jakýkoli firmware. Ztracený nebo ukradený uzel
ber jako vyzrazený – u repeateru změň admin heslo všude, kde bylo stejné,
a vyhoď jeho klíč z ACL; u companionu ber kanály, které na něm byly, jako
známé.

Varianty observer (`*_repeater-observer-ota-*`) nRF52 repeaterů (XIAO, SenseCAP
Solar, RAK4631, T1000-E, Heltec T114) přidávají buffery `nodes` / `rxlog` /
`pktlog` a textovou konzoli přes BLE, aby šel repeater číst přes USB nebo BLE
([meshcore-repeater-observer](https://git.rfa.cz/tth-pub/meshcore-repeater-observer)).
Upstreamový textový log (`log start`) v nich nahrazují tyhle buffery
a `stats-hourly`, takže je vypnutý (`DISABLE_PACKET_LOG`): soubor na stožáru
zaplní InternalFS (28 kB) asi za čtvrt hodiny a pak se přestanou ukládat prefs.
BLE konzole je po nahrání **vypnutá** (`RPT_BLE_DEFAULT_OFF`). Nemá vlastní
přihlášení, jen BLE PIN, a PIN v buildu je veřejný zástupný `123456`. Nejdřív
si proto nastav vlastní – v USB konzoli, nebo jako admin přes mesh (vzdálené
CLI v aplikaci): `ble pin <6 číslic>` (uloží se a přežije reboot i nové
nahrání; zároveň smaže všechny bondy, takže spárovaná zařízení se párují
znovu). Teprve pak `ble on` – dokud je PIN zástupný, tyhle buildy ho odmítnou.
`ble` ukáže, jestli je PIN `own` nebo `build default`, samotný PIN nikdy.
Releasy do `tth-654d53f3` `ble pin` nemají: BLE tam nech vypnuté a používej USB.

### Nahrání releasu

Každý release je automatický build nad upstreamovým `dev` (viz upozornění
nahoře), ne stabilní verze. Nahrávejte ho jen na uzly, na které dosáhnete,
a nový release vždy nejdřív na jeden z nich.

Soubory jsou v [Releases](https://git.rfa.cz/tth-pub/meshcore-tth/releases); totéž zrcadlí, i se staršími (posledních 30 proti 5),
[GitHub](https://github.com/TeTeHacko/MeshCore-TTH/releases) (`.github/gh-release-mirror.sh`).
Release se jmenuje podle upstreamové verze a data, např.
`v1.18.0+tth.20261112` (druhý téhož dne `.2`), a v popisu má změny od
předchozího releasu. Pro každou desku a roli je jedna sada
(`<deska>_<role>-<release>`, např. `Xiao_nrf52_repeater-ota-v1.18.0+tth.20261112.zip`):
`.zip` a `.uf2` pro nRF52, `.bin` pro ESP32 (`-merged.bin` je celý obraz pro
prázdnou desku, obyčejný `.bin` aktualizace), `.uf2` pro RP2040 (Waveshare
RP2040-LoRa: přetáhnout na disk `RPI-RP2`, deska v BOOTSEL; od 9. 12. 2026;
13. 12. ověřeno na železe uživatelem: naběhne, INA219 i BMP280 na GP4/GP5 čte). Kontrolní součty jsou
v `SHA256SUMS`. Releasy do 12. 11. 2026 se jmenovaly `tth-<sha>`.

Co stáhnout (`<deska>`: `Xiao_nrf52`, `SenseCap_Solar`, `RAK_4631`, `t1000e`,
`Heltec_t114`):

| uzel | soubor | desky |
|---|---|---|
| repeater | `<deska>_repeater-ota-…` | všech pět nRF52 |
| repeater s BLE konzolí pro observer | `<deska>_repeater-observer-ota-…` | všech pět nRF52 |
| room server | `<deska>_room_server-ota-…` | XIAO, RAK4631 |
| senzor | `Xiao_nrf52_sensor-ota-…` | XIAO |
| companion | `<deska>_companion_radio_ble-…` | všech pět nRF52, `Heltec_v3` |
| Heltec V3 | `Heltec_v3_repeater-…` | ESP32 |
| repeater XIAO ESP32-S3 | `Xiao_S3_repeater-ota-…` | ESP32-S3 s Wio-SX1262 na pinových lištách (ne sada s B2B konektorem); [první nahrání](docs/esp32-ota.md#moving-a-node-to-it) |
| Waveshare RP2040-LoRa | `waveshare_rp2040_lora_{repeater,room_server,companion_radio_usb}-…` | RP2040 |

Repeater, room server a senzor na nRF52 se vydávají **jen s aktualizací od
admina** (`-ota`, popsáno níže).
Kdo má dnes obraz bez OTA, nahraje jednou přes USB nebo BLE (`start ota`)
`-ota` obraz své desky a role (observer → `-observer-ota`); nastavení
i identita uzlu zůstávají.

**nRF52 (XIAO, RAK4631, SenseCAP Solar, T1000-E, T114) přes
[webový flasher MeshCore](https://flasher.meshcore.io)** – Chrome, Edge nebo
Chromium na počítači (Web Serial; ne Firefox ani Safari):

1. Připoj desku přes USB.
2. Klikni na **Custom Firmware** a vyber `.zip` pro svou desku.
3. Klikni na **Enter DFU mode** a vyber sériový port desky. Deska se
   restartuje do bootloaderu a objeví se jako nový port.
4. Klikni na **Flash!** a vyber ten nový port. Zhruba 30 s, pak se deska
   restartuje do nového firmwaru.
5. **Console** ve flasheru (nebo jakýkoli sériový terminál, 115200) ověří
   výsledek: `ver` ukáže `v1.xx.x-tth<sha>`, stejně jako řádek „Verze v uzlu“
   v popisu releasu.

**Neklikej na Erase Flash**, pokud nechceš nový uzel: smaže identitu (klíč
uzlu a všechno, co ho zná) i veškeré nastavení. Obyčejné nahrání je zachová.

Vyzkoušeno na XIAO (repeater-observer, 3. 11. 2026). ESP32 `.bin` přes stejné
tlačítko Custom Firmware tu vyzkoušené není.

Bez webového flasheru: na většině desek otevře dvojí stisk resetu bootloader
jako USB disk; zkopíruj na něj `.uf2`. Nebo
`adafruit-nrfutil dfu serial -pkg <soubor>.zip -p <port> -b 115200` s deskou
v bootloaderu.

Nový uzel po nahrání nastav v konzoli: `set name <jméno>`,
`password <admin heslo>` (nejvýš 15 znaků), vlastní region přes
`region put cz-<kraj> cz` + `region save`. Repeater přeposílá od prvního
startu (výchozí v upstreamu) a tyhle buildy jsou na ostré CZ frekvenci: na
stole bez antény dej `set repeat off`, dokud není na místě.

### Experimentální: aktualizace firmwaru od admina (`*-ota`)

Každý nRF52 build s textovou konzolí (repeater, observer, room server,
senzor) se vydává jako **experimentální** `*-ota` / `*-observer-ota`; obraz
bez OTA od 31. 12. 2026 nevychází. Umí přijmout nový firmware od admina
příkazy `fw …`:
v USB nebo BLE konzoli, nebo **přes mesh jako vzdálené admin CLI**. Bez změny
bootloaderu a bez druhé banky: uzel si balíček uloží do volné flash,
zkontroluje ho celý (podpis, hashe, nanečisto provedená delta) a přepíše se
až na `fw apply`, rutinou běžící z RAM. Když během přepisu vypadne napájení,
zůstane v bootloaderu a vrátí se přes USB/BLE DFU. S bootloaderem LDFU se vrátí
rádiem a chce token, který `fw apply` vypsal (nebo vlastní: `fw apply <16 hex>`).

* V releasu je ke každému `*-ota` obrazu plný balíček
  `<deska>_<role>-ota-<release>.mcfw` (jen přes USB/BLE) a delta
  `….from-<starší release>.mcfw` od každého drženého předchozího releasu,
  typicky jednotky kB.
* **Přes mesh uzel přijme jen deltu, a nikdy ne starší verzi, než má** –
  vynucuje to uzel, ne nástroj. Plný obraz nebo návrat ke starší verzi jen
  lokálně (`fw apply downgrade`). `fw apply` čeká na baterii ≥ 3,8 V, pokud
  uzel neběží z USB.
* Balíčky i `SHA256SUMS` jsou podepsané klíčem `meshcore-ota@tth-pub`
  a `*-ota` obraz jiný podpis nepřijme. Ověření stažených souborů:
  `ssh-keygen -Y verify -f tools/ota_allowed_signers -I meshcore-ota@tth-pub
  -n meshcore-ota -s SHA256SUMS.sig < SHA256SUMS`. Vlastní build s vlastním
  klíčem: `[ota] pubkey` v `platformio.local.ini`.
* První `*-ota` obraz se nahraje obyčejně (viz výše), další už jako delta.
  Nastavení uzlu přitom zůstane: `-ota` má stejné rozložení flash i
  InternalFS jako obraz bez OTA.
  Nástroje: `tools/ota_push.py` (USB), `tools/ota_mesh_push.py` (přes mesh
  skrz companion; potřebuje pythonovou knihovnu `meshcore`, admin heslo bere
  z `[secrets] admin_pw` v `platformio.local.ini`; s `--side` jde přenos po
  vedlejším kanálu mimo sdílený mesh), `tools/ota_pack.py info`. Přenos samotný
  je OTA engine kolekce
  [tth.meshcore](https://git.rfa.cz/tth-pub/meshcore-ansible) (modul
  `meshcore_fw_ota`), stejný kód pro nástroje i Ansible. Z telefonu: fork
  aplikace [meshcore-open](https://git.rfa.cz/tth-pub/meshcore-open), správa
  repeateru → Firmware update (OTA), deltu si najde v releasu sám.
  Postup a čísla: [docs/ota.md](docs/ota.md).
  Repeater XIAO ESP32-S3 se vydává jako `Xiao_S3_repeater-ota` se
  [dvěma sloty a návratem](docs/esp32-ota.md) (nové, vyzkoušené jen na lavici).
* **Experimentální i v rámci tohoto forku**: obrazy přicházejí s každým
  releasem (viz upozornění nahoře) a stabilitu neslibujeme. Repeater, room
  server a senzor na XIAO nRF52840 a repeater na SenseCAP Solar umí s naším
  bootloaderem `0.11.0-tth5` a novějším [vzít vadný obraz
  zpátky](docs/nrf52-rollback.md) (nové, vyzkoušené jen na lavici). Jinde druhá
  banka ani automatický návrat nejsou: vadný firmware, který nabootuje, běží,
  dokud nepošlete další; takový, který nenabootuje, chce USB/BLE DFU v ruce. Vyzkoušeno na lavici
  (XIAO, USB, mesh, vedlejší kanál) a od 13. 11. 2026 na dvou našich
  stožárech. Proti obrazu, který nabootuje s mrtvým rádiem, jsou watchdogy
  rádia (viz Diagnostika a provoz): pro uzly, kam posíláte OTA, zapněte
  `set radio.silence`. Proti obrazu bez OTA stojí asi 24 kB statické RAM
  a 22 kB flash.

### Sestavení

* Razítko verze v každém nRF52 envu (`v1.18.0-tth<sha>`, `+` = neuklizený
  strom), základní verze z upstreamového tagu (`tools/build_version.py`).
* `tools/`: nástroje na uzly – konzole (USB, BLE), flashování, testy na
  lavici, diagnostika ([tools/README.md](tools/README.md)). Desky podle jména
  bere z lokálního configu mimo repo (`tools/config.example.ini`).
* `hardware/cavity-box`: parametrická krabička pro dutinový filtr na stožár.

---

## About this fork (meshcore-tth)

*Česká verze [výše](#o-tomto-forku-meshcore-tth).*

> [!WARNING]
> **Experimental firmware -- not meant for regular users.** This fork and all
> its releases are a personal development branch for the nodes of one small
> network: a rolling release on upstream `dev`, built automatically about
> twice a day, with no stable channel, no support, and tried only on our own
> boards. It may carry bugs that take a node out of service, and getting one
> back then needs USB or BLE in hand. For everyday use flash the official
> MeshCore ([flasher.meshcore.io](https://flasher.meshcore.io)).

A fork of [meshcore-dev/MeshCore](https://github.com/meshcore-dev/MeshCore)
that runs the repeaters, sensors and bench boards of a small Czech network on
the CZ mesh (869.432 MHz). Upstream `main` and `dev` are merged automatically
twice a day; everything below is on top of that. Our code is marked
`CUSTOM (TeTeHacko)` in the source. The packet format on the air stays
upstream's; what is added is additive only: request types `0xF0` (admin OTA)
and `0xF1` (stats bundle), which a node without the fork does not answer, the
`tx_start_fail` and `tx_timeout` fields in the `stats-packets` JSON, and a version in
the KISS `GetDeviceName` reply.

The fork's and upstream's docs as a website:
<https://tth-pub.pages.rfa.cz/meshcore-tth/>

### Repeater: antispam (all of it off-switchable, none of it upstream)

**After flashing only the FairnessLimiter is on**, with limits about twice
above 30 days of real CZ mesh traffic: per channel a burst of 100 messages,
then one per 30 s; per sender 150 and one per 10 s; per advert origin 30 and
one per 10 min. It is a net for runaway floods, not a quota; `fairness off`
switches it off for good. The advert window, the filters and dry-run stay
off until you turn them on.

* **FairnessLimiter** -- token buckets on forwarded floods, keyed on the 1-byte
  ids already in the clear (channel hash, sender hash, advert origin). Port of
  Beanow's proposal [#1502](https://github.com/meshcore-dev/MeshCore/pull/1502),
  limits re-sized from 30 days of real CZ traffic.
  `fairness <on|off>`, `fairness cap`, `fairness refill`, `fairness grid`; direct-routed traffic is never limited.
* **Per-origin advert window** -- each node's flood advert forwarded at most
  once per N hours (`fairness advert <hours>`, `fairness advert clear`), ported from
  [DutchMeshCore](https://github.com/Dutch-MeshCore/MeshCore)'s AdvertLimiter.
  Aimed at nodes that re-advertise every minute.
* **Dry-run** -- `fairness dryrun on` counts every verdict but forwards anyway;
  `fairness air` reports the airtime shed (or that would be) per reason.
* **Channel filter** -- on channels whose key the repeater knows (Public and
  `#hashtag` channels), stop forwarding messages of listed sender names
  (`filter add <name>`, `filter del <name>`, `filter list`). Names are spoofable: it contains a runaway bot,
  it is not security.
* **Forward-deny rules -- `filter flow`** (max 24, floods only; reception
  is unaffected, only forwarding; keyless, so private channels too): kind `c`
  channel byte, `r` dest+src (optionally + first hop) or src+first hop (3 B, any destination), `n` ANON_REQ dest (login
  flood), `a` advert pubkey prefix, `p` relay in the path (2-4 bytes; 1-byte
  hops never match). Each rule has a mode (`block`, `throttle <s>` = one packet
  per `s` seconds, `dry` = count only), its own counters, an `auto` flag and an
  optional expiry (`ttl` / `expires`; whichever comes first of the absolute time
  and a countdown from boot). Paged listing (`filter flow list [page]`);
  `add|del|clear` reply with a `crc16` of the rules, auto and static sets
  separately. `filter hash add <hex> [secs]` and `filter path add <hex>` remain
  as aliases. Details: [docs/tth-commands.md](docs/tth-commands.md).
* **Statistics in one request** -- the binary request `0xF1` returns status,
  telemetry, the `fairness` and `filter flow` counters and checksums of the rules
  and of the configuration (`prefs_crc16`, regions included) in one reply of at
  most 150 B; more rules go to further pages. Saves the airtime of metrics
  collection. Format: [docs/stats-bundle.md](docs/stats-bundle.md).
* **Message age limit** -- `filter age <minutes>` / `filter age off` (opt-in, 1-10080 min): do not
  forward group texts on the decrypted channels whose sender timestamp is
  older; inactive while the repeater clock is unset. It judges the sender's
  clock, so companions without a time sync are dropped too -- keep it in days.
* `filter dryrun on` counts every `filter` verdict but forwards anyway.

### Diagnostics and operations

Every command of the fork, which builds have it and the defaults:
[docs/tth-commands.md](docs/tth-commands.md).

Repeater, room server and sensor (everything with a text console) have:

* **Radio watchdogs.** The hardware watchdog (nRF52: 30 s, counting during
  sleep too) only catches a frozen loop; two of our nodes were found deaf with
  the loop running, and only a reboot helped.
  * `set radio.silence <min>` -- **deaf receiver**: when the received-frame
    counter does not move for `<min>` minutes (a frame with a CRC error
    counts), the node re-arms its receiver first and reboots if that does not
    help either. Each such reboot doubles the threshold for the next boot (up
    to 16x) and the first frame received resets it, so a quiet site does not
    end in a reboot loop. Saved; **off by default** (`0`) -- pick a threshold
    well above the longest normal quiet spell of the site.
  * **Stalled TX** (repeater only): packets wait in the queue and the sent
    counter does not move -> re-arm the radio, then reboot. An empty queue
    never counts, except for 4 minutes after a packet was dropped unsent (60 s
    in the queue). **On, 15 min** (`RADIO_TXSTALL_MIN`); `set radio.txstall
    <min>|off` holds until the next reboot.
  * `get radio.reboots` -- reboots done by the watchdogs (survives power
    loss); `get boot` -- why the board last reset, and the hardfault record
    (also printed at boot).
  * `stats-hourly [rx|tx|…]` (repeater) -- frames heard and sent, errors and
    airtime per hour over the last 24 h; one field fits a reply over the mesh.
* `dfu [uf2|serial|ota]` -- a deterministic reboot into the bootloader (local
  console only); `i2c` -- bus scan.
* `start ldfu ota [MHz] [token]` (nRF52, also over the mesh as admin) -- hands
  the node over to the [LDFU](https://github.com/mesh-cz/LDFU) bootloader, which
  takes a whole image over the radio from an LDFU updater; with another
  bootloader the reply is `ERR`. It does not rescue a crashing but valid image.
  After an interrupted `fw apply` (`-ota`) it asks for the token from the reply.
  Details:
  [docs/tth-commands.md](docs/tth-commands.md).

The repeater also has:

* `blink` (flashes the LED, also over the mesh -- finds a node on a mast),
  `txpwr` (TX power until reboot, with RadioLib's verdict), TX-failure
  counters in the status reply.
* Observer variants only (`*-observer-ota`): text console over BLE next to USB,
  `ble <on|off>` saved across reboots (`RPT_BLE_DEFAULT_OFF`: starts off), own
  BLE PIN (`ble pin`), persisted connection TX power (`blepwr`), `bleconn`, a
  non-blocking BLE TX pump and connection parameters that hold on a weak
  link.
* Also observer variants only: a passive analyzer in the console --
  `nodes` (heard repeaters/rooms, multi-path join key), `rxlog` (every frame
  heard, type/path/SNR/RSSI), `pktlog` (raw frames for an observer feed; with
  `tx` also what the node transmitted itself), big paged replies.
* Own builds only, not in the releases:
  * channel bot (`BOT_CHANNEL_PSK`: `!link`, `!path`, `!snr`, `!heard`,
    `!noise`, `!ping`, `!help`, narrowed by `BOT_COMMANDS`, per-sender
    cooldown, ignore list) -- answers without repeating;
  * `RADIO_DIAG`: `radiostat` (SX1262 receiver state, hands off) and
    `radiokick <rx|clrirq|standby|agc>` (one recovery step at a time, gentlest
    first -- the first that helps names the broken layer);
  * `PIN_DIAG`: `dio1` (the chip's IRQ status against the level on the pin --
    which end of a dead DIO1 line is broken);
  * `LORA_POLL_IRQ`: DIO1-less operation for a board with a dead IRQ line.

### Core fixes

* **Replay protection of admin commands survives a reboot.** Upstream keeps a
  client's last timestamp in RAM only, so after every restart any captured
  command is accepted again -- a captured `reboot` reboots the node forever.
  Repeater, room server and sensor now write it to flash before acting on the
  command (`/s_acl_ts0|1`, alternating with a checksum, so a power cut mid-write
  does not lose it). A timestamp more than a day ahead of the node's clock
  (`ACL_TS_MAX_AHEAD`) is accepted but not stored, so a companion with a runaway
  clock cannot lock its admin out. Only admins are stored: a guest can only
  read, and with the empty guest password anybody is one, so its every
  request would be a flash write. Nothing changes for clients.
  Whatever may change the node (commands, logins) is written at once. Admin
  requests that only read (status, telemetry, stats, `get ...`) write at most
  once in 24 h (`ACL_TS_LAZY_SECS`), firmware chunks never: one write costs 4
  page erases, and a 40 KiB OTA made over a thousand of them. So after a power
  cut only the last day's reads can be replayed -- the node answers each once
  more, encrypted to the admin.
* **Passwords can no longer be guessed over the air at full speed.** Upstream
  checks every login without a limit and does not even answer a wrong one.
  After 4 wrong passwords within 3 minutes (`LOGIN_FAIL_MAX`,
  `LOGIN_FAIL_SECS`) no password is checked until the window ends. A client
  that is already an admin in the ACL always gets through -- nobody else can
  send a login in its name, so the attack cannot lock the admins out.
* **A replayed blank-password login no longer floods a reply.** A login from a
  client in the ACL with an empty password had no replay check; replayed, it
  gained nothing, but every copy made the node flood its reply over the mesh.
* TRACE no longer appends its path past the end of the payload; TRACE/PATH
  parsing and `Packet::readFrom` are bounds-checked.
* A telemetry SUBSCRIBE whose last record is cut short is refused; it used to
  overwrite up to 8 B of the next client in the ACL.
* `markSeen` is idempotent again (the send path was eating the dedup window).
* `calcMaxPacketMillis` fallback no longer underflows (a node went deaf on it).
* 2-byte path hashes are the default (`PATH_HASH_MODE_DEFAULT`); zero-hop
  packets carry `path_len = 0x00` as in upstream, and the node's pref applies
  to floods only.
* Failed transmits are re-queued with backoff instead of dropped.
* **An advert with an all-zero key no longer leaves the crypto block running.**
  On the nRF52840 the CC310 library stays powered after such a key until the next
  reboot, and one forged packet is enough. The node now refuses it before the
  library is called.
* **An nRF52 node's time no longer jumps 4.5 h ahead.** The FreeRTOS tick
  handler of the Adafruit core added 2^24 ticks at once when the tick count
  was even one tick ahead of the 24-bit RTC: `millis()`, uptime, airtime and
  the node's clock jumped 16384 s, sometimes several times within minutes, and
  the node sent adverts dated up to 18 h ahead. The framework is therefore our
  fork [tth-pub/Adafruit_nRF52_Arduino](https://git.rfa.cz/tth-pub/Adafruit_nRF52_Arduino)
  (meshcore-dev + this fix).
* **Nothing jumps 28 h ahead after 48.5 days of uptime.** On nRF52 `millis()`
  wrapped at 4,194,304,000 ms instead of 2^32, so every `millis()` difference
  across that point (clock, uptime, Dispatcher timers and airtime, queues,
  antispam windows) gained 100,663,296 ms once; the clock only moves forward,
  so the error stayed until a reboot. Our framework fixes the wrap point, the
  repeater and room server clock and uptime count through `MonotonicMillis`
  (port of upstream PR #3595), and comparisons against a precomputed time
  (`millis() > x`) on the GPS trackers, in ESP32 BLE, the DIO1 probe and the
  SX1276 CAD wait now compare differences -- so a tracker's position no longer
  stops refreshing after 48 days.
* **A stuck I2C bus no longer freezes the node.** With a sensor holding a line
  low, `Wire` used to wait forever. Now it returns an error (a probe after
  100 ms, a read within ~0.3 s; not a false "device ACKed") and resets the bus, so the sensors answer again once
  it is released, without a reboot. Adafruit PR #873, which took our fix in
  too; tested on a XIAO with SCL tied to GND.
* **A power loss during a save no longer loses the identity or the settings
  (nRF52).** The whole filesystem is 7 flash pages of 4 kB, and saving anything
  erases and rewrites some of them, along with the other files in them; the
  saved file itself was removed first and written after. Our framework now
  writes every page to a journal first (2 pages at `0xEB000`, at `0xD2000` on
  companions with ExtraFS) and finishes it at the next boot, and files are
  written aside (`<file>.tmp`) and renamed (port of upstream PR #3763; also
  `/ble_pin` and `/ble_pwr`). In a simulation of a power cut after every step
  nothing was lost as long as the new file fits; when it does not, it is
  rewritten in place as before. Saving the settings takes about 2 s instead of
  0.5 s, and an OTA delta has 56 kB instead of 64. On a companion this covers the
  identity and the settings; contacts and channels are on ExtraFS or QSPI and are
  written as before, too often for a journal.
* **A setting that could not be saved no longer answers `OK` (repeater, room
  server, sensor).** When the write to flash fails, `set`, `password`, `setperm`
  and `region default` answer `Error: not saved, applies only until reboot`: the
  value is in force, but the old or the default one is back after a reboot. For a
  value that waits for a reboot (`set radio`, `set freq`, a new key) the reply is
  `Error: not saved` -- it is not in force at all. To tell, `setperm` is saved at
  once, not 5 s later.
* **A companion no longer writes its contacts after every advert it hears.** It
  used to rewrite the whole file 5 s after each advert of a known contact. What
  only an advert changed (name, position, times) is now written at most once an
  hour, and before a reboot or power-off the firmware does itself; a power loss
  outside a save takes back the last hour of it at most. A new contact, a change
  from the app, a removal and a new path are written after 5 s as before.
  The stored adverts used to share and export a contact wait the same way
  (nRF52): up to 32 in RAM, where the app gets them at once, and written earlier
  when there is no room for more. The advert of a new contact is written at once.
* The transmit limit (`set dutycycle`) holds for long packets too. At a setting
  of 10 % a node with a full queue used to transmit up to 16 % of the time: a
  packet may start when only a part of its airtime is left in the budget, and
  the difference was forgiven. Now the node waits for it before the next packet.
  After a quieter time a node may spend the budget saved in the last hour at
  once, so a single hour can reach twice the limit.
* Per-packet RSSI captured at RX.
* An overlong `set radio ...` is refused instead of overwriting the stack.
* A contact the app adds without a location no longer gets stack garbage as
  its location (`ContactInfo` is zeroed before the fill); in the field it
  showed up as a room server without a location at 0.255433, 0.0. DM
  encryption was never affected: `BaseChatMesh::addContact()` clears
  `shared_secret_valid` itself.

### Power, clock, GPS

Every saving against upstream, with the measured current and its effect on
reception, is in one table: [docs/power.md](docs/power.md#summary-every-option-against-stock-firmware).
Measured against upstream on the same board (XIAO, 3.3 V): our repeater **6.87 mA**, upstream
v1.19.0 as shipped **10.13 mA** (−32 %; [protocol](docs/measurements/2026-12-04-stock-vs-tth/protocol.md)).
What that means for your node (board, firmware, settings, traffic, battery,
panel): [power calculator](docs/power-calculator.md).

* GPS duty cycle (`gps duty`), also on the T1000-E, which had none: the
  receiver runs only around a clock sync (once a day, after a window without
  a fix again in 6 h). A position request warms it for the next request.
* A node without GPS starts at its build epoch, not in 2024; the clock and a
  hardfault record survive a warm reset (`.noinit`); `clkreboot`.
* No blinking LED and slower BLE advertising on solar nodes.
* Battery level as an icon at the end of the advertised name: `set batt.icon
  on`, thresholds `set batt.icon.lo <mV>` and `set batt.icon.hi <mV>` (off by default; a long name has
  no room for it and the command says so).
* Optional RX duty cycle (`set radio.rxps <off|on|balanced|max>`, finer
  `set radio.rxps level <level>` 1-10; ported from EasySkyMesh PowerSaving): the SX1262 sleeps
  between short listening windows. Built into the public releases and
  **off**; it saves ~2 mA (2.9-3.7 mA, 29-38 %, on a SenseCAP Solar) but **may
  lose weak packets**: 13-28 % of reception below 0 dB SNR on mesh traffic
  (4. 12. 2026), not reproduced on a controlled bench on 12. 12.
  ([docs/power.md](docs/power.md)); one of our masts lost 16 % on the live mesh.
  Not for a mast until a soak answers it. SX1262 only, not the LR1110
  (T1000-E).
* RX duty cycle fixes: `set radio.rxps off` takes effect at once even in the
  state that used to stall, and reception is re-armed after the noise-floor
  calibration -- a mast running rxps no longer stops transmitting.
* The nRF52 main loop (`powersaving on`) sleeps tickless instead of waking
  ~1000 times a second; -0.35 mA on a XIAO ([docs/power.md](docs/power.md)).
  A received packet wakes it at once.
* Adaptive battery power saving (off by default): `set pwr.rxgain <mV> [mV]`
  switches the RX boost off and `set pwr.rxps <mV> [mV]` switches `rxps
  balanced` on when the cell drops below the threshold, and back above the
  upper one; `get pwr` shows the state. USB power and implausible readings (a
  board without a cell) are ignored. A manual `set radio.rxgain`/`radio.rxps`
  meanwhile only saves the setting; it applies once the battery recovers (an
  inventory re-run does not cancel the saving).
  A threshold that could not be written to flash is answered `Error: not
  saved…` instead of `OK` (`bootlock`/`cutoff` below as well): it holds only
  until the next reboot.
* The nRF52 boot undervoltage lock (`PWRMGT_VOLTAGE_BOOTLOCK`) is **off**,
  as in upstream since v1.18.0
  ([#2377](https://github.com/meshcore-dev/MeshCore/pull/2377)): its fixed
  3.3 V threshold kept LiFePO4 and LTO nodes from booting. The firmware boots
  on any cell chemistry; deep-discharge protection is up to the BMS or the
  cell's protection board. A configurable, chemistry-aware lock is waiting
  for upstream ([#2088](https://github.com/meshcore-dev/MeshCore/pull/2088)). The exception
  is `SenseCap_Solar_repeater` (Li-ion, our masts): the lock is on and both
  thresholds are settable at runtime, also as an admin over the mesh --
  `set pwr.bootlock <mV>` or `off` (default 3300; below it the node does not start
  and sleeps until the cell recovers; checked before the radio is started, so a
  node whose radio does not come up goes to sleep too) and `set pwr.cutoff <mV>` or `off` (default
  off; below it a running node switches off); `get pwr`
  ([docs/power.md](docs/power.md)).

### Sensors and companions

* `simple_sensor`: telemetry from an external station over UART
  (`BudkaLinkSensorManager`, one LPP channel per meter), `sensor read`.
* Sensors that would otherwise convert continuously (INA219, INA226, INA260,
  INA3221, BMP280) sleep between telemetry reads and measure on demand; the
  SHTC3 sleeps from init, not only after its first read. On the bench the
  INA226 cost 0.34 mA and the BMP280 0.42 mA without this (idea and first
  INA219 patch: Alkel Brostl; upstream PR meshcore-dev/MeshCore#4017). INA chips are told apart by their ID,
  so an INA226 is no longer taken for an INA219. The shunt (INA219, INA226,
  INA3221; the INA260 has it inside) is set at runtime and saved:
  `sensor set ina.shunt <mOhm>`. An INA226 in the battery line counts charge:
  `sensor set ina.coulomb 1` sums mAh drawn from and charged into the battery
  since boot (stats bundle; exporter `meshcore_battery_charge_{out,in}_mah_total`);
  it costs the chip's own ~0.33 mA.
* New sensor **BMP388 / BMP390** (pressure, temperature, altitude; address 0x77,
  0x76 with SDO to GND; `ENV_INCLUDE_BMP3XX`, default address
  `TELEM_BMP3XX_ADDRESS`). It measures on demand and sleeps between reads; the
  first conversion after boot, which this chip gets wrong, is spent during init.
* Companion with an SX1262 (released BLE images of the XIAO nRF52840, SenseCAP
  Solar, RAK4631 and Heltec T114): **sends a whole image to a node on an LDFU
  bootloader**, from a PC with `tools/ldfu_send.py`. Experimental, sending tried
  on the XIAO only; the companion is off the mesh during a transfer:
  [docs/ldfu-companion.md](docs/ldfu-companion.md).
* Companion: `gps duty` persists, bounded build-date copy. Private key
  export, reading the BLE PIN and changing it (CLI `set pin` included) work
  only over paired BLE, never over USB, a UART or WiFi/TCP, and the reply that
  carries the key or PIN goes back only where the request came from. (The
  v1.17 merge had silently disabled that gate; a build without BLE still
  trusts its one transport.) KISS modem: off-by-one in the name clamp.

### Public builds: Czech mesh defaults

Releases built from this repository (`pub-release`) come preset for the
Czech mesh, following the [meshcore.cz](https://meshcore.cz/) wiki, so a
freshly flashed node does not need the usual round of settings:

* radio 869.432 MHz / 62.5 kHz / SF7 / CR5 (all builds);
* repeater and room server: zero-hop advert off, flood advert every 25 h,
  10 % duty cycle (`get dutycycle` → `10.0%`; the deprecated `af` reads 9);
* repeater: regions `cz` and `cs` next to `*` -- add your own `cz-<kraj>`
  with `region put cz-xxx cz` + `region save`;
* 2-byte path hashes (this fork's default);
* repeater: the channel filter (`filter add <name>`) is built in for Public,
  `#meshcore` and `#test`, with an empty list -- it does nothing until you
  add a name.

They apply only to a node with no saved settings (new, or after an erase):
a reflash keeps whatever the node already has, and regions you removed and
saved stay removed. Set a name and an admin password yourself.

**The companion's BLE PIN is the public `123456`** (boards with a display
draw their own and show it). Whoever pairs with it owns the companion:
messages, contacts, private key export. So change it in the app after the
first pairing. And with the board in hand neither the PIN nor a password
protects anything: the flash is not locked and the bootloader takes any
firmware. Treat a lost or stolen node as compromised -- for a repeater,
change the admin password wherever it was the same and drop its key from
ACLs; for a companion, treat the channels it held as known.

Observer variants (`*_repeater-observer-ota-*`) of the nRF52 repeaters (XIAO,
SenseCAP Solar, RAK4631, T1000-E, Heltec T114) add the `nodes` / `rxlog` /
`pktlog` rings and a text console over BLE, for reading the repeater over
USB or BLE ([meshcore-repeater-observer](https://git.rfa.cz/tth-pub/meshcore-repeater-observer)).
These rings and `stats-hourly` replace upstream's text log (`log start`),
so it is off there (`DISABLE_PACKET_LOG`): on a mast the file fills InternalFS
(28 kB) in about a quarter of an hour, and then prefs no longer save.
The BLE console is **off** after flashing (`RPT_BLE_DEFAULT_OFF`). It has no
login of its own, only the BLE PIN, and the build's PIN is the public
placeholder `123456`. So first set your own -- in the USB console, or as
admin over the mesh (remote CLI in the app): `ble pin <6 digits>` (saved, survives a reboot and a reflash; it also drops
every existing bond, so paired devices pair again). Only then `ble on` --
these builds refuse it while the PIN is still the placeholder. `ble` shows
whether the PIN is `own` or `build default`, never the PIN itself. Releases
up to `tth-654d53f3` do not have `ble pin`: keep BLE off there and use USB.

### Flashing a release

Every release is an automatic build on upstream `dev` (see the warning
above), not a stable version. Flash it only on nodes you can reach, and each
new release on one of them first.

Files are in [Releases](https://git.rfa.cz/tth-pub/meshcore-tth/releases), mirrored, older ones included (the last 30 against 5), to
[GitHub](https://github.com/TeTeHacko/MeshCore-TTH/releases) (`.github/gh-release-mirror.sh`).
A release is named after the upstream version and the date, e.g.
`v1.18.0+tth.20261112` (a second one that day `.2`), and its notes list the
changes since the previous release. One set per board and role
(`<board>_<role>-<release>`, e.g. `Xiao_nrf52_repeater-ota-v1.18.0+tth.20261112.zip`):
`.zip` and `.uf2` for nRF52 boards, `.bin` for ESP32 (`-merged.bin` is the
full image for a blank board, the plain `.bin` an update), `.uf2` for RP2040
(Waveshare RP2040-LoRa: drop it on the `RPI-RP2` drive, board in BOOTSEL;
since 9. 12. 2026; confirmed on hardware by a user on 13. 12.: it boots and
reads an INA219 and a BMP280 on GP4/GP5). `SHA256SUMS` lists
the checksums. Releases up to 12. 11. 2026 were named `tth-<sha>`.

What to download (`<board>`: `Xiao_nrf52`, `SenseCap_Solar`, `RAK_4631`,
`t1000e`, `Heltec_t114`):

| node | file | boards |
|---|---|---|
| repeater | `<board>_repeater-ota-…` | all five nRF52 |
| repeater with a BLE console for the observer | `<board>_repeater-observer-ota-…` | all five nRF52 |
| room server | `<board>_room_server-ota-…` | XIAO, RAK4631 |
| sensor | `Xiao_nrf52_sensor-ota-…` | XIAO |
| companion | `<board>_companion_radio_ble-…` | all five nRF52, `Heltec_v3` |
| Heltec V3 | `Heltec_v3_repeater-…` | ESP32 |
| XIAO ESP32-S3 repeater | `Xiao_S3_repeater-ota-…` | ESP32-S3 with a Wio-SX1262 on the header pins (not the B2B connector kit); [first flash](docs/esp32-ota.md#moving-a-node-to-it) |
| Waveshare RP2040-LoRa | `waveshare_rp2040_lora_{repeater,room_server,companion_radio_usb}-…` | RP2040 |

The nRF52 repeater, room server and sensor are published **only with
admin-pushed update** (`-ota`, described below).
If you run an image without it, flash the `-ota` image of your board and role
once over USB or BLE (`start ota`; observer → `-observer-ota`); the node's
settings and identity are kept.

**nRF52 (XIAO, RAK4631, SenseCAP Solar, T1000-E, T114) with the
[MeshCore web flasher](https://flasher.meshcore.io)** -- Chrome, Edge or
Chromium on a computer (Web Serial; not Firefox or Safari):

1. Connect the board over USB.
2. Click **Custom Firmware** and choose the `.zip` for your board.
3. Click **Enter DFU mode** and pick the board's serial port. The board
   restarts into its bootloader and shows up as a new port.
4. Click **Flash!** and pick that new port. About 30 s, then the board
   restarts into the new firmware.
5. **Console** in the flasher (or any serial terminal, 115200) checks the
   result: `ver` shows `v1.xx.x-tth<sha>`, the same as the "Verze v uzlu"
   (node version) line in the release notes.

**Do not click Erase Flash** unless you want a new node: it wipes the
identity (the node's key and everything that knows it) together with all
settings. A plain flash keeps them.

Tried on a XIAO (repeater-observer, 3. 11. 2026). ESP32 `.bin` through the
same Custom Firmware button is untested here.

Without the web flasher: on most boards a double-tap of reset opens the
bootloader as a USB drive; copy the `.uf2` onto it. Or
`adafruit-nrfutil dfu serial -pkg <file>.zip -p <port> -b 115200` with the
board in the bootloader.

After flashing a new node, set it up in the console: `set name <name>`,
`password <admin password>` (at most 15 characters), your own region with
`region put cz-<kraj> cz` + `region save`. A repeater forwards from its
first boot (upstream default) and these builds are on the live CZ frequency:
on a desk without its antenna, `set repeat off` until it is in place.

### Experimental: firmware update pushed by the admin (`*-ota`)

Every nRF52 build with a text console (repeater, observer, room server,
sensor) is published as an **experimental** `*-ota` / `*-observer-ota` image;
since 31. 12. 2026 there is no image without it. It takes a new firmware from
its admin with the `fw …` commands: on the USB or BLE console, or **over the mesh as remote admin
CLI**. No bootloader change, no second bank: the node stores the package in
free flash, checks all of it (signature, hashes, the delta applied dry) and
rewrites itself only on `fw apply`, from a routine running in RAM. A power
cut during the rewrite leaves it in the bootloader, back via USB/BLE DFU. With
an LDFU bootloader it comes back over the radio and asks for the token
`fw apply` printed (or your own: `fw apply <16 hex>`).

* Each `*-ota` image comes with a full package
  `<board>_<role>-ota-<release>.mcfw` (USB/BLE only) and a delta
  `….from-<earlier release>.mcfw` from every kept earlier release, typically
  a few kB.
* **Over the mesh a node takes only a delta, and never an older version than
  it runs** -- enforced by the node, not by the tool. A full image or a step
  back only locally (`fw apply downgrade`). `fw apply` wants the battery at
  3.8 V or more unless the node runs on USB.
* Packages and `SHA256SUMS` are signed by `meshcore-ota@tth-pub`, and an
  `*-ota` image accepts no other signature. Checking the downloads:
  `ssh-keygen -Y verify -f tools/ota_allowed_signers -I meshcore-ota@tth-pub
  -n meshcore-ota -s SHA256SUMS.sig < SHA256SUMS`. Your own build with your own
  key: `[ota] pubkey` in `platformio.local.ini`.
* The first `*-ota` image is flashed the usual way (above), later ones go as
  deltas. The node keeps its settings: `-ota` has the same flash and
  InternalFS layout as an image without it. Tools: `tools/ota_push.py` (USB), `tools/ota_mesh_push.py` (over the
  mesh through a companion; needs the `meshcore` Python library, takes the
  admin password from `[secrets] admin_pw` in `platformio.local.ini`; `--side`
  carries the transfer on a side channel, off the shared mesh),
  `tools/ota_pack.py info`. The transfer itself is the OTA engine of the
  [tth.meshcore](https://git.rfa.cz/tth-pub/meshcore-ansible) Ansible
  collection (module `meshcore_fw_ota`), one code for the tools and Ansible.
  From a phone: the [meshcore-open](https://git.rfa.cz/tth-pub/meshcore-open)
  fork, repeater management → Firmware update (OTA), which finds the delta in
  the release by itself. How it works and bench numbers:
  [docs/ota.md](docs/ota.md).
  The XIAO ESP32-S3 repeater is released as `Xiao_S3_repeater-ota` with
  [two slots and a rollback](docs/esp32-ota.md) (new, tried on the bench only).
* **Experimental even within this fork**: the images come with every
  release (see the warning above), no promise of stability. The XIAO nRF52840
  repeater, room server and sensor and the SenseCAP Solar repeater [take a bad
  image back](docs/nrf52-rollback.md) on our bootloader `0.11.0-tth5` or newer
  (new, tried on the bench only). Elsewhere there is no second bank and no
  automatic rollback: a bad firmware that boots keeps running until you push
  the next one; one that does not boot needs USB/BLE DFU in hand. Tried on the bench
  (XIAO, USB, mesh, side channel) and on two of our masts since 13. 11. 2026.
  The radio watchdogs (see Diagnostics and operations) catch an image that
  boots with a dead radio: switch `set radio.silence` on for nodes you push
  to. Costs about 24 kB of static RAM and 22 kB of flash over an image without
  OTA.

### Build

* Version stamping in every nRF52 env (`v1.18.0-tth<sha>`, `+` = dirty tree),
  base version from the upstream tag (`tools/build_version.py`).
* `tools/`: host tools for the nodes -- consoles (USB, BLE), flashing, bench
  tests, diagnostics ([tools/README.md](tools/README.md)). Board names come
  from a local config outside the repo (`tools/config.example.ini`).
* `hardware/cavity-box`: parametric enclosure for a cavity filter on a mast.

---

*Níže je README upstreamového MeshCore. Jeho flasher, klienti a návody se
týkají oficiálního firmwaru, ne releasů tohoto forku. / Below is upstream
MeshCore's README: its flasher, clients and guides refer to the official
firmware, not to this fork's releases.*

## About MeshCore

MeshCore is a lightweight, portable C++ library that enables multi-hop packet routing for embedded projects using LoRa and other packet radios. It is designed for developers who want to create resilient, decentralized communication networks that work without the internet.

## 🔍 What is MeshCore?

MeshCore now supports a range of LoRa devices, allowing for easy flashing without the need to compile firmware manually. Users can flash a pre-built binary using tools like Adafruit ESPTool and interact with the network through a serial console.
MeshCore provides the ability to create wireless mesh networks, similar to Meshtastic and Reticulum but with a focus on lightweight multi-hop packet routing for embedded projects. Unlike Meshtastic, which is tailored for casual LoRa communication, or Reticulum, which offers advanced networking, MeshCore balances simplicity with scalability, making it ideal for custom embedded solutions, where devices (nodes) can communicate over long distances by relaying messages through intermediate nodes. This is especially useful in off-grid, emergency, or tactical situations where traditional communication infrastructure is unavailable.

## ⚡ Key Features

* Multi-Hop Packet Routing
  * Devices can forward messages across multiple nodes, extending range beyond a single radio's reach.
  * Supports up to a configurable number of hops to balance network efficiency and prevent excessive traffic.
  * Nodes use fixed roles where "Companion" nodes are not repeating messages at all to prevent adverse routing paths from being used.
* Supports LoRa Radios – Works with Heltec, RAK Wireless, and other LoRa-based hardware.
* Decentralized & Resilient – No central server or internet required; the network is self-healing.
* Low Power Consumption – Ideal for battery-powered or solar-powered devices.
* Simple to Deploy – Pre-built example applications make it easy to get started.

## 🎯 What Can You Use MeshCore For?

* Off-Grid Communication: Stay connected even in remote areas.
* Emergency Response & Disaster Recovery: Set up instant networks where infrastructure is down.
* Outdoor Activities: Hiking, camping, and adventure racing communication.
* Tactical & Security Applications: Military, law enforcement, and private security use cases.
* IoT & Sensor Networks: Collect data from remote sensors and relay it back to a central location.

## 🚀 How to Get Started

- Watch the [MeshCore QuickStart Playlist](https://www.youtube.com/watch?v=iaFltojJrAc&list=PLshzThxhw4O4WU_iZo3NmNZOv6KMrUuF9) by The Comms Channel
- Watch the [MeshCore Technical Presentation](https://www.youtube.com/watch?v=OwmkVkZQTf4) by Liam Cottle.
- Read through our [Frequently Asked Questions](./docs/faq.md) and [Documentation](https://docs.meshcore.io).
- Flash the MeshCore firmware on a supported device.
- Connect with a supported client.

For developers:

- Install [PlatformIO](https://docs.platformio.org) in [Visual Studio Code](https://code.visualstudio.com).
- Clone and open the MeshCore repository in Visual Studio Code.
- For the LilyGO T3 STM32, see the [board build and flashing guide](./variants/lilygo_t3_stm32/README.md).
- See the example applications you can modify and run:
  - [Companion Radio](./examples/companion_radio) - For use with an external chat app, over BLE, USB or Wi-Fi.
  - [KISS Modem](./examples/kiss_modem) - Serial KISS protocol bridge for host applications. ([protocol docs](./docs/kiss_modem_protocol.md))
  - [Simple Repeater](./examples/simple_repeater) - Extends network coverage by relaying messages.
  - [Simple Room Server](./examples/simple_room_server) - A simple BBS server for shared Posts.
  - [Simple Secure Chat](./examples/simple_secure_chat) - Secure terminal based text communication between devices.
  - [Simple Sensor](./examples/simple_sensor) - Remote sensor node with telemetry and alerting.

The Simple Secure Chat example can be interacted with through the Serial Monitor in Visual Studio Code, or with a Serial USB Terminal on Android.

## ⚡️ MeshCore Flasher

We have prebuilt firmware ready to flash on supported devices.

- Launch https://meshcore.io/flasher
- Select a supported device
- Flash one of the firmware types:
  - Companion, Repeater or Room Server
- Once flashing is complete, you can connect with one of the MeshCore clients below.

## 📱 MeshCore Clients

**Companion Firmware**

The companion firmware can be connected to via BLE, USB or Wi-Fi depending on the firmware type you flashed.

- Web: https://app.meshcore.nz
- Android: https://play.google.com/store/apps/details?id=com.liamcottle.meshcore.android
- iOS: https://apps.apple.com/us/app/meshcore/id6742354151?platform=iphone
- NodeJS: https://github.com/liamcottle/meshcore.js
- Python: https://github.com/fdlamotte/meshcore-cli

**Repeater and Room Server Firmware**

The repeater and room server firmware can be set up via USB in the web config tool.

- https://config.meshcore.io

They can also be managed via LoRa in the mobile app by using the Remote Management feature.

## 🛠 Hardware Compatibility

MeshCore is designed for devices listed in the [MeshCore Flasher](https://meshcore.io/flasher)

## 📜 License

MeshCore is open-source software released under the MIT License. You are free to use, modify, and distribute it for personal and commercial projects.

## Contributing

Please submit PR's using 'dev' as the base branch!
For minor changes just submit your PR and we'll try to review it, but for anything more 'impactful' please open an Issue first and start a discussion. It is better to sound out what it is you want to achieve first, and try to come to a consensus on what the best approach is, especially when it impacts the structure or architecture of this codebase.

Here are some general principles you should try to adhere to:
* Keep it simple. Please, don't think like a high-level lang programmer. Think embedded, and keep code concise, without any unnecessary layers.
* No dynamic memory allocation, except during setup/begin functions.
* Use the same brace and indenting style that's in the core source modules. (A .clang-format is probably going to be added soon, but please do NOT retroactively re-format existing code. This just creates unnecessary diffs that make finding problems harder)

Help us prioritize! Please react with thumbs-up to issues/PRs you care about most. We look at reaction counts when planning work.

### Running unit tests

To run unit tests, run the following command:

```bash
pio test --environment native --verbose
```

## Road-Map / To-Do

There are a number of fairly major features in the pipeline, with no particular time-frames attached yet. In very rough chronological order:
- [X] Companion radio: UI redesign
- [X] Repeater + Room Server: add ACL's (like Sensor Node has)
- [X] Standardise Bridge mode for repeaters
- [ ] Repeater/Bridge: Standardise the Transport Codes for zoning/filtering
- [X] Core + Repeater: enhanced zero-hop neighbour discovery
- [ ] Core: round-trip manual path support
- [ ] Companion + Apps: support for multiple sub-meshes (and 'off-grid' client repeat mode)
- [ ] Core + Apps: support for LZW message compression
- [ ] Core: dynamic CR (Coding Rate) for weak vs strong hops
- [ ] Core: new framework for hosting multiple virtual nodes on one physical device
- [ ] V2 protocol spec: discussion and consensus around V2 packet protocol, including path hashes, new encryption specs, etc

## 📞 Get Support

- Report bugs and request features on the [GitHub Issues](https://github.com/meshcore-dev/meshcore/issues) page.
- Find additional guides and components on [my site](https://buymeacoffee.com/ripplebiz).
- Join [MeshCore Discord](https://meshcore.gg) to chat with the developers and get help from the community.
