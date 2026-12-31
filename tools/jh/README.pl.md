# CLI hosta jh

*Dostępna jest także [wersja angielska](README.md).*

`jh json inspect` odczytuje JSON, wybiera wartość przez JSON Pointer i może
zapisać albo sprawdzić plik wynikowy. Korzysta z parsera i API plików jhbase.
`jh json validate` sprawdza dokument według podzbioru schematów sprzętowych,
także z odwołaniami między lokalnymi plikami. `jh generate device-defaults`
czyta katalog typów komponentów HAL i zapisuje albo sprawdza generowany
nagłówek ich wartości domyślnych, a `jh generate features` robi to samo
z nagłówkiem i danymi CMake rejestru funkcji HAL. `jh generate boards`
zapisuje albo sprawdza pliki płytek przechowywane w repozytorium.
`scripts/jh generate all --root .`, a przez niego hook pre-commit i bramka,
uruchamiają te generatory przez opisany niżej launcher. `jh config inspect` odczytuje `hal_project_config.h` projektu tak,
jak widzi go kompilacja. `jh feature list` i `jh feature resolve` podają
rejestr funkcji oraz rozwiązane funkcje, o które prosi jedna kompilacja;
`jh feature lint` sprawdza żądania funkcji w nagłówkach i manifestach
projektów. `jh board` sprawdza i wypisuje rejestr płytek oraz zapisuje
konfigurację jednej kompilacji, a `jh clock` sprawdza i wypisuje rejestr drzew
zegarów.
`jh firmware read` zapisuje kopię całego flash wybranego urządzenia do ponownego reflasha.
`jh firmware upload` wgrywa plik ELF do STM32G474 przez OpenOCD.
`jh ota discover` wyświetla urządzenia odpowiadające na żądania wykrywania OTA
JaszczurHAL. Domyślnie rozsyła zapytanie po lokalnych interfejsach IPv4.
`--host <nazwa|IPv4>` wskazuje adres docelowy. `--port` i `--listen-port`
domyślnie używają UDP/8266. `--listen-port 0` wybiera port tymczasowy. Narzędzie
wybiera go także wtedy, gdy stały port jest zajęty lub system odmawia do niego
dostępu. `--timeout-ms` ustala czas zbierania odpowiedzi i domyślnie wynosi 1000 ms.
`--json` zwraca wersjonowany obiekt z tablicą `devices`, która jest pusta przy
braku odpowiedzi. Nazwy hostów w odpowiedziach mogą zawierać spacje i znaki
UTF-8.
`jh ota upload --file <ścieżka> --target <id> --host <nazwa|IPv4>` wysyła
gotowy obraz firmware do wybranego urządzenia. Polecenie podpisuje kontener
`.ota` dla RP i może go zapisać przez `--output`. Dla ESP-IDF przyjmuje plik
BIN aplikacji. Przed wysłaniem sprawdza deskryptor aplikacji i identyfikator
układu. `--sha256` porównuje plik z sumą z manifestu artefaktów i akceptuje
wielkie i małe litery w zapisie szesnastkowym. `--slot-size` ogranicza dane
obrazu RP z pominięciem nagłówka kontenera albo cały BIN ESP-IDF do
pojemności podanej przez urządzenie. Hasło
pochodzi ze zmiennej wskazanej przez `--password-env`. Urządzenie z OTA bez
hasła wymaga jawnego `--allow-empty-password`. Domyślne wartości `--port` i
`--listen-port` to odpowiednio UDP/8266 i TCP/8266. Po zaakceptowaniu obrazu
wynik JSON zawiera adres urządzenia (`address`) i liczbę bajtów (`bytes`).
`jh target` wypisuje targety z biblioteką linkowalną i ich fakty builda,
a `jh library` kompiluje, instaluje i sprawdza tę bibliotekę; `jh esp`
kompiluje i ponownie sprawdza firmware ESP-IDF. `jh compile` kompiluje
firmware projektu VS Code albo tylko planuje lub konfiguruje ten build.
`jh serial list` wypisuje porty szeregowe z ich tożsamością USB, a
`jh monitor` uruchamia trwały monitor portu szeregowego zadań VS Code; zob.
[Porty szeregowe i monitor](#porty-szeregowe-i-monitor).

Przed konfiguracją przygotuj zależności hosta w wersjach wskazanych przez repozytorium:

```sh
cmake -P scripts/jh_components.cmake -- component jhbase
cmake -P scripts/jh_components.cmake -- component utf8proc
cmake -P scripts/jh_components.cmake -- component pcre2
cmake -P scripts/jh_components.cmake -- component bearssl
```

Build wymaga też utf8proc, którego pin dostarcza jhbase, w osobnym checkoutcie
`third_party/utf8proc`: katalog typów sprawdza jednostki jako drukowalny tekst
NFC przez `jb::unicode`.

PCRE2 i BearSSL znajdują się w ignorowanych checkoutach wskazanych przez
`third_party/pcre2_version.conf` i `third_party/bearssl_version.conf`.
Konfiguracja i build sprawdzają ich rewizję oraz czystość źródeł bez
pobierania i zmieniania zależności. Wspólny helper jhbase
sprawdza origin i rzeczywiste bajty źródeł, także zmiany ukryte flagami indeksu
Gita. Nieużywany submoduł `deps/sljit` musi pozostać pustym katalogiem.
Program linkuje statycznie PCRE2-8 bez JIT oraz BearSSL, którego `jh fixture`
używa do serwerów TLS i certyfikatów testowych.

Buduj z katalogu checkoutu JaszczurHAL, na CMake co najmniej 3.22:

```sh
cmake -S tools/jh -B .build/jh -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++
cmake --build .build/jh
ctest --test-dir .build/jh --output-on-failure
```

Na Windows użyj developer PowerShell Visual Studio. Dla Visual Studio 2026
generator to `"Visual Studio 18 2026"` i wymaga CMake co najmniej 4.2:

```powershell
cmake -S tools/jh -B .build/jh -G "Visual Studio 17 2022" -A x64
cmake --build .build/jh --config Release
ctest --test-dir .build/jh -C Release --output-on-failure
```

`scripts/jh` (Linux) i `scripts/jh.ps1` (Windows, `-Arch x64|x86`) budują
narzędzie przy pierwszym użyciu w `.build/host-tools/<wariant>/<klucz>/bin`
i uruchamiają je, odbudowując tylko po zmianie wejścia; bootstrap opisuje
[opis skryptów](../../doc/api/pl/00_scripts.md). Ręczny build poniżej to ten
sam projekt, który budują launchery.

To osobny projekt hostowy. Buduje to samo jhbase co reszta HAL: przypięty
checkout `third_party/jhbase` (`scripts/ensure_jhbase.sh`) albo checkout
wskazany zmienną środowiskową `JH_JHBASE_DIR`. Włącza dla niego `JHBASE_HOST`
i nie korzysta z buildu firmware. Etap `host` w `runalltests.sh` buduje
narzędzie i uruchamia te sprawdzenia.

Na Linuksie executable znajduje się w `.build/jh/jh`, a na Windows
w `.build/jh/Release/jh.exe`. W przykładach `jh` oznacza ten
konkretny program:

```sh
jh --help
jh --version --json
jh json inspect --file tests/fixtures/device_tree/cases.json --pointer /cases/0/expected --json
jh json inspect --file input.json --pointer /limits/max --output result.json
jh json inspect --file input.json --pointer /limits/max --output result.json --check --json
jh json validate --file input.json --schema config/hardware/device_tree.schema.json --json
jh generate device-defaults --root . --check
jh generate device-defaults --root . --write --json
jh config inspect --header examples/13_adc/hal_project_config.h --define HAL_TARGET_RP2040 --json
```

Ścieżki wejściowe są rozwiązywane względem cwd odczytanego raz na wejściu.
Argumenty Windows pochodzą z `wmain` i są zamieniane z UTF-16 na UTF-8.
Opcje przyjmują `--name value` albo `--name=value`; flagi nie mają wartości.
Nieznane opcje, dodatkowe słowa polecenia i powtórzona opcja, której pomoc nie
opisuje jako powtarzalnej, dają błąd.
`-h` i `-V` oznaczają pomoc oraz wersję. `--` kończy analizę opcji.
Wartość zaczynająca się od `--` wymaga zapisu `--name=value`.
Brak `--pointer` wybiera root; nazwy nie są normalizowane do NFC.

Bez `--json` inspect wypisuje wybrany raw JSON i LF. `--output` zapisuje te same
bajty przez atomowe API plików i zachowuje mtime, jeśli plik już pasuje.
Nie wypisuje wtedy wartości na stdout. `--check` wymaga `--output`, porównuje
bajty bez zmian w plikach i zgłasza różnicę na stderr. Domyślny limit wejścia
wynosi 16 MiB; `--max-bytes` przyjmuje od 0 do 64 MiB. Parser ogranicza też
głębokość do 256, liczbę wartości do 1000000, dzieci kontenera do 100000,
token liczby do 1 MiB, a pracę porównywania kluczy do
`32 * max_bytes + 1 MiB` jednostek.

Z `--json` stdout zawiera jeden obiekt JSON w UTF-8 i LF. Są w nim
`formatVersion: 1`, `command` oraz symboliczny `status`. Udany inspect dodaje
`source`, `pointer` i `value`; zapis pliku także `output`, `changed` i
`checkOnly`. Tokeny liczb zachowują dokładny zapis. Błąd zawiera opis, wskazany Pointer oraz,
gdy są dostępne, plik, offset bajtowy, linię i kolumnę bajtową liczone od 1
oraz kod parsera `jsonError`. Pomoc i wersja także mają wyniki JSON.
Diagnostyka dla człowieka trafia na stderr.

Walidacja zwraca wybrane błędy w kolejności Pointerów: tokeny dziesiętne
porównuje liczbowo, a pozostałe według punktów kodowych Unicode. Wynik JSON ma
`command: "json.validate"`, `source`, `schema` oraz tablicę `errors`. Każdy błąd
zawiera `instancePointer`, `schemaUri`, `schemaPointer`, `reason` i `message`.
`schemaUri` koduje nazwy plików procentowo. Lokalizacja reguły wskazuje
właściwe słowo kluczowe po rozwiązaniu `$ref`.
Komunikaty dla człowieka trafiają na stderr; udana walidacja bez `--json`
niczego nie wypisuje.

Obsługiwane są słowa kluczowe używane przez `config/hardware/*.schema.json`.
To podzbiór JSON Schema. Nieznane słowa i nieobsługiwane konstrukcje regex dają
jawny błąd. Odwołania wskazują lokalne ścieżki z ukośnikami i fragmenty JSON
Pointer z dekodowaniem procentowym. Odwołania sieciowe nie są obsługiwane.
Regex przeszukuje UTF-8 z newline LF i klasą `\s` zgodną z Pythonem. Adapter
obsługuje wzorce produkcyjne, także lookahead i `\uXXXX`. PCRE2 ma dane Unicode
17.0; rozwinięcie whitespace jest jawne. Klasy takie jak `\w` i `\d`,
backreferences oraz inline flags nie są obsługiwane.
Klasy POSIX i niepoprzedzone znakiem escape `]` tuż po `[` lub `[^` także dają
błąd. Literalny nawias zamykający w klasie zapisz jako `\]`.

Liczby są porównywane dokładnie w `const`, `enum`, `uniqueItems`, granicach
liczbowych i `integer`. Na przykład `0.1` różni się od `0.10000000000000001`,
`1` równa się `1.0`, a `true` różni się od `1`. To może zmienić wynik względem
zaokrągleń binary64 w walidatorze Python. Walidacja nie dodaje defaults ani
nie normalizuje tekstu. Konwersja do docelowego typu zmiennoprzecinkowego
pozostaje osobnym krokiem.

Limity walidacji obejmują 50 milionów jednostek pracy, 64 zagnieżdżone oceny
schematu, 100000 wartości schematów we wszystkich unikalnych dokumentach,
64 MiB wejścia schematów, 256 załadowanych plików,
1024 zachowane błędy, 1 MiB tekstu diagnostyki, Pointery do 8192 bajtów i
identyfikatory dokumentów do 32768 bajtów. Zdekodowana wartość ma najwyżej
16 KiB, a wzorzec 4096 bajtów. Regex ma arenę alokacji 2 MiB, limit match heap
1 MiB, milion kroków dopasowania i głębokość 128. Wyczerpanie limitu daje
`HAL_EOVERFLOW` przed opublikowaniem części błędów. Wewnętrzne API C w
[jh_json_schema.h](json/jh_json_schema.h) przyjmuje scratch użytkownika,
własne limity i opcjonalne callbacki dokumentów oraz raportów.
Rozwiązywanie konfiguracji sprzętu dodaje do budżetu pracy jeden przebieg
schematu głównego na poziom zagnieżdżenia i token danych, do 4294967295 jednostek
na hostach 32- i 64-bitowych. Pozwala to walidować większe drzewa urządzeń przy
skończonym budżecie. Wyczerpanie limitu ma kod diagnostyki `JH-HW-SCHEMA`
i kod wyjścia 4.

`jh_json_read_settings` z [jh_json_file.h](json/jh_json_file.h) czyta pliki VS Code i manifesty
projektów tak samo jak `load_json_file` w narzędziach Pythona. Przyjmuje komentarze poza stringami, ostatnią wartość powtórzonej
nazwy oraz `NaN`/`Infinity`. Brakujący plik daje pusty obiekt, a korzeń musi
być obiektem. Liczby zachowują oryginalne tokeny. W odróżnieniu od Pythona
odrzuca escape `\u` niesparowanego surogatu, stosuje limity parsera (256
zagnieżdżonych kontenerów, 100000 członków w każdym) i przyjmuje liczbę
całkowitą dłuższą niż 4300 cyfr, na które pozwala `int()` w Pythonie 3.11+.
Żadne polecenie `jh` jeszcze z niego nie korzysta. Test `jh_settings` sprawdza
sam czytnik, a `jh_settings_compat` porównuje go z czytnikiem JSON w CMake
na plikach `.vscode` poza `tests/hardware` i sprawdza jawne oczekiwania dla
przypadków brzegowych.


`jh repository files --root <checkout> --git <bezwzględny-executable>` uruchamia
Git bez powłoki przez `jb::host`. Przekazuje `-C <root> ls-files --cached
--others --exclude-standard -z`, dziedziczy środowisko i cwd wywołującego.
Surowy stdout zachowuje wszystkie bajty, w tym separatory NUL oraz nazwy
plików POSIX spoza UTF-8. Stderr dziecka jest przekazywany bez zmian. `--json`
zwraca tablicę UTF-8 `paths`, `root` i pola procesu `started`, `exited`,
`exitCode`, `termSignal`, `nativeError`; nazwa spoza UTF-8 w tym trybie daje
jawny błąd. `--max-bytes` ogranicza przechwycone bajty nazw w trybie JSON
z domyślną wartością i maksimum jak przy inspekcji. `--timeout-ms` przyjmuje
0-4294967295; zero oznacza oczekiwanie bez końca. SIGINT, SIGTERM lub SIGHUP
(Ctrl+C lub Ctrl+Break na Windows) żąda anulowania i czeka na cleanup procesu. Timeout daje kod 124,
anulowanie 130; pozostałe kody wyjścia Gita są zachowane. Błąd uruchomienia
lub przekazywania wyjścia daje kod 3 (4 przy alokacji lub limicie bajtów),
a status JSON wskazuje przyczynę.
Te kody procesów dotyczą wyłącznie `repository files`.

Klient może podać `--json --json-version 1`. Nieobsługiwana wersja główna daje
`HAL_EUNSUPPORTED` i kod 2 przed wykonaniem komendy, w aktualnie obsługiwanej
kopercie wyniku. Brak opcji wybiera wersję 1. W obrębie wersji głównej klient
musi ignorować nieznane pola; znaczenia i typy istniejących pól pozostają
stałe. Zmiana zrywająca zgodność wymaga nowej wersji głównej.

## Porty szeregowe i monitor

`jh serial list` wypisuje porty, spośród których wybiera runtime VS Code:
w Linuksie istniejące urządzenia `/dev/ttyACM*` i `/dev/ttyUSB*` z ich
nazwami w `/dev/serial/by-id` i metadanymi USB z sysfs, a w Windows porty
`COMn`. W Linuksie pomija wpisy o nazwach, które nie są UTF-8, oraz katalog,
którego nie da się odczytać. Polecenie odczytuje tylko metadane i nie otwiera
żadnego portu.
`--identity-json` przyjmuje obiekt tożsamości USB projektu (`usbVid`,
`usbPid`, `usbManufacturer`, `usbProduct`, `usbSerialNumber`, `usbInterface`,
`usbLocation`, `byIdHint`) i dla każdego portu podaje wynik dopasowania.
Wynik `--json` zawiera `command: "serial.list"`, `platform` i tablicę
`ports`. Każdy port ma pola `port`, `platform`, `aliases`, znane pola USB
(`vid`, `pid`, `serialNumber`, `manufacturer`, `product`, `interface`,
`location`, `hwid`, `description`, `platformIdentity`), `identityStatus`
(`verified`, `mismatch`, `missing-metadata` lub `not-configured`),
`identityScore`, `identityReason` i `verifiedForProject`.

`jh serial list --identity-json <json> --verified` wybiera pasujące porty
i sortuje je według malejącej punktacji. Przy remisie decyduje nazwa po
`casefold()`. Polecenie `jh serial check --port <port> --require-available
--identity-json <json>` sprawdza zapisany port lub alias. W Linuksie
`--require-available` przyjmuje urządzenia TTY, końcówki podrzędne
pseudoterminali i dowiązania do nich. Sama nazwa z listy `aliases` wskazuje
dowiązanie w `/dev/serial/by-id`, także gdy port otwiera monitor lub BOOTSEL.
Wynik JSON podaje rozwiązaną nazwę portu, decyzję i rekord USB, jeśli
sprawdzenie go wymagało.
Przy odmowie polecenie zwraca kod 1.

`jh monitor` to trwały monitor portu szeregowego uruchamiany przez akcje
`monitor` skryptu `jh-vscode`. Wypisuje linie wysyłane przez port aż do
Ctrl+C. Po odłączeniu urządzenia lub wgraniu firmware czeka na urządzenie
i łączy się ponownie. Nie zapisuje wyniku JSON. Portem preferowanym jest
`--port`; bez tej opcji `uploadPort` z `.vscode/jaszczurhal.local.json`
katalogu `--project`, a w dalszej kolejności pierwszy ustawiony klucz
spośród `jaszczurhal.uploadPort`, `persistentSerialMonitor.port` i
`serial.port` w jego `.vscode/settings.json`.

- Bez `--follow-identity` monitor otwiera port preferowany, gdy ten istnieje,
  a w przeciwnym razie na niego czeka. Bez portu preferowanego otwiera
  pierwszy wypisany port klasy `--mode`: `pico` (urządzenia USB Raspberry Pi
  inne niż sonda debugowa, wartość domyślna), `probe` (Raspberry Pi Debug
  Probe), `esp` (USB Espressif) lub `any`.
- Z `--follow-identity` i tożsamością z `--identity-json` lub
  `--identity-token` monitor otwiera port preferowany tylko wtedy, gdy pasuje
  on do tej tożsamości. W przeciwnym razie otwiera jedyny pasujący port i
  czeka, dopóki nie pasuje żaden port albo pasuje kilka.

Przy `--lock-policy wait`, czyli domyślnie, monitor zgłasza zajęty port
razem z procesami, które go trzymają, i co sekundę próbuje ponownie.
`replace-own`, zapisywane też jako `replace-any`, zastępuje wyłącznie monitor
JaszczurHAL tego samego projektu i portu, zweryfikowany przez jego znacznik
właściciela. Prosi ten monitor o zwolnienie portu, a jeśli po 2 s nadal
działa ten sam proces, kończy go. Inni właściciele portu nigdy nie są
zatrzymywani. W Linuksie właścicieli wskazują `fuser` i `lsof`; w Windows
znany jest tylko PID ze zweryfikowanego znacznika.

Gdy port jest otwarty, monitor utrzymuje znacznik właściciela z PID
i identyfikatorem uruchomienia procesu w katalogu `jaszczurhal-monitor`
katalogu tymczasowego.
`jh-vscode upload` korzysta z tego znacznika, aby poprosić monitor
o zwolnienie portu. W Linuksie ten sam skutek ma SIGUSR1. Monitor łączy się
ponownie, gdy proces wgrywania usunie `.vscode/.jh-upload-in-progress`.
Jeśli proces zakończy się nieoczekiwanie, monitor lub następny proces
wgrywania usunie nieaktualny znacznik po sprawdzeniu PID i identyfikatora
uruchomienia procesu. Starsze znaczniki zawierają tylko PID.

Monitor blokuje port na wyłączność, ustawia DTR, zeruje RTS, a w Linuksie
także HUPCL, aby zamknięcie portu nie resetowało płytki. Czeka 0,2 s
i odrzuca zaległe dane wejściowe. Tak jak `serial.readline()` kończy linię
po odebraniu LF albo gdy przez 0,5 s nie nadejdzie żaden bajt, a także po
1 MiB. CRLF i CR wewnątrz linii dzielą ją tak jak LF, niepoprawny UTF-8
zastępuje U+FFFD, a puste linie są pomijane. W konsoli
Windows tekst jest zapisywany jako UTF-16, niezależnie od strony kodowej
konsoli.

Ctrl+C wypisuje `Done.` i kończy monitor kodem 0, podobnie jak zastąpienie
przez inny monitor JaszczurHAL. Nieprawidłowe argumenty dają kod 2,
a pozostałe błędy niezerowy kod i komunikat na stderr. SIGTERM i SIGHUP
kończą proces bez usuwania jego znacznika. Następny monitor lub upload usuwa
znacznik po sprawdzeniu, że proces się zakończył.

## Weryfikatory stanowisk sprzętowych

`jh fixture verify <fixture> --port <port>` sprawdza, co firmware stanowiska
z `tests/hardware` zgłasza przez port szeregowy. Bez nazwy albo z nieznaną
nazwą kończy się kodem 2 i wypisuje znane stanowiska. Każde stanowisko
przyjmuje tylko opcje, których używa: `--target`, `--board` i `--runtime`
podają target, płytkę i runtime firmware, `--records` liczbę rekordów, które
firmware wysyła z każdego rdzenia, `--require-bus` traktuje pominięte
sprawdzenie wspólnej magistrali `stm32_fdcan_canhat` jako błąd, a
`--timeout-ms` zmienia czas oczekiwania na raport, domyślnie zależny od
stanowiska, najwyżej 2147483647 ms.

Stanowiska echa `rp_freertos_smp` i `rp_usb_cdc_echo` wysyłają `--size`
bajtów i przez pierwsze `--pause-ms` nic nie odbierają. Z `--identity`
`rp_usb_cdc_echo` resetuje płytkę i porównuje jej numer seryjny z numerem,
który dla portu pokazuje `jh serial list`. `--dtr-stuck-ms` ustala, jak długo
to stanowisko trzyma port zamknięty z DTR w górze; Windows tego nie potrafi
i wymaga `0`, co pomija sprawdzenie. `stm32_uart` porównuje numer seryjny
z `--serial`, z `--skip-reset` pomija resety płytki i w trakcie sprawdzeń
zmienia prędkość oraz format ramki otwartego portu.

Port jest blokowany na wyłączność. DTR i RTS idą w górę, jak oczekują
stanowiska RP i STM32, a dla ESP32-S3 zostają w stanie niskim, bo inaczej
port USB Serial/JTAG zresetowałby układ. `esp32s3_network` resetuje w ten
sposób płytkę, bo jej firmware wykonuje zestaw raz po starcie. Na port
ESP32-S3, którego jeszcze nie ma, na przykład zaraz po wgraniu, polecenie
czeka w ramach timeoutu, a port, który zawiedzie w trakcie przebiegu, otwiera
ponownie. Tylko `esp32s3_network` kończy się wtedy kodem 3, bo zabrakłoby
sprawdzeń, które płytka zgłosiła w tym czasie. Gdy stanowisko zresetuje
płytkę, port otwiera się ponownie pod tą samą nazwą, kiedy urządzenie wróci.

Stanowiska ESP32-S3 i STM32 raportują same: polecenie czyta ich linie, aż
raport przejdzie albo minie timeout. Stanowiska STM32 najpierw odrzucają to,
co ST-LINK trzyma jeszcze z obrazu sprzed wgrania, aż przez pół sekundy nie
przyjdą żadne dane. Linia 4096 bajtów bez znaku nowej linii nie jest raportem
i zostaje pominięta.

Stanowisko, które sprawdza piny zgłaszane przez firmware albo deskryptory
swojego targetu i płytki, wymaga `--root` i `--assembly`. Przed otwarciem
portu polecenie rozwiązuje `tests/hardware/<fixture>/device_tree.json`
z checkoutu `--root` dla tego montażu, tak jak `jh hardware resolve`, i bierze
z niego numery pinów HAL, identyfikatory targetu i płytki oraz porównywane
wartości deskryptorów. Nieznany montaż, drzewo urządzeń bez któregoś z pinów
albo deskryptor bez którejś z wartości kończy się kodem 2.

`esp32s3_phase1` przyjmuje też `--report <path>` zamiast `--port` i sprawdza
pierwszy raport zapisanego logu monitora; log bez raportu albo log, którego
nie da się odczytać, kończy się kodem 3.

`lora_sx1262_pair` i `lora_sx1262_commands` sprawdzają dwa urządzenia naraz
i zamiast `--port` przyjmują `--initiator-port` oraz `--responder-port`.
Polecenie czyta oba porty przez `--duration-ms`, na bieżąco pokazuje ich linie
na stderr, a potem porównuje to, co zgłosiły urządzenia. `--minimum` ustala,
ile pełnych wymian potrzeba do zaliczenia. Zapisane logi obu urządzeń można
sprawdzić przez `--initiator-log` i `--responder-log`. Gdy żadne z urządzeń
nie zgłosi niczego, co stanowisko rozpoznaje, polecenie kończy się kodem 3.
Linie kończą się znakami LF, CRLF albo CR. Linia mająca co najmniej 4096
bajtów, z portu albo z logu, także kończy polecenie kodem 3 (`HAL_EOVERFLOW`).
Rekord z liczbą, której firmware nie może wypisać, na przykład identyfikatorem
ponad 32 bity, jest uszkodzony i oznacza niezaliczenie.

`bluetooth_gamepad` prowadzi osobę przy stanowisku przez kolejne kroki
komunikatami na stderr. Oczekiwany deskryptor HID czyta
z `tests/fixtures/bluetooth_gamepad` w checkoucie `--root` i nie przyjmuje
`--assembly`. Zaliczony przebieg zapisuje zgłoszone wartości do pliku JSON
podanego w `--output`. Ścieżka, której nie da się zapisać, kończy polecenie
kodem 3 jeszcze przed próbą, a gdy zapis nie uda się po niej, raport trafia na
stderr. `--resume-stability` powtarza tylko ostatni krok, 30-minutowe
połączenie.

`bluetooth_stream` i `bluetooth_stream_commands` nie przyjmują portu: host
jest urządzeniem centralnym BLE płytki, na Linuksie przez BlueZ. `--address`
wskazuje urządzenie, a `--name` jego alias. `--root` i `--assembly` podają
target i płytkę, które firmware ma zgłosić, a `--runtime` jego runtime;
`bluetooth_stream_commands` czyta montaże z `examples/26_ble_stream`.
`--reconnects` ustawia liczbę ponownych połączeń, co najmniej 50 dla
`bluetooth_stream`. Jego obciążenie ustawiają `--burst`, `--stream-seconds`,
`--stream-rate`, `--saturation-frames` i `--saturation-hold-ms`; czas
i szybkość strumienia przyjmują do trzech miejsc po przecinku, np.
`--stream-rate 12.5`. Po wyszukaniu przez `--name` weryfikator łączy się
ponownie z tym samym urządzeniem. Przy każdym połączeniu przez BlueZ jeden
limit `--timeout-ms` obejmuje wyszukiwanie, ponowienia i włączenie powiadomień.
Każde rozłączenie ma osobny limit. Po przekroczeniu czasu weryfikator zleca
zamknięcie połączenia bez czekania na kolejną odpowiedź. Test `bluetooth_stream`
trwa około ośmiu minut i pokazuje postęp na stderr. Brak dostępu do BlueZ
kończy polecenie kodem 3.

`rp_ota` i `esp32s3_ota` aktualizują płytkę przez WiFi i jednocześnie pytają
ją o stan przez port szeregowy. Wykrywają urządzenie i wgrywają obrazy tak jak
`jh ota discover` i `jh ota upload`, przez port UDP i TCP 8266 albo
`--ota-port`, a hasło OTA czytają z ignorowanego przez Git nagłówka stanowiska
w checkoucie `--root`. `--timeout-ms` ogranicza oczekiwanie na każdy stan
płytki, a nie cały przebieg. Gdy komputer nie może szukać płytki, na przykład
dlatego, że ten port jest zajęty, polecenie kończy się kodem 3.

`rp_ota` wymaga `--assembly` i `--runtime`. Build tego montażu bierze
z `.build/hardware/rp_ota` w checkoucie albo z `--artifact-dir` i obok niego
zapisuje obrazy, które pakuje i podpisuje. Zmienna środowiskowa
`JH_OTA_TEST_PASSWORD` albo zmienna podana w `--password-env` nadpisuje hasło.
`--host` wskazuje urządzenie, gdy broadcast do niego nie dociera albo znajduje
dwa. `--expected-gspi-hz` i `--expected-gspi-program` zmieniają oczekiwany
zegar układu bezprzewodowego, `--status-only` kończy po pierwszym stanie i nie
wymaga hasła ani buildu, a `--coexistence` sprawdza też firmware, które
w trakcie aktualizacji utrzymuje działające BLE, WiFi i MQTT.

`esp32s3_ota` czyta dwa buildy ESP-IDF, `--image-a` i `--image-b` albo
`.build/esp-idf/image-a` i `image-b` stanowiska, i porównuje każdą aplikację
z jej `jh_esp_idf_artifacts.json`. Oprócz aktualizacji wysyła błędne uploady,
które płytka musi odrzucić.

`esp32s3_network` jest drugą stroną testów sieciowych płytki. Polecenie
obsługuje porty ogłoszone przez firmware na adresie, dla którego firmware
zbudowano, sprawdza serwery płytki i pokazuje każdą linię portu szeregowego na
stderr. `--soak-seconds` podtrzymuje ruch przez podany czas po zestawie, ponad
czas z `--timeout-ms`. Port zajęty na komputerze daje kod 3. Testy TLS
z zestawu usług wymagają certyfikatów z `jh fixture prepare`.

`jh fixture prepare esp32s3_network --root <path> --host <IPv4>` tworzy je dla
adresu komputera: certyfikat serwera i jego klucz w katalogu `.tls/`
stanowiska oraz certyfikaty CA dla firmware w `net_test_tls.h`. Git ignoruje
te pliki. Są ważne od poprzedniego dnia przez `--valid-days`, domyślnie 30.
Klucz może odczytać tylko jego właściciel; na Windows plik dostaje
uprawnienia katalogu. Po tym poleceniu zbuduj firmware od nowa, bo płytka ufa
tylko nowemu CA.

Wynik tekstowy i wynik `--json` (`command: "fixture.verify"`) podają `result`
(`pass` albo `fail`), `message` nieudanego sprawdzenia i zgłoszone wartości
`values`. Lista tekstów, na przykład sprawdzenia `stm32_fdcan_canhat`, jest
tablicą JSON, a w wyniku tekstowym zajmuje po linii na element; lista liczb
mieści się tam w jednej linii. Kod 0 oznacza oczekiwany raport, 1 inny raport,
2 błędne argumenty, a 3 port, którego nie da się otworzyć albo użyć. Raport,
który nie przyjdzie w terminie, także kończy się kodem 3 (`HAL_ETIMEOUT`),
podobnie jak odpowiedź na polecenie dłuższa niż 4096 bajtów bez znaku nowej
linii (`HAL_EOVERFLOW`).

## BOOTSEL i UF2

`jh bootsel list --json` wylicza zamontowane i niezamontowane woluminy RP
w trybie BOOTSEL. Tablica `bootsel` zawiera ścieżki kandydatów. Każdy wpis
`bootselRecords` podaje dostępne pola urządzenia, punkt montowania, GUID,
etykietę i system plików. `--bootsel-volume <id>` przyjmuje punkt montowania,
ścieżkę urządzenia blokowego w Linuksie lub GUID woluminu w Windows.

`jh bootsel validate --file firmware.uf2` sprawdza sygnatury bloków, rozmiary
danych i pełną numerację każdej rodziny. Transfer jednej rodziny RP2350 musi
się zakończyć przed rozpoczęciem kolejnej rodziny RP2350. Plik uniwersalny
może przeplatać bloki RP2040 i RP2350, bo każdy układ czyta własną sekwencję.
Jedynym obsługiwanym blokiem RP2-ignore jest blok obejścia RP2350-E10
z picotool. Może wystąpić raz przed danymi RP2350, z osobną numeracją 0 z 2.
Wliczenie go do numeracji obrazu może zostawić płytkę w BOOTSEL po kopiowaniu.
Walidator wymaga danych dla głównej pamięci flash. Przy ich zliczaniu pomija
`NOT_MAIN_FLASH`, `FILE_CONTAINER` i blok E10.
Domyślny limit wejścia to 128 MiB. Przy walidacji
i wgrywaniu większych plików można przekazać `--max-bytes`.

`jh bootsel upload --file firmware.uf2` zapisuje sprawdzone bajty na jednym
woluminie pod nazwą samego pliku i opróżnia bufory pliku przed zgłoszeniem
sukcesu. Przed zamontowaniem lub zapisem sprawdza, czy obraz zawiera
programowalną stronę 256 B z identyfikatorem rodziny wybranego układu.
W RP2350 o przyjęciu dodatkowych identyfikatorów rodzin decyduje też tablica
partycji bootloadera. Z opcją `--port <port>` narzędzie zapamiętuje obecne
woluminy, żąda BOOTSEL przez port przy 1200 bps i czeka do ośmiu sekund na
nowy wolumin. Jawny wybór `--bootsel-volume` obejmuje także wolumin obecny
przed resetem.
`--timeout-ms` określa czas oczekiwania: z portem musi być dodatni, a bez
portu domyślne zero oznacza jednorazowe sprawdzenie woluminów.

Opcja `--identity-json` razem z portem włącza weryfikację tożsamości
urządzenia tuż przed resetem. Nazwę pliku `jh` sprawdza jeszcze przed
otwarciem portu, więc nazwa, której wolumin FAT nie przyjmie, nie zostawia
płytki w trybie BOOTSEL. Taka nazwa zawiera znak sterujący lub jeden ze znaków
`" * / : < > ? \ |`, kończy się spacją lub kropką, nie jest w UTF-8 albo,
w Windows, jest zarezerwowaną nazwą urządzenia, np. `NUL.uf2`. Odmowa wyboru celu daje kod 4, a błąd transferu lub
nieprawidłowa nazwa kod 6. W Linuksie, jeśli wolumin można wskazać wyłącznie
przez katalog automontera, przed zapisem `jh` sprawdza katalog główny FAT
i plik ROM-u `INFO_UF2.TXT`. Gdy płytka wymaga zamontowania, `jh` wywołuje
`udisksctl` bez pytania o hasło. Jeśli sesja nie ma uprawnień, zamontuj
płytkę i ponów wgrywanie. Przy util-linux starszym niż 2.37 `jh` odczytuje
punkty montowania ze starszej kolumny `MOUNTPOINT` programu `lsblk`.

## Artefakty firmware RP

`jh artifact` przygotowuje pliki wynikowe na hoście. CMake wywołuje te
polecenia po zlinkowaniu aplikacji RP i bootloadera.

```sh
scripts/jh artifact package-ota --file firmware.bin --output firmware.ota \
  --target rp2040 --program-offset "$PROGRAM_OFFSET" --generation 1 \
  --image-version 1.0.0
scripts/jh artifact check-uf2-range --file application.uf2 \
  --start "$FLASH_START" --end "$FLASH_END"
scripts/jh artifact merge-uf2 --boot bootloader.uf2 \
  --application application.uf2 --output firmware.uf2
```

`package-ota` przyjmuje BIN aplikacji do 32 MiB dla `rp2040`, `rp2350-arm`
lub `rp2350-riscv`. Podaj przesunięcie programu z buildu w bajtach od początku
flash. Polecenie zapisuje niepodpisany kontener OTA, który `jh ota upload`
podpisuje przed wysłaniem.

`check-uf2-range` i `merge-uf2` dopuszczają najwyżej jeden blok RP2350-E10
w każdym pliku wejściowym UF2. Limit rozmiaru pliku wynosi 128 MiB.
`check-uf2-range` wymaga pierwszej strony programu pod adresem `--start`.
Wszystkie strony, w tym E10, muszą mieścić się w tym obszarze do adresu
`--end` wyłącznie.

`merge-uf2` łączy obrazy według adresów, odrzuca sprzeczne strony i dane
programu z różnych rodzin UF2. Jeśli oba pliki zawierają po jednym bloku E10,
zachowuje tylko blok z bootloadera. Umieszcza E10 w pierwszym sektorze
programu, zachowuje dane programu pod tym samym adresem i pomija tam
wypełnienie.

W RP2350 A2 ROM kasuje sektor wskazany przez E10. Obecne kompilacje kierują
E10 na początek obrazu, aby chronić EEPROM/KV. Przed wgraniem na A2 przebuduj
starsze obrazy, jeśli wskazują domyślny adres picotool na końcu flash.
`bootsel upload` kopiuje dostarczony plik bez zmian. Układ flash opisuje
[proces OTA](../../doc/pl/OTAWorkflow.md).

## Konfiguracja sprzętu

`jh hardware` czyta projektowy `device_tree.json`, korzystając ze wspólnych
rejestrów płytek, zegarów, funkcji i typów. Każde polecenie przyjmuje
`--root HAL_ROOT` i `--config-dir PROJECT`; ścieżki są względne wobec katalogu
wywołania.

```sh
scripts/jh hardware list --root . --config-dir examples/01_core_runtime
scripts/jh hardware resolve --root . --config-dir PROJECT \
  --assembly ASSEMBLY --output-dir .build/project/generated
scripts/jh hardware finalize --root . --config-dir PROJECT \
  --hardware .build/project/generated/jh_hardware_resolved.json \
  --hardware-header .build/project/generated/jh_hardware.h \
  --output-dir .build/project/generated
```

`list` zwraca posortowane nazwy montaży, płytki i targety. `select` stosuje
`--target` i `--assembly` bez rozwiązywania bindings. `resolve` zapisuje
wczesny nagłówek i model ze skrótami wejść oraz końcową nową linią w pliku JSON.
`resolve --json` może zwrócić
model i nagłówek bez plików; `--include-board` dodaje wybraną płytkę,
definicje, komponenty i numery pinów. `finalize` sprawdza model, nagłówek
i skróty wejść, następnie odczytuje program z `--variant` i powtarzalnym
`--define NAME[=VALUE]`. Zapisuje późny nagłówek płytki, dane CMake buildu
i pakietu, końcowy JSON, sygnaturę linkowania i depfile. `--compiler CC`
z powtarzalnym `--compiler-flag=FLAG` dodaje ABI kompilatora i układ struktur.
`identity` przyjmuje ten sam wybór i opcje programu, zwracając oba skróty
bez pozostawiania wyników.

Wyniki muszą leżeć pod `.build` albo jawnym `--output-root`. Nieudana generacja
usuwa swoje nieaktualne wyniki. Diagnostyka zachowuje kody `JH-HW-*`, ścieżki,
wskaźniki JSON i powiązane miejsca; `--json` udostępnia te pola. Buildy CMake
korzystają z `cmake/jh_hardware_config.cmake`, w tym
`jh_resolve_hardware_header()` dla wczesnego nagłówka w buildzie hostowym mocka.
[Specyfikacja device tree](../../doc/pl/device_tree_format.md) opisuje wybór,
generowane interfejsy i wejścia tożsamości.

## Wgrywanie na STM32G474

`jh firmware upload` wgrywa istniejący plik ELF do STM32G474 przez SWD.
Poniższe polecenie wybiera konfigurację Nucleo-G474RE i programator ST-LINK.

```sh
scripts/jh firmware upload --file path/to/firmware.elf \
  --interface interface/stlink.cfg --target-config target/stm32g4x.cfg \
  --serial PROBE_SERIAL --json
```

Domyślnie `jh` szuka `openocd` w PATH. Opcja `--tool` wskazuje inny plik
wykonywalny, a `--serial` wybiera konkretny programator. Bez `--serial`
programator wybiera OpenOCD. Domyślne `--timeout-ms 0` czeka na zakończenie
OpenOCD. Polecenie przygotowuje prywatną kopię pliku ELF, weryfikuje zapisane
dane i po powodzeniu restartuje układ. Z opcją `--json` OpenOCD zapisuje log
na stderr, a wynik polecenia trafia na stdout.

## Zapis danych w pamięci flash RP

`jh firmware write` wgrywa surowy plik danych do flash układu RP w trybie
BOOTSEL. Wybierz build bez OTA. Mapa linkera wyznacza koniec firmware i obszar
programu w pamięci flash. Każdy sektor kasowany przez picotool musi zmieścić
się w tym obszarze, za firmware i przed zarezerwowanym końcem flash.
`--dry-run` wypisuje planowane polecenia picotool bez dostępu do USB.

```sh
scripts/jh firmware write --root . --project path/to/project \
  --assembly name --serial DEVICE_SERIAL --dry-run --json
```

Bez `--assembly` polecenie sprawdza lokalne ustawienia projektu VS Code,
a następnie manifest projektu. Jeśli pasują zarówno Release, jak i Debug,
wskaż przez `--build-dir` ukończony build używany na urządzeniu.
W zarządzanym środowisku Windows przeszukuje drzewo CMake projektu pod
skonfigurowanym `buildRoot`.

Plik `jh_flash_data.json` w katalogu wybranego buildu definiuje poniższe
ustawienia. Wartości liczbowe przyjmują całkowite liczby dziesiętne oraz
ciągi z liczbami dziesiętnymi lub w zapisie `0x`.

| Klucz | Znaczenie |
| --- | --- |
| `file` | Domyślny plik danych względem projektu. `--file` lub argument pozycyjny wskazuje plik względem bieżącego katalogu. |
| `address` | Domyślny adres docelowy we flash. Opcja `--address` zmienia ten adres. |
| `addressEnv` | Opcjonalna nazwa zmiennej środowiskowej, której niepusta wartość zastępuje `address`. Opcja `--address` ma pierwszeństwo. |
| `flashSize` | Limit pojemności flash w bajtach. Opcja `--flash-size` zmienia limit w granicach fizycznej pojemności z mapy linkera. |
| `reservedTailSize` | Minimalna rezerwa na końcu wybranej pojemności flash w bajtach. Opcja `--reserved-tail-size` może ją zwiększyć. |
| `rebootEnv` | Opcjonalna nazwa zmiennej środowiskowej. Wartości `0`, `false`, `no` i `off` wyłączają restart niezależnie od wielkości liter i białych znaków na końcach. Opcje `--reboot` i `--no-reboot` mają pierwszeństwo. Domyślnie układ restartuje się po weryfikacji. |

`--tool` wskazuje program po ścieżce lub nazwie w `PATH`. `--host-environment`
wskazuje plik z programem w polu `tools.picotool`. Każda podana opcja musi
wskazać działający program, a `--tool` ma pierwszeństwo. Gdy pominięto obie
opcje, `jh` wyszukuje picotool automatycznie.
W wyniku `--json` pole `deviceState` przyjmuje `unchanged` przed operacją na
układzie, `bootsel` po udanym zapisie także wtedy, gdy weryfikacja się nie
powiedzie, `running` po udanym restarcie i `unknown` po rozpoczętym zapisie
lub restarcie zakończonym błędem.

## Kopia całego flash

`jh firmware read` zapisuje cały flash możliwy do ponownego zaprogramowania
jako surowy plik binarny: bootloader, aplikację, sloty OTA, partycje,
EEPROM/KV, systemy plików i nieużywane bajty. Wskaż gotowy build i urządzenie:

```sh
jh firmware read --project path/to/project --assembly assembly-name \
  --serial DEVICE_OR_PROBE_SERIAL --output backup.bin --json > backup.json
```

RP2040/RP2350 korzysta z picotool i numeru seryjnego USB urządzenia.
STM32G474 używa OpenOCD oraz numeru seryjnego sondy. ESP32-S3 uruchamia
esptool przez Pythona wybranego buildu ESP-IDF; zamiast `--serial` podaj
`--port PORT`. Na Linuksie wybieraj trwałą ścieżkę `/dev/serial/by-id/`.
Komenda nigdy nie wybiera pierwszego podłączonego urządzenia.

Automatyczne wyszukiwanie sprawdza `project/.build`. Podaj `--build-dir`,
gdy build leży gdzie indziej albo pasuje ich kilka, oraz `--variant` dla
nazwanego wariantu. Build natywny musi odpowiadać projektowi i montażowi;
build ESP sprawdza też zapisane sumy źródeł projektu. Podczas odczytu nie
przebudowuj projektu i nie zmieniaj wybranego urządzenia. `--tool` przyjmuje
ścieżkę względną wobec katalogu wywołania, ścieżkę bezwzględną albo nazwę
programu z `PATH`. Dla ESP podaj interpreter z wirtualnego środowiska
ESP-IDF. Polecenie zachowuje dowiązania symboliczne w jego ścieżce.
Bez `--tool` korzysta z cache buildu i szuka samej nazwy programu tylko
w bezwzględnych katalogach `PATH`.

Fizyczny zakres pochodzi z wybranego buildu. Build RP zapisuje w
`firmware.map` symbole `__jh_flash_device_start` i `__jh_flash_device_size`,
obejmujące także rezerwacje poza regionem aplikacji. Starszy firmware RP
trzeba przebudować. STM łączy przyległe regiony flash, w tym EEPROM i
LittleFS. ESP korzysta z jawnej pojemności flash buildu i sprawdza jego
tabelę partycji. OpenOCD i esptool odczytują cały wykryty flash; rozmiar
niezgodny z buildem zatrzymuje publikację. Komenda nie korzysta ze
zgadywania pojemności flash przez picotool na podstawie zawartości.

`--address NUMBER --size NUMBER` wybiera fragment tego fizycznego zakresu.
Obie liczby przyjmują zapis dziesiętny lub `0x`. Limit zrzutu wynosi 64 MiB,
a pliku metadanych 16 MiB. Po 512 katalogach lub ośmiu poziomach wyszukiwanie
wymaga `--build-dir`. Build ESP innego montażu zostaje pominięty przed
odczytem jego wariantu i artefaktów.

Automatyczny timeout wynosi co najmniej 120000 ms. ESP otrzymuje 60000 ms
plus czas przesłania 20 bitów na każdy żądany bajt przy wybranej prędkości,
z uwzględnieniem ramki UART i sekwencji escape. `--baud NUMBER` wybiera
prędkość ESP (domyślnie 115200); natywne USB korzysta z tego samego
konserwatywnego budżetu. `--timeout-ms NUMBER` zastępuje automatyczny limit,
a `--timeout-ms 0` czeka bez końca. Ctrl+C przerywa odczyt. Wyjście narzędzi
trafia na stderr.

Przed uruchomieniem czytnika komenda otwiera plik tymczasowy w katalogu
docelowym i tworzy brakujące katalogi. Sprawdza dokładną długość zrzutu
przed atomową publikacją. Błąd odczytu zachowuje poprzedni plik. Jeżeli
publikacja zawiedzie po pełnym odczycie, zrzut pozostaje pod katalogiem
wybranego buildu; komunikat podaje ścieżkę wyjścia i zachowanego pliku.
Skopiuj go przed czyszczeniem buildu. Pliki stagingu mają tryb 0600 na POSIX,
a na Windows dostęp otrzymuje bieżący użytkownik.

Urządzenie musi być dostępne dla wybranego programu. `--reset` pozwala
picotool wejść do BOOTSEL przez jego interfejs resetu, STM zresetować MCU
przed zatrzymaniem, a ESP wejść do loadera ROM i wrócić do aplikacji po
odczycie. Aplikacje RP obsługujące tylko sygnał CDC 1200 bps wymagają
wcześniejszego przejścia do BOOTSEL przez ten interfejs lub przycisk płytki.
Bez `--reset` RP i ESP muszą już być w stanie bootloadera pozwalającym
na odczyt. STM na chwilę zatrzymuje MCU, po czym go wznawia. Pole JSON
`deviceState` podaje `bootsel`, `bootloader`, `running`, `unchanged` albo
`unknown` po błędzie lub przerwaniu narzędzia. Nie potwierdza działania
aplikacji. Udany odczyt RP pozostawia urządzenie w BOOTSEL.

Zachowaj JSON razem z plikiem binarnym. Zawiera `address`, `size`, `sha256`,
`flashAddress`, `flashSize`, `completeFlash`, `format: "bin"`, `restoreTool`
oraz `restoreAddress`. Tylko `completeFlash: true` oznacza kopię całego
flash. Przed odtworzeniem sprawdź długość i SHA-256. Użyj wskazanego
narzędzia, zapisanego adresu i jawnego wyboru urządzenia:

| Target | Odtworzenie |
| --- | --- |
| RP | `picotool load backup.bin -t bin -o ADDRESS --ignore-partitions --verify --ser SERIAL`, potem `picotool reboot --ser SERIAL` |
| STM | OpenOCD z tymi samymi plikami interface/target i `adapter serial SERIAL`; `init; reset halt; flash write_image erase backup.bin ADDRESS bin; verify_image backup.bin ADDRESS bin; reset run; shutdown` |
| ESP | Python ESP-IDF `-m esptool --chip esp32s3 --port PORT --after hard-reset write-flash --flash-mode keep --flash-freq keep --flash-size keep ADDRESS backup.bin` |

Odtworzenie zapisuje flash; samo `firmware read` tylko go odczytuje.
Plik nie obejmuje RAM/PSRAM, ROM, OTP/eFuse ani option bytes. Zachowuje
zawartość flash do odtworzenia przy tej samej konfiguracji urządzenia;
nie kopiuje tożsamości sprzętu, kluczy szyfrowania ani ustawień ochrony.
Ochrona odczytu może uniemożliwić wykonanie kopii, a zaszyfrowany flash
może działać tylko na pierwotnym urządzeniu. Komenda nie odblokowuje,
nie kasuje i nie omija ochrony.

Weryfikacja sprzętowa jest osobną, jawną procedurą: wybierz urządzenie,
odczytaj cały flash, porównaj drugi niezależny odczyt i znany wgrany obraz
pod właściwym offsetem, a potem przywróć działanie aplikacji. Testy hostowe
używają małych syntetycznych buildów i zastępczych programów odczytu.
Domyślne CTest i bramka nie sięgają po urządzenia ani artefakty prób sprzętowych.

## Konfiguracja projektu

`jh config inspect` odczytuje `hal_project_config.h` projektu.
`--header <ścieżka>` wskazuje nagłówek. Brakujący
plik daje pustą konfigurację. Każde `--define NAZWA[=WARTOŚĆ]` definiuje makro
przed nagłówkiem, po kolei, tak jak `-D`. `--preinclude <ścieżka>` najpierw
czyta inny nagłówek, tak jak kompilacja z device tree czyta wygenerowany
`jh_hardware.h`. Czytnik obsługuje makra obiektowe
i funkcyjne w `#define`, `#undef`, dyrektywy z rodziny `#if` z `defined`
i wyrażeniami całkowitymi, `#include` w cudzysłowie względem pliku, który go
zawiera, `#pragma once` i `#error`; `#warning` i `#line` pomija.
Test `jh_config` sprawdza czytnik w jednym procesie, a
`jh_config_preprocessor` porównuje go z preprocesorem kompilatora GCC albo
Clang, także na każdym `hal_project_config.h` checkoutu poza `tests/hardware`.

Bez `--json` polecenie wypisuje zdefiniowane makra jako wiersze `#define`
w kolejności definicji, a `#error` zgłasza na stderr. Wynik `--json`
(`command: "config.inspect"`) zawiera `header`, `preinclude`, przeczytane pliki
(`files`), targety z `JH_PROJECT_TARGETS` (`targets`), warianty
z `JH_PROJECT_VARIANTS` (`variants`) z definicjami w postaci `-D`, makra
w kolejności definicji (`macros`), funkcje zdefiniowane w samym nagłówku
(`features`), zależności, czyli nieznane identyfikatory rozstrzygające o danej
nazwie (`dependencies`), dyrektywy `#define` i `#undef` przeczytanych plików
z każdej gałęzi (`directives`: `file`, `line`, `directive`, `name` i `text` po
nazwie) oraz `error` z treścią i miejscem `#error` albo `null`. Każde makro ma
`name`, `body`, `source`, `functionLike`, `parameters`, `unresolved` (nazwy
użyte w wartości, których konfiguracja nie definiuje) i `integerState`: `value`
razem z `integer`, `none`, gdy kompilacja nie ma dla niego liczby,
`outOfRange` albo `error` z `integerError` (`status`, `message`), gdy obliczenie
wartości się nie udaje, np. przy błędnym literale albo wartości ponad limit
opisany niżej; błąd dotyczy tylko tego makra. Nagłówek zatrzymany na `#error`
nadal daje wynik i kod 0.

`jh config directives --file <ścieżka>` wypisuje w tej samej postaci dyrektywy
`#define` i `#undef` jednego pliku bez obliczania go, więc także dla nagłówka,
którego czytnik nie przyjmuje; brakujący plik daje pustą listę.

`jh config cmake --root <HAL> --target <id> --output <plik>` zapisuje
konfigurację jednej kompilacji dla CMake. `--config-dir <katalog>` wybiera
jej `hal_project_config.h`; bez tej opcji polecenie konfiguruje bibliotekę
na podstawie targetu i definicji. Jawnie pusty `--config-dir` jest błędem
argumentu (exit 2), zarówno w `config build`, jak i `config cmake`.
`--variant <id>` wybiera zadeklarowany
wariant, powtarzane `--define NAZWA[=WARTOŚĆ]` przekazuje dodatkowe definicje,
a `--hardware-header <plik>` najpierw czyta wygenerowany nagłówek sprzętu.
Polecenie sprawdza target, wariant i żądane funkcje przed zapisaniem pliku;
identyczny plik pozostaje nietknięty. Zapis jest atomowy przez katalog
wyjściowy: zwykły plik albo jego brak jest przyjmowany, dowiązanie
symboliczne w miejscu wyjścia odrzucane z kodem wyjścia 3 (dawne polecenie
w Pythonie pisało przez takie dowiązanie). Funkcja usunięta przez nagłówek
projektu pozostaje wyłączona także wtedy, gdy żądał jej wariant.

CMake wywołuje to polecenie bezpośrednio. Skrypty wejściowe przygotowują `jh`
przed configure, a configure tylko sprawdza zgodność programu ze źródłami.
Brakujący albo nieaktualny program daje komunikat z poleceniem przygotowania;
configure go nie buduje. Wygenerowany plik zapisuje wszystkie przeczytane
nagłówki, więc zmiana dołączonego nagłówka wywołuje reconfigure.

`jh config build` przyjmuje ten sam wybór projektu i zwraca jego model przez
`--json`, bez zapisu pliku CMake i rozwiązywania żądań funkcji. Wynik zawiera
`config` (model `config.inspect`), `variant`, `definitions`,
`definitionSources`, `requestedFeatures` i `featureRequests` (symbol,
opcjonalna wartość i źródło każdego żądania). Dane platformy możesz podać
przez `--selector` i powtarzane `--required-feature`. W przeciwnym razie
`jh` odczytuje je z `--root`.
Dyrektywa `#error` odrzuca kompilację i ustawia `configurationRejected`
w błędzie JSON. Inne błędy pozostawiają tę flagę wyłączoną. Diagnostyka
używa zwykłego prefiksu `jh:` i statusu na końcu komunikatu.

Użyj `--header`, aby zachować ścieżkę względną w diagnostyce i źródłach
definicji. Tej opcji nie można łączyć z `--config-dir`.

Arytmetyka liczb całkowitych jest 64-bitowa ze znakiem. Literał albo wynik
spoza tego zakresu w operandzie, który warunek oblicza, daje `[JH-CFG-SCOPE]
... exceeds the signed 64-bit range of jh` (`HAL_EOVERFLOW`, kod 4), podczas
gdy czytnik Pythona liczy bez ograniczeń. Operandów, których C nie oblicza,
kontrola nie dotyczy. Wartość makra spoza zakresu ma `outOfRange` zamiast
liczby. Liczby i nazwy są w ASCII, tak jak w C, a inaczej niż w wyrażeniach
regularnych czytnika Pythona: cyfry dziesiętnej spoza ASCII nie da się
obliczyć, a nazwa dyrektywy, po której stoi znak spoza ASCII inny niż biały,
jest odrzucana. Warunek może mieć najwyżej 256 poziomów zagnieżdżenia, makra
rozwijają się przez najwyżej 1000 poziomów, a plik może mieć najwyżej 16 MiB.
Rozwijanie warunków i śledzenie nazw, od których zależy wartość, odwiedza
łącznie najwyżej 1000000 tokenów na jeden odczyt, a każda wartość zwracana
przez polecenie ma własny budżet tej samej wielkości, więc żadna nie zabiera
go innej. Przy pytaniu o zależności każde makro jest przeglądane raz, więc
praca rośnie z rozmiarem nagłówka, a nie z liczbą ścieżek między makrami.
Przekroczenie limitu daje `HAL_EOVERFLOW` i kod 4; Python kończy się w takich
miejscach na limicie rekurencji albo limitu nie ma.

Odrzucony nagłówek kończy się kodem 2 i `HAL_ECONFIG`. Komunikat to
diagnostyka `[JH-CFG-*]` czytnika Pythona; `code` zawiera jej prefiks, a
`source` plik i wiersz. Niepoprawny UTF-8 i literał ósemkowy z cyfrą 8 lub 9
dają `HAL_EPROTO`. Plik, którego nie da się przeczytać, kończy polecenie
kodem 3.

## Rejestr funkcji

`jh generate features --root <checkout> (--write | --check)` czyta rejestr
funkcji HAL: `config/features.schema.json` i wszystkie fragmenty
`config/features/*.json` w kolejności nazw, także ukryte. `--config-root`
wskazuje inny katalog konfiguracji. Każdy plik jest czytany tak jak przez
`json.loads`: przyjmuje ostatnią wartość powtórzonej nazwy oraz `NaN`
i `Infinity`, ale odrzuca komentarze. Polecenie sprawdza zestawy pól, wzorce symboli,
domen i ścieżek źródeł, zależności zarządzane wymienione w schemacie, relacje
do znanych symboli, brak cykli `implies`, symetryczne konflikty i brak
konfliktu w domknięciu symbolu.

`--write` publikuje `src/hal/generated/jh_hal_features.h`
i `cmake/generated/jh_hal_features.cmake` z trybem 0644 i nie zmienia plików
o identycznej treści; `--check` porównuje je i wypisuje unified diff
najwyżej 80 linii na plik. Ścieżki pochodzą z `config/tooling/artifacts.json`
i są liczone względem `--output-root` (domyślnie `<root>`); ścieżka
absolutna, z dyskiem albo z segmentem `..` kończy się kodem 2, zanim cokolwiek
zostanie zapisane. Digesty rejestru
i schematu to SHA-256 zwartego JSON-u z posortowanymi kluczami i ucieczkami
ASCII, jaki zapisuje `json.dumps(sort_keys=True, ensure_ascii=True)`.
Z `--json` wynik zawiera `command: "generate.features"`, `status` (`HAL_OK`
albo `HAL_ESTATE` dla brakującego lub nieaktualnego artefaktu), `root`,
`config`, `output`, `changed` (liczbę plików zapisanych lub z poprawionym
trybem 0644; przy `--check` liczbę plików różniących się od wyniku)
i `checkOnly`.

Polecenie kończy się kodem 0 przy sukcesie, 1, gdy `--check` znajdzie
rozbieżność, 2 przy niepoprawnym rejestrze lub pliku rejestru, którego nie da
się odczytać albo zapisać, i 4 przy braku pamięci. W odróżnieniu od generatora
Pythona odrzuca escape `\u` niesparowanego surogatu, zgłasza `kind` będący
tablicą lub obiektem jako zwykły błąd, gdzie Python kończył się tracebackiem,
i zachowuje w digeście schematu zapis liczby z częścią ułamkową lub
wykładnikiem, gdzie Python zapisałby liczbę zmiennoprzecinkową.

`jh feature list` i `jh feature resolve` czytają ten sam rejestr,
z `--config-root` albo `<root>/config`, i zgłaszają te same błędy.
`feature list` wypisuje jedną linię na symbol z jego rodzajem i domeną. Wynik
`--json` (`command: "feature.list"`) zawiera `config`, `registryDigest`,
`registrySchemaDigest` i `features` w kolejności nazw, każdy z polami `name`,
`domain`, `kind`, `implies`, `requires`, `conflicts`, `featureSources`,
`portableSources`, `dependencies`, `note` (`null`, gdy go nie ma) i `closure`,
czyli wszystkim, co symbol włącza bezpośrednio lub przez inne symbole.

`feature resolve` rozwiązuje funkcje, o które prosi jedna kompilacja, tak jak
robią to narzędzia HAL dla konfiguracji projektu. Każde
`--request <SYMBOL[=VALUE]>` to jedno żądanie; `--source` na tej samej
pozycji mówi, skąd pochodzi, a bez `--source` żądania mają źródła
`command-line:--request[<n>]`. `--file <path>` podaje zamiast nich żądania
w pliku JSON czytanym jak `json.loads`:
`{"requests": [{"request": "<SYMBOL[=VALUE]>", "source": "<text>"}]}`, gdzie
każdy obiekt ma dokładnie te dwa napisy. Korzystają z niego narzędzia HAL, bo
źródła powtarzane w wierszu poleceń przekraczają 32767 znaków dopuszczalnych
w Windows. `--target <id>` dodaje każde
`--required-feature` tego targetu ze źródłem
`target:<id>:requiredFeatures[<n>]`, chyba że kompilacja już o nie prosi.
`--context` nazywa konfigurację w zgłoszeniach (domyślnie `command line`).
Polecenie wypisuje rozwiązane symbole, po jednym w linii, a zgłoszenia na
stderr:

- `[JH-CFG-UNKNOWN]`, `[JH-CFG-VALUE]` (wartość inna niż brak lub `1`)
  i `[JH-CFG-DERIVED]` dla jednego żądania, po jego źródle;
- `[JH-CFG-REDUNDANT]` dla symbolu żądanego więcej niż raz,
  `[JH-CFG-REQUIRES]` i `[JH-CFG-CONFLICT]` dla rozwiązanego zbioru oraz
  `[JH-CFG-TARGET-REQUIRED]`, gdy kompilacja prosi o bliźniaka `HAL_DISABLE_`
  wymaganej funkcji, po kontekście.

Z `--json` wynik (`command: "feature.resolve"`) zawiera `config`,
`registryDigest`, `context`, `target` (`null`, gdy go nie ma),
`requestedFeatures` (poprawne jawne żądania), `resolvedFeatures` (je, funkcje
targetu i to, co włączają), `resolvedFeaturesDigest` (SHA-256 rozwiązanych
nazw połączonych znakami nowej linii), `provenance` (źródła każdego symbolu)
i `findings`. Kod wyjścia 1 oznacza zgłoszenia, ze `status: "HAL_ECONFIG"`;
2 niepoprawny rejestr, argumenty albo plik żądań; 3 plik żądań, którego nie da
się odczytać.

Polecenia podają funkcje w kolejności nazw i zachowują źródła żądań
w podanej postaci, włącznie z `./` na początku ścieżki.

`jh feature lint` sprawdza żądania funkcji w projektach według tego samego
rejestru. Czyta każdy `hal_project_config.h`
i `.vscode/jaszczurhal.project.json` pod każdym `--input-root` (korzeń będący
plikiem jest jedynym wejściem; domyślnie `<root>`). Pomija katalogi o nazwach
`.build`, `.git` i `third_party` oraz zaczynające się od `build`, dowiązania
do katalogów i `tests/hardware`, chyba że podano `--include-hardware-fixtures`.
W nagłówku sprawdza każde `#define` nazwy `HAL_ENABLE_*` lub `HAL_DISABLE_*`,
w dowolnej gałęzi, i każdą definicję `JH_PROJECT_VARIANTS(X)`, zgłaszając to
samo co `feature resolve` dla pojedynczego żądania. Nagłówek odrzucony przez
czytnik konfiguracji projektu daje jedno zgłoszenie z komunikatem czytnika,
z wyjątkiem opisanych poniżej błędów alokacji i limitów przerywających pracę.
Manifest jest czytany tak jak przez `json.loads` i dostaje zgłoszenia
`config manifest`. Polecenie wypisuje posortowane zgłoszenia jako `error:`
(albo `warning:` z `--report-only`) oraz `linted <n> feature inputs: ...`.
Z `--json` wynik (`command: "feature.lint"`) zawiera `config`, `reportOnly`,
`inputs` i `findings`. Kod wyjścia 1 oznacza zgłoszenia bez `--report-only`;
2 niepoprawny rejestr, brakujący korzeń wejścia albo manifest, który nie jest
obiektem JSON.
Błąd alokacji lub limitu zasobów przerywa sprawdzanie z exit 4, również
z `--report-only`; te błędy nie stają się zgłoszeniami linta. Komunikat,
kod diagnostyki (w tym `JH-CFG-SCOPE`) i źródło czytnika (z linią, jeśli jest
dostępna) pozostają w stderr i wyniku błędu JSON.

`jh feature lint --root <checkout> --effective` dodatkowo rozwiązuje każdy
zadeklarowany target lub montaż
z konfiguracją bazową i wariantami, pomijając kombinacje odrzucone przez
`#error`. Natywny przebieg współdzieli rejestry funkcji, płytek i sprzętu;
czyta manifesty i ustawienia projektu bez lokalnego stanu wyboru płytki.
`--resolution-output <ścieżka>` zapisuje deterministyczną macierz konfiguracji
z żądanymi i rozwiązanymi funkcjami, ich pochodzeniem oraz skrótem macierzy.
Z `--json` te wyniki zawierają `effectiveReport` i `effectiveFindings`.

`jh config manifest --file <ścieżka> [--label <tekst>]` zgłasza konfigurację
projektu, którą manifest zawiera, choć należy ona do `hal_project_config.h`:
pola `variants` i `example`, a w `cmake.cache` albo
`targetProfiles.<target>.cmake.cache` klucz `JH_VARIANT`, klucze
`EXTRA_HAL_DEFINES`, `JH_EXTRA_DEFINES` i `JH_PROJECT_SOURCES` oraz symbole
funkcji HAL. Każde zgłoszenie ma `[JH-CFG-MANIFEST]` po etykiecie
(domyślnie ścieżce). Manifest jest czytany tak jak przez jh-vscode:
komentarze są dozwolone, a brak pliku nie daje zgłoszeń. `jh-vscode`
i dispatcher przykładów sprawdzają manifesty przez to polecenie. Z `--json`
wynik (`command: "config.manifest"`) zawiera `file`, `label`, `exists`
i `findings`; kod wyjścia 1 oznacza zgłoszenia.

`jh feature lint` zgłasza niepoprawne kodowanie UTF-8 i błędne literały
ósemkowe w nagłówku. Przy błędach w pliku JSON zarówno lint, jak i czytnik
rejestru podają wiersz, kolumnę i przyczynę błędu z jhbase.

## Rejestr płytek

`jh board validate --root <checkout>` sprawdza rejestr płytek w katalogu
`--boards-root` (domyślnie `<root>/boards`): najpierw `capabilities.json`,
potem wszystkie `targets/*.json` i `profiles/*.json` w kolejności nazw,
każdy plik tak, jak czyta go `json.loads`. Deskryptory odwołują się do
rejestrów w `--root`, więc polecenie czyta również rejestr komponentów
`config/tooling/board_components.json`, rejestr funkcji i schematy zegarów.
Sprawdza zestawy pól, identyfikatory i makra, bity cech, zbiory pinów,
urządzenia z ich
rolami i magistralami, kanały CAN, komponenty, identyfikatory USB,
rezerwacje pinów, wejścia i źródła zegarów, unikalne identyfikatory płytek
i profili oraz selektory, a dla każdego targetu zgodną płytkę domyślną
i zastępczą. Komunikaty mają format
`<plik>: <ścieżka JSON>: got <wartość>; expected <reguła>`. Po udanym
sprawdzeniu polecenie wypisuje `validated <n> targets and <m> boards`;
z `--json` wynik (`command: "board.validate"`) zawiera `boardsRoot` oraz
liczby `targets` i `boards`.

`jh board list` sprawdza ten sam rejestr i wypisuje wiersze `target <id>`
i `board <id>`. Z `--json` wynik (`command: "board.list"`) zawiera
`boardsRoot`, `targets` i `boards`, w każdej pozycji `id`, `path`
i przeczytany `descriptor` (ID USB zapisane jako napis `0x` zamienia się
w tym samym miejscu na liczbę), dalej `capabilities`, `components` z `id`,
`providers` i `slot` oraz tabele używane przez generatory: `deviceRoles`,
`canControllers`, `canTransceivers`, `canChannelSignals`, `busDeviceKind`
i `singleEndpointDeviceKinds`. `jh board default --target <id>` wypisuje
płytkę domyślną znanego targetu; jego wynik `--json`
(`command: "board.default"`) zawiera `target` i `board`.

`jh generate boards --root <checkout> (--write | --check)` zapisuje trzy pliki
płytek przechowywane w repozytorium, pod ścieżkami z
`config/tooling/artifacts.json` w katalogu `--output-root` (domyślnie
`<root>`): `jh_board_registry.h` z enumeracją profili i bitami cech,
`jh_board_fallback_config.h` z regułami selektorów i parametrami każdego
targetu i płytki dla kompilacji bez wygenerowanej konfiguracji oraz
`jh_board_components_registry.cmake` z katalogiem komponentów dla CMake.
Pliki wynikają z rejestru w `--boards-root`. `--write` tworzy brakujące
katalogi i wypisuje `generated 3 board artifacts (<n> changed)`. `--check`
niczego nie zmienia i wypisuje `verified 3 generated board artifacts`; gdy
pliki się rozjechały, podaje nazwę każdego brakującego, pokazuje każdy
nieaktualny jako diff o najwyżej 120 liniach i kończy się kodem 1.

`jh board config --root <checkout> --target <id>` zapisuje konfigurację
jednej kompilacji dla płytki z `--board`, domyślnie płytki domyślnej targetu:

- `jh_board_config.cmake` ze zmiennymi `JH_BOARD_*`, które czyta CMake;
- `jh_board_config.h` z parametrami `HAL_TARGET_*` i `HAL_BOARD_*` oraz
  definicjami płytki w postaci makr;
- `jh_link_contract.h` wraz z plikami definicji i referencji, czyli sygnaturę
  linkowania targetu, płytki i funkcji;
- `jh_board_resolved.json` z rozwiązaną konfiguracją;
- `generation.d`, czyli pliki JSON przeczytane w `--boards-root`
  i `<root>/config`.

`--feature` żąda funkcji HAL i może się powtarzać; żądania rozwiązują się
razem z funkcjami wymaganymi przez target i wszystkim, co z nich wynika.
`--define` przekazuje definicję kompilacji. Nie może ona zawierać generator
expression, symbol funkcji może podać tylko sam albo z `=1` i nie może
wybierać selektora `HAL_BOARD_PROFILE_*` ani `HAL_CYW43_PROFILE_*` innej
płytki. `--output-dir` musi leżeć w `--output-root`, a bez tej opcji
w katalogu `.build` obok `--boards-root`; ten katalog główny musi mieć
składnik `.build` albo leżeć w katalogu z `JH_MANAGED_BUILD_ROOT`. Te ścieżki
i `--boards-root` są rozwiązywane tak jak w `Path.resolve()` Pythona, więc poza
Windows dowiązanie symboliczne zostaje rozwiązane przed następującym po nim
`..`. Polecenie tworzy katalog wyjściowy, usuwa `jh_board_registry.h`
pozostawiony tam przez starszy generator i zapisuje tylko zmienione pliki. Jego wynik `--json`
(`command: "board.config"`) zawiera `target`, `board`, `files` z treścią
wszystkich siedmiu plików, a po zapisie także `outputDir` i `changed`;
z `--json` opcja `--output-dir` jest nieobowiązkowa.
`cmake/jh_board_profiles.cmake` uruchamia polecenie podczas konfiguracji,
a kompilacja konfiguruje się ponownie po zmianie pliku z `generation.d`,
nowym pliku JSON w którymś z tych katalogów albo zmianie programu `jh`.

Generowany nagłówek podaje parametry wybranego targetu: identyfikator
deskryptora, backend, nazwy MCU i podtypu, opis CPU i liczbę rdzeni, obecność
FPU oraz całkowity i użyteczny rozmiar RAM, a dla płytki
`HAL_BOARD_EXPECTED_FLASH_BYTES`. Definicje płytki trafiają w tej samej postaci
do `jh_board_resolved.json.boardCompileDefinitions`,
`JH_BOARD_COMPILE_DEFINITIONS` i nagłówka. Plik referencji utrzymuje symbol
sygnatury atrybutami `constructor, used` w GCC i Clang, więc niezgodność
targetu, płytki albo funkcji pozostaje błędem linkowania także wtedy, gdy
linker usuwa nieużywane sekcje.

`--file <path>` wskazuje obiekt JSON z wartościami, które należą do montażu
device tree: `board`, czyli deskryptor płytki rozwiązany przez montaż;
`headerDefinitions` i `cmakeDefinitions`, czyli definicje w nagłówku
i w wierszu poleceń kompilatora; `components`; `headerPrelude`, czyli wiersze
po dyrektywach include w `jh_board_config.h`; `generationExtra`, czyli
dodatkowe wejścia na końcu `generation.d`; oraz `contractHash`, czyli skrót
w symbolu sygnatury. Brakujące pole zostawia wartość płytki.

Polecenia kończą się kodem 0 po sukcesie, 1, gdy `generate boards --check`
znajdzie rozbieżność, 2 przy niepoprawnym rejestrze, pliku rejestru albo
`--file`, którego nie da się odczytać, nieznanym targecie albo płytce,
odrzuconym żądaniu i pliku wyniku, którego nie da się zapisać, 3, gdy
`board config` nie może rozwiązać ani utworzyć katalogu wyjściowego albo
usunąć z niego starszego `jh_board_registry.h`, a 4 przy braku pamięci.

`generation.d` zawiera listę plików JSON i dodatkowych danych wejściowych.
CMake osobno zapisuje ścieżkę programu `jh` i jego źródeł.

W polu liczby całkowitej polecenia przyjmują
tylko liczbę zapisaną bez części ułamkowej i wykładnika, mieszczącą się
w 64-bitowym zakresie ze znakiem. Odrzucają `true` i `false`, np. w `bit`
cechy, które Python brał jako 1 i 0; walidator schematów też je odrzuca.
Odrzucają również `1.0`, które Python przyjmował tam, gdzie porównywał
wartość, np. w `schemaVersion` albo identyfikatorze pinu, a walidator
schematów uznaje za liczbę całkowitą. Python przyjmował też większe liczby,
np. w rozmiarach pamięci, `cores` czy `profileId`. Zakresy jednego zbioru
pinów obejmują najwyżej 65536 pinów (`expected a range within 65536 pins`),
a Python rozwijał każdy zakres w zbiór i przy dużym `last` wyczerpywał
pamięć. USB `vid` i `pid` mogą być też napisem z `0x` i cyframi
szesnastkowymi, którego skrypt nie przyjmował
([poradnik profili płytek](../../doc/pl/boards_profiles_howto.md)).

Polecenia wypisują zbiór w komunikacie posortowany, a Python podawał go
w kolejności swojego zbioru, zmiennej między uruchomieniami. Wartość złego typu albo brak wymaganego pola dają zwykły
komunikat tam, gdzie Python kończył się wyjątkiem `TypeError`, `KeyError` lub
`AttributeError`. Plik, którego nie da się odczytać, daje
`invalid JSON: cannot read input file` zamiast tekstu błędu systemu
operacyjnego.

## Rejestr zegarów

`jh clock check --root <checkout>` sprawdza drzewa zegarów
z `config/hardware/clocks/<target>.json` (`--clocks` wskazuje inny katalog)
względem rejestru płytek z `--boards-root` i kodu, który ustawia zegary.
Każdy plik rejestru czyta loaderem plików sprzętowych, sprawdza schematem
`config/hardware/clock_tree.schema.json` i wymaga nazwy zgodnej z polem
`target`. Następnie potwierdza, że każdy target ma swój rejestr, że
częstotliwości wyjściowe każdego drzewa wynikają z parametrów backendu, że
drzewa inne niż `default` ma tylko STM32G474 (HAL nie ustawia zegara Pico SDK,
ESP-IDF ani mocka), że każde wymagane źródło jest wejściem zegara swojego
targetu i że każda płytka ma źródła, których potrzebuje domyślne drzewo każdego
z jej targetów. Na końcu porównuje drzewa z nagłówkami startowymi STM32G474
i domyślnymi ustawieniami przypiętego Pico SDK. Zgłasza błąd, gdy plik `.cmake`,
`.txt`, `.h`, `.c` albo `.cpp` w katalogach `cmake`, `link_libraries`, `src`,
`config` lub `examples` definiuje makro zegara Pico SDK. Opcja
`--esp-sdkconfig TARGET=PATH`, którą można powtórzyć, porównuje dodatkowo
`sdkconfig` kompilacji ESP-IDF z domyślnym drzewem `TARGET`; etap bramki
`esp-idf` przekazuje konfiguracje swoich kompilacji fixture'ów. Po udanym
sprawdzeniu polecenie wypisuje `[OK] clock registry: <n> targets, <m> trees`;
z `--json` wynik (`command: "clock.check"`) zawiera `clocks`, `targets`, `trees`
i `espSdkconfigs`.

`jh clock list` wypisuje wiersz `<target> <drzewo>` dla każdego drzewa.
Z `--json` wynik (`command: "clock.list"`) zawiera `clocks`, `targets` z `id`,
`path` i przeczytanym plikiem `registry`, `stm32g474TreeComponents` (komponent
płytki, przy którym kod startowy buduje dane drzewo STM32G474, `null`, gdy
nie trzeba żadnego) oraz `boardSources`: dla każdej płytki, zgodnego targetu
i drzewa tego targetu listę `errors` z `pointer` do `clockSources` płytki
i `message`. Lista czyta drzewa oraz profile i targety płytek tak, jak czyta
je `json.loads`, bez sprawdzania: robią to `jh clock check`
i `jh board validate`.
`jh hardware` korzysta z tego rejestru bezpośrednio przez wspólne moduły C.

Nieudana kontrola kończy się kodem 1 i komunikatem, który podawał
`scripts/clock_registry.py` przed portem, wypisanym jako `jh: <komunikat>
(<status>)` zamiast `[ERROR] clock registry: <komunikat>`. Plik rejestru z niepoprawnym JSON
daje kod 2, plik, którego nie da się odczytać, kod 3, niepoprawny argument
kod 2, a brak pamięci kod 4.

Polecenia różnią się od tego skryptu w następujących przypadkach:

- Wzory liczą na liczbach i wartościach logicznych tak jak Python, także na
  liczbach zmiennoprzecinkowych z dzieleniem całkowitym. Wynik całkowity poza
  64-bitowym zakresem ze znakiem albo dzielnik zero daje
  `the parameters divide by zero or overflow 64-bit arithmetic` lub
  `the parameters overflow 64-bit arithmetic`, a parametr tekstowy
  `parameter <nazwa> is <wartość>, the frequencies need a number`. Python
  liczył na dowolnie dużych liczbach całkowitych, kończył się wyjątkiem
  `ZeroDivisionError` lub `TypeError`, a tekstowe `cpuFreqMhz` powtarzał
  milion razy.
- Brak `pllQ` w drzewie, które bierze zegar FDCAN z PLL Q, daje
  `missing parameters ['pllQ']`, a target wskazany w `--esp-sdkconfig` bez
  rejestru albo parametru daje zwykły komunikat tam, gdzie Python kończył się
  wyjątkiem `KeyError`.
- Pliki rejestru są czytane jak inne pliki sprzętowe: powtórzona nazwa, liczba
  nieskończona albo samotny surogat dają `<plik>: invalid JSON: <powód>`
  z wierszem i kolumną, tak samo jak uszkodzony JSON, przy którym Python
  kończył się tracebackiem. Plik, którego nie da się odczytać, daje komunikat z nazwą pliku i statusem
  zamiast tekstu błędu systemu operacyjnego.
- Płytki pochodzą ze sprawdzonego rejestru płytek, więc płytka odrzucana przez
  `jh board validate` przerywa kontrolę tym komunikatem, a skrypt czytał
  profile bez sprawdzania.
- Nagłówki i pliki kompilacji są czytane jako bajty; CR LF i samotne CR
  czytane są jako LF, tak jak w Pythonie. We wzorcach `\s`, `\w`, `\b` i `\d`
  obejmują tylko ASCII, a moduł `re` Pythona uznawał też inne litery, cyfry
  i spacje Unicode. Nagłówek, który nie jest poprawnym UTF-8, też podlega
  sprawdzeniu, a Python kończył się na nim wyjątkiem `UnicodeDecodeError`.
- Od każdej pozycji startowej wyszukiwanie wzorca może wykonać 64 kroki na bajt
  pliku, co najmniej dziesięć milionów, co wystarcza na cofanie się przez cały
  plik. Wyszukiwanie, które potrzebuje więcej, przerywa kontrolę kodem 4
  i komunikatem `<plik>: the pattern search stopped: <powód>`; moduł `re`
  Pythona nie ma takiego limitu.

## Katalog typów i wartości domyślne urządzeń

`jh generate device-defaults --root <checkout>` czyta każdy `*.json`
z `config/hardware/bindings` jako typ HAL nazwany od swojego compatible
(`vendor,name` to plik `vendor-name.json`), sprawdza każdy plik schematem
`config/hardware/binding.schema.json`, a potem reguły spoza schematu: `cType`
musi mieścić JSON-owy `type`; `unit` to drukowalny tekst NFC bez białych
znaków na brzegach, oceniany danymi Unicode przypiętymi przez jhbase;
`minimum`, `maximum`, `default` i elementy `enum` mieszczą się w typie C,
przy czym `float`/`double` są zaokrąglane raz z dokładnej wartości dziesiętnej
i odrzucane przy przepełnieniu albo gdy niezerowa wartość zaokrągla się do
zera; `default` jest elementem `enum` i mieści się w granicach;
`when.property` wskazuje właściwość tego typu; dziecko wskazuje znany typ
i ustawia tylko jego właściwości pasującymi wartościami; połączenie wskazuje
sygnał modułu i sygnały zadeklarowanych dzieci, każdy z jednym właścicielem;
`requiresFeatures` to flagi z `config/features/*.json`, a `provides` to
capabilities z `boards/capabilities.json`; rozwijanie dzieci nie ma cyklu.
Liczba zapisana z ułamkiem albo wykładnikiem musi też zachować skończoną,
niezerową wartość w binary64, tak jak wymagał loader Pythona.

Na POSIX nazwy bez rozszerzenia `.json` są pomijane przed odczytem metadanych
i sprawdzeniem UTF-8. Niezwiązany plik z nazwą spoza UTF-8 nie blokuje
generowania. Ukryte pliki JSON i dowiązania do zwykłych plików JSON są
uwzględniane; wiszące dowiązania są pomijane.

Ścieżka nagłówka pochodzi z `generatedArtifacts.deviceDefaultsHeader`
w `config/tooling/artifacts.json`, względem `--output-root` (domyślnie root);
ścieżka absolutna, z dyskiem albo z segmentem `..` kończy się kodem 2, zanim
cokolwiek zostanie zapisane. `--bindings <katalog>` czyta inny katalog typów, np. zmienione kopie w testach.
Wymagana jest dokładnie jedna z opcji `--write` i `--check`. `--write`
publikuje nagłówek przez atomowe API plików, zostawia identyczny plik
nietknięty i wypisuje `generated 1 device defaults artifacts (N changed)`.
`--check` niczego nie zmienia: aktualny nagłówek daje `verified 1 generated
device defaults artifacts`, brakujący albo inny jest zgłaszany na stderr
z unified diff do 40 linii, a kod wyjścia to 1. Nagłówek zawiera pozycję
każdej tekstowej wartości enuma jako `JH_ENUM_<TYP>_<WŁAŚCIWOŚĆ>_<WARTOŚĆ>`,
dzięki czemu kod C może sprawdzić przez `static_assert`, że enum HAL zachowuje
kolejność z typu, domyślną wartość każdej właściwości jako
`JH_DEFAULT_<TYP>_<WŁAŚCIWOŚĆ>` oraz domyślną wartość każdego dziecka jako
`JH_DEFAULT_<MODUŁ>_<DZIECKO>_<WŁAŚCIWOŚĆ>`, już po wartościach, które moduł
ustawia temu dziecku; typy i właściwości idą w kolejności punktów kodowych.
Helpery HAL, np. `hal_lora_sx126x_core1262_hf_defaults()`
i `hal_can_default_config()`, czytają te makra zamiast trzymać drugą tabelę.
Literały mają zapis z tabeli [formatu drzewa urządzeń](../../doc/pl/device_tree_format.md).
Makro wyprodukowane dwa razy kończy się błędem zamiast zmiany nazwy.

Z `--json` wynik ma `command: "generate.device-defaults"`, `status`
(`HAL_OK` albo `HAL_ESTATE` dla brakującego lub nieaktualnego nagłówka),
`root`, `bindings`, `output`, `changed` i `checkOnly`. Odrzucony katalog
kończy się kodem 2 i `status: "HAL_ECONFIG"`; wynik dodaje `code`
(`JH-HW-SCHEMA`, `JH-HW-BINDING` albo `JH-HW-PROPERTY`), `source` (plik)
i `pointer` (JSON Pointer błędnej wartości, pusty dla całego pliku),
a komunikat ma postać `[kod] plik:pointer: szczegół`. Zgłaszany jest tylko
pierwszy błąd: o najniższym Pointerze w pierwszym pliku według nazwy.
Brak roota, katalogu typów albo pliku rejestru daje kod 3.

| Kod wyjścia | Znaczenie |
|---|---|
| 0 | Sukces, także aktualny plik wynikowy. |
| 1 | `--check` wykrył brak pliku albo różnicę. |
| 2 | Błędne argumenty, niepoprawny JSON/schemat, nieudana walidacja, odrzucony katalog typów, rejestr funkcji lub nagłówek projektu albo nierozwiązany Pointer. |
| 3 | Błąd ścieżki, pliku, stdout lub nieoczekiwany błąd runtime. |
| 4 | Brak pamięci, przekroczony limit wejścia, parsera, walidatora lub wyjścia albo 64-bitowy zakres czytnika konfiguracji projektu. |

To kody tego CLI. Dotychczasowe polecenia `jh-vscode` zachowują swój
entrypoint i kody zakończenia.

Executable oraz licencje PCRE2, BearSSL, jhbase, Ryu, utf8proc i JaszczurHAL instaluje
`cmake --install <build> --config Release --component jh --prefix <destination>`. Program można przenieść wraz z prefixem
instalacji; do uruchomienia nie potrzebuje drzewa źródeł.

## Biblioteki linkowalne

`jh target list --root <checkout>` wypisuje `<id> <provider> <status>` dla
każdego targetu rejestru, który ma provider biblioteki linkowalnej
(`pico-sdk`, `jh-stm32-baremetal`, `esp-idf`), w kolejności ID.
`jh target facts --root <checkout> --target <id>` wypisuje fakty czytane przez
runner biblioteki, po jednej linii `KEY=VALUE`: `provider`, `defaultBoard`,
`isa`, `status` i `supportedFeatures` (rozdzielone spacjami, bez końcowego
`=1`). Nieznany target kończy się kodem 2 i listą znanych ID. Oba polecenia
przyjmują `--boards-root` i `--json`.

`jh library build --root <checkout> --target <id> [opcje]` kompiluje
`libJaszczurHAL.a` targetu Pico SDK, STM32 albo ESP-IDF projektem z
`link_libraries/`. `scripts/build_rp_pico_lib.sh`, `scripts/build_stm32_lib.sh`
i `scripts/build_esp32_lib.sh` uruchamiają to polecenie; zachowują swoje
opcje, domyślny target i kontrolę providera. Polecenie przyjmuje opcje runnerów w długiej postaci: `--board`,
`--assembly`, `--variant`, `--project-config`, wielokrotne `--define`,
`--all-features` (włącza też FreeRTOS), `--freertos`, `--library-only`,
`--output`, `--clean` i `--jobs`. Ścieżka Pico SDK dodaje `--sdk-dir`,
`--toolchain` (katalog toolchaina), `--picotool-dir`, `--picotool-build-dir`
i `--example`; STM32 dodaje `--toolchain` (plik toolchaina CMake) oraz
`--freertos-kernel`, a ESP-IDF dodaje `--idf-dir`. Dla ESP-IDF polecenie
kompiluje aplikację kontrolną z `link_libraries/esp32_lib/` przez
`jh esp build`, kopiuje archiwum komponentu do `<output>/libJaszczurHAL.a`,
a wygenerowane nagłówki do `<output>/include/generated/`; `--library-only`
i `--freertos` niczego tam nie zmieniają.

Względne ścieżki Pico SDK i `--project-config` liczą się od checkoutu na
ścieżce Pico SDK, a od katalogu roboczego na STM32, tak jak czytały je
runnery. Jawnie wskazany katalog kompilacji może leżeć w `<root>/.build` albo
w podkatalogu bezwzględnej ścieżki `JH_MANAGED_BUILD_ROOT` poza checkoutem.
Polecenie chroni korzeń systemu plików, checkout i jego katalog nadrzędny
przed czyszczeniem. Domyślny katalog wyjściowy to
`.build/static/<target>/<board>`, a gdy katalog konfiguracji zawiera
`device_tree.json`, `.build/static/<target>/<klucz>` (opis przy
`jh library key`). Przed uruchomieniem CMake polecenie przygotowuje
zarządzane komponenty przez `scripts/ensure_*.sh` (na Windows przez menedżer
komponentów). Build Pico SDK na Windows używa picotool zainstalowanego przez
`runmefirst.ps1` i dostępnego w `PATH`. Postęp i wyjście CMake trafiają
na stdout, a z `--json` na stderr. Płytka sprzeczna z device tree albo montaż
lub wariant bez niego kończą się kodem 2. Nieudany proces potomny przekazuje
swój kod zakończenia, a pozostałe błędy dają kod 1.

`jh library key --config-dir <katalog> [--assembly <nazwa>] [--request <tekst>]...`
wypisuje klucz katalogu kompilacji biblioteki z device tree,
`<montaż albo "auto">/<16 cyfr szesnastkowych>`. Cyfry to początek SHA-256
rozwiązanego katalogu konfiguracji, montażu i posortowanych żądań, więc ten
sam wybór zawsze kompiluje się w tym samym miejscu.

`jh library install --build-dir <build> --prefix <prefix>` uruchamia
`cmake --install` dla skonfigurowanej kompilacji biblioteki i wymaga
`<prefix>/lib/libJaszczurHAL.a`. `jh library inspect --prefix <prefix>`
wypisuje pliki zainstalowanego pakietu z ich SHA-256. Podaje też rodzaj
pakietu (`board` albo `device-tree`), a dla pakietu z device tree także
`JH_CONFIG_SHA256`, `JH_HARDWARE_SHA256` i `JH_HARDWARE_ABI` z jego rekordu.

### Credentials

`jh credentials configure --project <ścieżka>` tworzy brakujące pliki
lokalne na podstawie publicznych przykładów. Najpierw odczytuje wszystkie
przykłady, a dopiero potem tworzy pierwszy plik. Nigdy nie zastępuje pliku:
taki, który pojawi się w międzyczasie, np. zapisany przez edytor, zostaje bez
zmian. Na Linuksie każdy plik powstaje przez twarde dowiązanie (hard link),
więc projekt musi leżeć w systemie plików, który je obsługuje (FAT ich nie
ma). Opcja `--test` używa publicznych danych testowych i odmawia, jeśli
istnieją lokalne pliki konfiguracji. Gdy taki plik pojawi się w trakcie,
polecenie usuwa pliki, które samo utworzyło, i kończy się kodem 2. Dwa
wywołania configure dla tego samego projektu nie działają naraz: drugie czeka,
aż pierwsze się skończy. Oczekiwanie nie zostawia pliku blokady; na Linuksie
wymaga systemu plików z blokadami katalogów (`flock`). Dodaj
`--template <ścieżka>`, aby zainstalować nową kopię z publicznego szablonu
konsumenta. Instalacja odmawia, jeśli katalog docelowy istnieje, a nieudana
instalacja usuwa utworzone przez siebie katalogi. Komunikat błędu podaje
nieudany krok i jego ścieżkę.

Test konsumenta może sprawdzić jego szablon poleceniem
`cmake -DCREDENTIALS_TEMPLATE=<katalog> -P <checkout>/cmake/jh_check_credentials_template.cmake`.
Skrypt wykonuje tę instalację z danymi testowymi w katalogu tymczasowym pod
katalogiem roboczym i potem go usuwa. Program jh bierze z `JH_EXECUTABLE`
albo z wyniku bootstrapu, który przygotował `runmefirst`, build jh-vscode lub
`scripts/jh`.

`jh library build --root <checkout> --credentials <ścieżka> --target <id>`
wybiera toolchain firmware z rejestru targetów HAL i zapisuje
`<ścieżka>/build/<target>/libCredentials.a`. Obsługuje RP2040, RP2350 Arm,
RP2350 RISC-V, STM32G474, ESP32 i ESP32-S3. `--build-dir` (albo `--output`)
zmienia katalog wyjściowy; pusta wartość zostawia domyślny, tak jak `--output`
przy bibliotece HAL. Polecenie znajduje narzędzia, SDK i kompilator, zanim
utworzy katalog wyjściowy.

Targety Pico SDK używają tego samego Pico SDK co build biblioteki HAL:
`JH_PICO_SDK_DIR`, a bez tej zmiennej `third_party/pico-sdk`. RP2350 RISC-V
szuka kompilatora najpierw w `--toolchain-bin` i w zarządzanych narzędziach,
a potem w toolchainie RISC-V buildu biblioteki: `JH_RISCV_TOOLCHAIN_DIR`, a bez
tej zmiennej `.build/component-tools/riscv-toolchain` w katalogu zależności.
`JHBASE_TOOLS_ROOT` wskazuje wspólny katalog narzędzi. Względne ścieżki
toolchainu liczą się od checkoutu. Tak jak build biblioteki, polecenie sprawdza je przed
uruchomieniem CMake skryptami `scripts/ensure_pico_sdk.sh`
i `scripts/ensure_riscv_toolchain.sh` (na Windows przez menedżer komponentów).

Każdy katalog wyjściowy zawiera drzewo `.jh-cmake` dla jednej konfiguracji
builda: targetu, narzędzi, kompilatora i ścieżki Pico SDK. Przy zmianie
któregokolwiek z nich użyj innego katalogu wyjściowego albo usuń to drzewo
CMake. Ta sama zasada obowiązuje dla drzew CMake utworzonych przed
wprowadzeniem kontroli konfiguracji. Drzewo targetu Pico SDK z wersji jh,
która nie zapisywała ścieżki Pico SDK, też nie pasuje, nawet przy tym samym
SDK i kompilatorze. Po aktualizacji usuń raz `<output>/.jh-cmake`, a następny
build skonfiguruje je od nowa.

`--cmake`, `--ninja` i `--host-environment` wskazują pliki, a
`--toolchain-bin` katalog z kompilatorem targetu Pico SDK lub STM32,
bezpośrednio albo w podkatalogu `bin/`. Brak wskazanej ścieżki kończy
polecenie kodem 1 z komunikatem, który podaje opcję i ścieżkę. Bez `--cmake`,
`--ninja` albo `--toolchain-bin` polecenie bierze dane narzędzie z rekordu
zarządzanych narzędzi (`--host-environment`, a bez tej opcji
`JH_HOST_ENVIRONMENT` albo `.build/windows/host-environment.json` checkoutu),
a potem z `PATH`. `--dry-run` wypisuje w JSON tablice argumentów obu poleceń
i ścieżkę archiwum, bez sprawdzania SDK. Archiwum zbudowane z poświadczeniami
instalacji zawiera te wartości.

## Kompilacje ESP-IDF

`jh esp build --root <checkout> --project <katalog> [opcje]` kompiluje projekt
firmware ESP-IDF w ustalonej wersji ESP-IDF, a `jh esp artifacts` ponownie
sprawdza istniejący build bez kompilowania. Polecenia przyjmują
`--target` (domyślnie `esp32s3`), `--board` albo `--assembly`, `--variant`,
`--name`, `--output`, wielokrotne `--source`, `--include-dir`,
`--link-library` i `--define`, `--clean` (tylko build), `--all-features`,
`--project-config` oraz `--idf-dir`. W katalogu builda znajdziesz wejścia płytki albo device tree w `generated/jaszczurhal/`,
`sdkconfig.defaults` z jego stemplem, `jh_esp_idf_project.cmake` i `.json`,
`jh_esp_idf_toolchain.json`, `build.log` oraz manifest
`jh_esp_idf_artifacts.json`. Listy źródeł i zależności komponentów pochodzą
z `config/tooling/esp_idf_components.json`. Po każdym buildzie `build.log`
zawiera kolejno wyjście `idf.py reconfigure` i `cmake --build`. Walidacja
artefaktów sprawdza diagnostykę obu faz. Procesy ESP-IDF dostają `TMPDIR`
wskazujący na `tmp/` w katalogu builda; przebieg opróżnia ten katalog przed ich
startem i usuwa go po zakończeniu. Kconfgen z ESP-IDF przy każdej konfiguracji
zostawia w katalogu tymczasowym pusty `kconfgen_tmp*.old`; takie pliki znikają
razem z przebiegiem, zamiast gromadzić się w systemowym katalogu tymczasowym.

Każde polecenie `jh esp` zakłada wyłączną blokadę `.jh-build.lock` w katalogu
builda. Gdy trzyma ją inny build tego katalogu, polecenie informuje o tym na
stdout (z `--json` na stderr), czeka, a potem jeszcze raz wyznacza projekt,
bo ten mógł się w międzyczasie zmienić. Jeśli projekt wskazuje teraz inny
katalog builda, polecenie kończy się błędem. `--clean` usuwa z katalogu builda
wszystko poza tą blokadą.

Aby wgrać firmware, uruchom `jh esp flash --root <checkout> --project <katalog>
--port <port>` z tym samym targetem, płytką lub montażem i katalogiem buildu,
co przy kompilacji. Polecenie sprawdza opublikowany manifest i zapisuje obrazy
pod podanymi w nim adresami. Opcją `--sha256 <suma>` wskażesz konkretny
manifest. `jh esp build --json` zwraca jego sumę w polu `manifestSha256`.
Przed uruchomieniem `esptool` polecenie porównuje aktualny toolchain z zapisanym
w manifeście i wymaga przebudowy w razie rozbieżności.
`--require-available` odrzuca port, którego nie ma, a `--identity-json <json>`
odrzuca też port o niepasującej tożsamości USB, tak jak `jh serial check`.
Oba sprawdzenia działają tuż przed otwarciem portu przez `esptool`.
`jh-vscode upload` korzysta z sumy SHA-256 manifestu z tej samej kompilacji
ESP-IDF i sprawdza dostępność portu. Sprawdza też tożsamość USB, jeśli projekt
ją włączył. Port w postaci URL, np. `rfc2217://` lub `socket://`,
trafia do `esptool` bez zmian i otwiera go pyserial; żadne ze sprawdzeń nie
przyjmuje takiego portu.

`esptool` działa tak, jak uruchamia go `idf.py flash`: w katalogu builda, gdzie
czyta też `esptool.cfg`, z `ESPPORT` i `ESPBAUD` ustawionymi na port i prędkość
tego wgrywania. Prędkość pochodzi ze zmiennej środowiska `ESPBAUD`, a domyślnie
wynosi 460800. Kopie obrazów trafiają do `tmp/`, który wskazuje `TMPDIR`, i
znikają razem z nim po wgraniu. Przebieg wgrywania zapisuje się w pliku
`flash.log` w katalogu buildu. Jeśli build użył `ESPTOOL_WRAPPER`, manifest
zawiera bezwzględną ścieżkę i sumę SHA-256 tego skryptu. Przed wgraniem `jh`
sprawdza skrypt i uruchamia go w Pythonie ESP-IDF. Jeśli skrypt zmieni się
w trakcie wgrywania, następująca po nim kontrola artefaktów kończy się błędem.

Błąd wypisuje `jh: stage=<etap> failed: <komunikat>`. Gdy polecenie trzyma
już blokadę swojego katalogu builda, zapisuje też tę samą linię do
`jh_esp_idf_failure.txt` w tym katalogu. Błąd wcześniejszy, np. projekt,
którego nie da się wyznaczyć, przerwane czekanie na blokadę albo katalog
builda zmieniony w czasie tego czekania, nie zmienia tego pliku. Polecenie
kończy się wtedy kodem 1, kodem 4 przy braku pamięci lub odrzuceniu portu
przez `jh esp flash` i kodem 130 po przerwaniu. Python hosta,
który eksportuje środowisko ESP-IDF i uruchamia menedżer komponentów, to
`JH_COMPONENT_PYTHON` albo `python3` (`python` na Windows) z `PATH`, czyli
interpreter używany przez skrypty `scripts/ensure_*.sh`. `jh compile --python`
zastępuje `JH_COMPONENT_PYTHON` na czas swojego buildu, a jh-vscode podaje
tam swój interpreter.

## Kompilacje firmware

`jh compile --root <checkout> --project <katalog> [opcje]` kompiluje firmware
projektu VS Code tak jak `jh-vscode build`. Z `--dry-run` tylko wylicza ten
build, bez uruchamiania procesów i zmiany plików. Model ma pola i wartości
`jh-vscode config-dump --json`: manifest, `.vscode/settings.json`, lokalny
wybór w `.vscode/jaszczurhal.local.json`, montaż device tree albo płytkę
z rejestru, profil targetu, wariant i rozwiązane funkcje HAL. Plan zawiera
katalog źródeł i drzewo CMake, katalog artefaktów, polecenia configure i build
ze zmiennymi środowiska, które dokładają, klucze cache zapisywane i usuwane
przez configure oraz decyzję o wyczyszczeniu nieaktualnego cache CMake. Są
w nim też artefakty, które build publikuje, komunikaty preflightu, które
zatrzymałyby build, i objdump podglądu mapy pamięci. Projekt ESP-IDF dostaje
zamiast tego polecenia `jh esp build` i `jh esp artifacts`. Opcje to
`--target`, `--board`, `--assembly`, `--variant`, `--port`, `--bootsel-volume`
i `--verbose` z jh-vscode, `--debug` dla buildu debug oraz `--python
<ścieżka>`. `--manifest-only` pomija lokalny wybór z
`.vscode/jaszczurhal.local.json`, więc build wybierają tylko manifest,
ustawienia i opcje. `--dry-run` bez `--json` wypisuje polecenia tak jak
`jh-vscode build --verbose`.

`Python3_EXECUTABLE` dla configure to `--python`, a bez niego
`JH_COMPONENT_PYTHON`, a dalej `python3` (`python` na Windows) z `PATH`,
z rozwiązanymi dowiązaniami; jh-vscode podaje swój interpreter. W projekcie
ESP-IDF `--python`, także z rozwiązanymi dowiązaniami, staje się
`JH_COMPONENT_PYTHON` buildu i ma pierwszeństwo przed tą zmienną; bez tej
opcji build korzysta ze zmiennej ze środowiska. Pico SDK
wpisuje tę ścieżkę do poleceń boot stage 2, więc inna pisownia tego samego
interpretera raz przebudowuje i linkuje firmware RP. Pod Windows `buildRoot`
z `host-environment.json` każdy wariant ma własne drzewo CMake,
`<buildRoot>/<klucz>/cmake/variants/<id>`. Błędy konfiguracji kończą się
kodem 2. Build debug projektu ESP-IDF i toolchain bez buildu kończą się kodem
8, którym jh-vscode zgłasza nieobsługiwany build.

`--configure-only` uruchamia configure buildu CMake tak, jak zaczyna go
`jh-vscode build`, i na tym kończy. Tak jak build, najpierw zakłada wyłączną
blokadę `.jh-build.lock` w katalogu artefaktów; gdy trzyma ją inny build tego
katalogu, polecenie informuje o tym na stderr, czeka, a potem jeszcze raz
planuje build, bo drugi build mógł zmienić drzewo CMake. Cache innego katalogu
źródeł albo generatora najpierw traci `CMakeCache.txt` i `CMakeFiles/`,
z ostrzeżeniem; poza projektem, `.build` checkoutu i windowsowym `buildRoot`
polecenie odmawia jego wyczyszczenia. CMake działa w katalogu roboczym ze
zmiennymi środowiska, które dokłada plan, i pisze na stdout, a z `--json` na
stderr. `--verbose` albo `jaszczurhal.verbose` w ustawieniach najpierw wypisuje
polecenie. Po udanym configure posortowane klucze cache projektu trafiają do
`.jh-vscode-cache-keys.json` w drzewie CMake, w formacie jh-vscode, więc
następny configure zapomina klucze, z których projekt zrezygnował. Projekty
ESP-IDF konfigurują się wewnątrz `jh esp build` i kończą się tu kodem 2.
Nieudany krok kończy się kodem 5, kodem błędu builda w jh-vscode.

Przed blokadą katalogu artefaktów configure i build zakładają blokadę
projektu, czyli blokadę samego katalogu projektu. `jh esp` zakłada ją tak
samo, a `jh project clean` na wyłączność, więc build czeka na trwające
czyszczenie, a czyszczenie na trwające buildy. Czekające polecenie wypisuje
`waiting for project lock <katalog>`, a build, który czekał, planuje się
jeszcze raz. W systemach POSIX buildy współdzielą tę blokadę, więc buildy
różnych katalogów artefaktów jednego projektu mogą działać jednocześnie.
Windows używa nazwanego mutexu, który nie ma trybu współdzielonego, dlatego
buildy jednego projektu działają tam po kolei.

Bez `--dry-run` i `--configure-only` polecenie kompiluje firmware pod tą samą
blokadą. Najpierw usuwa z katalogu artefaktów `firmware.elf`, `.bin`, `.hex`,
`.map`, `.uf2` i `.ota`, więc po nieudanym buildzie nie zostaje nic do wgrania.
Komunikaty preflightu zatrzymują build, zanim ruszy CMake: target w stanie
szkieletu albo moduły sieciowe STM32G474 bez profilu CYW43 gSPI/lwIP. Potem
działa opisany wyżej configure, a po nim `cmake --build` targetu `firmware`,
z `--debug` targetu `firmware_debug`. Gdy linkowanie się nie uda, polecenie
wypisuje na stderr pod `JaszczurHAL diagnostics:` regiony pamięci, które
firmware przepełnił, i sekcje, które się w nich nie mieszczą; komunikaty
preflightu trafiają tam w tej samej postaci. Po udanym buildzie kopiuje
artefakty z planu z drzewa CMake do katalogu artefaktów, także wtedy, gdy build
nie miał nic do zrobienia. Na koniec wypisuje podgląd mapy pamięci
`firmware.elf`: sekcje każdego regionu z adresami i rozmiarami oraz sumy dla
flash i SRAM. `JH_VSCODE_MEMORY_OVERVIEW` ustawione na `0`, `false`, `no` albo
`off` wyłącza podgląd; brak albo błąd objdump daje tylko ostrzeżenie. Nieudany
krok builda kończy się kodem 5. W projektach ESP-IDF polecenie wywołuje
backend `jh esp build` i sprawdza skonfigurowany manifest artefaktów pod
tą samą blokadą. Plan dry-run pokazuje równoważne osobne polecenia.

Po kompilacji firmware `jh` wypisuje wybrany target, płytkę i procesor.
Plan pobiera z rejestru `cpuArchName`, a dla RP także `uf2Platform`.
Przed udostępnieniem plików dla RP narzędzie sprawdza identyfikator rodziny
na każdej stronie pamięci flash w `firmware.uf2`, również po kompilacji
przyrostowej. Podsumowanie zawiera zweryfikowany identyfikator rodziny.
Uszkodzony obraz lub niezgodność rodziny kończy build kodem 5. Ta sama
kontrola obejmuje własny obraz RP przed zapisaniem kopii przez `--uf2-copy`.
Z opcją `--json` podsumowanie trafia na stderr.

`--neutral-identity` kompiluje firmware z `vscode/neutral_fw/rp_pico` dla
wybranej płytki RP. Korzysta z blokady projektu i zapisuje obraz w
`neutral_identity/` w katalogu artefaktów. `--uf2-copy <katalog>` kopiuje
obraz UF2 udanego buildu do istniejącego katalogu, zanim polecenie zwolni
blokadę: `artifacts.uf2` projektu, a bez niego `firmware.uf2` z katalogu
artefaktów, pod jego własną nazwą. Wynik JSON podaje kopię w polu `uf2`.
Dodatkowy obraz w drzewie CMake lub artefaktów musi pochodzić z bieżącej
kompilacji. Jawna ścieżka poza oboma drzewami może wskazywać gotowy obraz.
Brak obrazu kończy polecenie kodem 5. Opcji nie
można łączyć z `--dry-run`, `--configure-only`, `--compile-db` ani z projektem
ESP-IDF (kod 2). `--ota-copy <katalog>` podaje ścieżkę kopii w polu `ota`.
Dla RP można wskazać `artifacts.ota` lub zostawić jeden niepodpisany plik
`.ota` w drzewie artefaktów. Wyszukiwanie pomija katalogi kompilacji innych
wariantów i neutralnego firmware. Przy kilku plikach pierwszeństwo ma jedyny
pasujący plik bezpośrednio w katalogu artefaktów. Dla ESP-IDF polecenie przed
zapisem kopii porównuje rozmiar i SHA-256 pliku `applicationBinary` z wpisem
obrazu flash w manifeście. Sprawdzoną sumę zwraca w polu `otaSha256`.
Wybierz katalogi kopii poza drzewami artefaktów i CMake projektu, także przy
kompilacji neutralnego firmware. Dla obrazów o tej samej nazwie użyj osobnych
katalogów. Jeśli zapis drugiej kopii się nie powiedzie, `jh` przywraca poprzedni
plik w miejscu pierwszej kopii lub usuwa nowo utworzoną kopię.
`--ota-copy` wymaga buildu i wyklucza
`--dry-run`, `--configure-only` i `--compile-db`. `--compile-db` uruchamia
target CMake `firmware_compile_db` albo target `compileDb` z manifestu
i zachowuje opublikowane pliki firmware. Szuka `compile_commands.json`
w wybranym drzewie CMake. Projektowy target `compileDb` może również
wygenerować świeżą bazę bezpośrednio w katalogu artefaktów. Dla ESP-IDF
polecenie buduje i sprawdza artefakty przed
odczytem bazy wskazanej w manifeście. Polecenie udostępnia bazę jako
`compile_commands.json` w katalogu artefaktów. Plan JSON
podaje tę ścieżkę w polu `compileDatabase`. Manifest, który jawnie wskazuje
`compile_commands_patched.json`, zachowuje tę nazwę w okresie przejściowym.
Nieprawidłowa baza lub błąd
zapisu kończy polecenie kodem 1.

SIGINT, SIGTERM lub SIGHUP anuluje konfigurację albo build z kodem 130;
SIGTERM i SIGHUP ignorowane przez wywołującego pozostają ignorowane.

`jh ide config-dump --root <ścieżka> --project <ścieżka> --json` zwraca
efektywną konfigurację projektu bez planowania buildu. Polecenie
`jh ide resolve-selection` sprawdza jawny `--target` z opcjonalnym
`--board` albo `--assembly` względem manifestu projektu. Zwraca wynik
przez `--json`, zanim edytor zapisze wybór.

`jh ide ota-discover` odczytuje adres docelowy, port i port nasłuchu OTA
z wybranego projektu. `--host` nadpisuje adres docelowy wykrywania.
`--json` zwraca tablicę urządzeń używaną przez `jh-vscode ota-discover`.

`jh ide monitor`, `jh ide monitor-probe` i `jh ide monitor-any` uruchamiają
trwały monitor. Monitor projektu śledzi ustawioną tożsamość USB, chyba że
podano jawny `--port`. Akcje monitora przyjmują `--baud` i `--lock-policy`.
`jh ide list-ports --json` zwraca listę portów szeregowych i woluminów
BOOTSEL. `jh ide change-port` przyjmuje `--port` albo pyta o wybór.
`jh ide select-board` przyjmuje target i płytkę albo montaż z drzewa
urządzeń, domyślnie wyświetla dostępne opcje i pyta o wybór
z `--interactive`. Oba polecenia wyboru zapisują ustawienia w pliku
`.vscode/jaszczurhal.local.json` projektu.

Po zapisaniu płytki `select-board` odświeża IntelliSense dla podstawowej
konfiguracji. Jeśli brakuje narzędzi, polecenie zachowuje wybór i wypisuje
ostrzeżenie. Tak samo postępuje, gdy `c_cpp_properties.json` zmienił się od
ostatniego odświeżenia: jego suma SHA-256 nie zgadza się z polem
`intelliSenseSha256` w `jaszczurhal.local.json` albo tego pola brakuje.
Przy jawnym wyborze z opcją `--json` wynik odświeżania podaje pole
`intelliSenseRefreshed`. Tryb interaktywny nie obsługuje opcji `--json`.

`jh ide upload --root <ścieżka> --project <ścieżka>` korzysta ze strategii
wgrywania projektu. Dla płytek RP z wgrywaniem przez UF2 lub port szeregowy
używa prywatnej kopii UF2. Jeśli brakuje woluminu `upload.bootselVolume`
i nie wybrano portu, `jh` szuka portu CDC zgodnego z tożsamością płytki,
nawet gdy zamontowano inny napęd BOOTSEL. Dla OpenOCD uruchamia cel CMake z
`cmake.targets.upload` (domyślnie `firmware_upload`) bez sprawdzania portu
szeregowego. W ESP-IDF jedna blokada obejmuje kompilację i wgrywanie.
Własny skrypt `espIdf.runner` działa po zwolnieniu blokady.

`jh ide clear-identity --root <ścieżka> --project <ścieżka>` wymaga projektu
RP z wgrywaniem przez UF2. Buduje neutralny firmware dla wybranej płytki
i przed wgraniem ponownie sprawdza pierwotną tożsamość projektu.
`--port <port>` wskazuje port do resetu przez CDC, a `--bootsel-volume <id>`
wybiera zamontowany wolumin BOOTSEL. Obie akcje mogą wstrzymać monitor
projektu. Opcja `--allow-unverified-port` pomija sprawdzanie tożsamości USB
portu. Nie zwalnia portu zajętego przez inny proces.

`jh ide upload-uf2` buduje obraz RP dla dostępnego woluminu BOOTSEL.
`jh ide upload-ota` buduje skonfigurowany obraz OTA dla RP albo ESP-IDF.
Polecenia kopiują artefakt do prywatnego katalogu pod blokadą buildu
i sprawdzają aktualną konfigurację projektu ponownie przed transferem.
Te akcje przyjmują `--root` i `--project` tak jak `config-dump`.

## Konfiguracje przykładów i hooki Git

`jh example list --root <ścieżka>` wypisuje targety, montaże i warianty
przykładów. `--example <nazwa>` wybiera jeden przykład, a `--json` zwraca
rekordy buildów. `jh config matrix --root <ścieżka> --project <ścieżka> --json`
zwraca takie rekordy dla jednego projektu. Czytnik pomija buildy, które
nagłówek projektu odrzuca przez `#error`.

`jh example build --root <ścieżka> --target <id> [--example <nazwa>]`
buduje wybrane konfiguracje. Powtórz `--example`, aby wybrać kilka przykładów.
`--jobs` ustala łączny limit procesów kompilacji. Dispatcher zapisuje log
każdego montażu i wariantu w `.build/examples/logs`.

`jh repository install-hooks --root <ścieżka>` ustawia katalog `.githooks`
checkoutu i nadaje hookom prawo wykonania w POSIX. Podaj `--absolute`, jeśli
repozytorium zapisuje bezwzględną ścieżkę w `core.hooksPath`.
Hooki HAL wywołują `repository normalize` dla plików tekstowych dodanych do
indeksu i `repository check-message` do walidacji tytułu commita. Plik dodany
do indeksu tylko częściowo hook normalizuje w wersji z indeksu, więc zmiany
spoza indeksu pozostają nietknięte.

## VS Code i narzędzia jakości

`jh ide sync-board-picker --root <ścieżka> --project <ścieżka>` odświeża
selektor i zadanie uruchamiane po otwarciu katalogu w istniejącym pliku
`.vscode/tasks.json`. Aktualizuje zarządzane zadania i profile debugowania.
W razie potrzeby tworzy `launch.json`. Zachowuje własne zadania i profile
użytkownika oraz `settings.json`. Domyślny wybór pobiera z manifestu.
W projekcie z drzewem urządzeń usuwa z ustawień lokalnych przestarzałe
klucze `target` i `board`, pozostawiając montaż i port. Powielony wpis
selektora zatrzymuje synchronizację przed zapisem plików.
Opcja `--verbose` wypisuje ścieżki zapisanych plików. Z opcją `--json`
na stdout trafia jeden wynik `ide.sync-board-picker`. Obiekt `files` zawiera
`tasks.json` i `launch.json`, a pole `changed` podaje, ile z tych dwóch
plików się zmieniło. Podsumowanie i komunikaty `--verbose` trafiają na stderr.

`jh ide vscode sync --project <ścieżka> [--root <ścieżka>]` aktualizuje
taski, ustawienia i profile Cortex-Debug. Zachowuje własne taski, wejścia,
profile debugowania i ustawienia projektu. Bez `--root` checkout HAL
wskazuje ustawienie `jaszczurhal.root`. `jh ide vscode check` z tymi samymi
argumentami sprawdza aktualność plików. `--dry-run --json` zwraca trzy
dokumenty bez zapisu.

`jh ide refresh-intellisense --root <ścieżka> --project <ścieżka>`
przygotowuje bazę kompilacji i zapisuje `.vscode/c_cpp_properties.json`
bez względu na jego obecną treść. Sumę nowego pliku zapisuje
w `jaszczurhal.local.json`, a oba zapisy wykonuje pod blokadą projektu,
więc czeka na trwające buildy.
`--assembly <nazwa>` i `--variant <id>` pozwalają wybrać bazę danej
konfiguracji. cpptools czyta ją bezpośrednio. Dla buildów CMake polecenie
ustawia `gcc-arm`, a ESP-IDF korzysta z kompilatora i flag z bazy.

`jh release check --root <ścieżka>` sprawdza, czy wersja projektu z
`security/sbom.cdx.json` odpowiada jedynemu wierszowi `version=<wartość>`
w pliku `VERSION`. Podaj razem `--tag <nazwa> --release-ref <ref>`, aby
sprawdzić również nazwę tagu i przynależność jego commita do historii wydania.

`jh sbom --root <ścieżka> --check` porównuje wersjonowany CycloneDX
z wynikiem zbudowanym z inwentarza i dokładnie określonych wersji zależności. Pomiń
`--check`, aby odświeżyć dokument.

`jh cpd gate --root <ścieżka>` uruchamia skany duplikatów HAL przy
ustalonych progach C/C++ i Pythona. Konsument może wywołać `jh cpd scan`
z jawną listą źródeł, językiem, progiem i ścieżką wyjściową.
`jh cpd inspect --file <raport> --root <ścieżka> --json` odczytuje raport.
Skrypty HAL i Fiesty używają `jh gate run`, aby uruchamiać kolejne etapy
bramki i zapisywać czasy ich wykonania.

## Natywny instalator narzędzi hosta

Launcher domyślnie udostępnia `jh components ensure`. To polecenie
wymaga rewizji jhbase obsługującej zewnętrzne źródła instalatora
i wspólne receptury narzędzi. Bootstrap przygotowuje przypięte checkouty
libarchive, zlib i curl poza jhbase. Możesz też przygotować je osobno przez
`cmake -P cmake/jh_install_dependencies.cmake`. Na Linuksie potrzebny jest
pakiet deweloperski OpenSSL (`libssl-dev` w Debianie i Ubuntu).

Stanowiska BLE Stream w `jh fixture verify` rozmawiają z BlueZ przez libdbus.
Na Linuksie `jh` korzysta z pakietu deweloperskiego libdbus-1
(`libdbus-1-dev`), gdy znajdzie go pkg-config. Bez tego pakietu albo
z `JH_WITH_BLUEZ=OFF` `jh` nadal się buduje, a te stanowiska kończą się
kodem 3 i wskazują brak. Po zainstalowaniu pakietu następne wywołanie
`scripts/jh` buduje `jh` z jego użyciem.

Przy `JH_WITH_INSTALLER=OFF` polecenie `jh components source` nadal
przygotowuje źródła z Gita, a `jh esp setup` obsługuje ESP-IDF. Na Linuksie
CMake obsługuje także prywatne buildy cppcheck i picotool. Polecenie
`jh components check-manifest` sprawdza pliki i dowiązania w istniejącej
instalacji narzędzia. Aby zainstalować lub naprawić narzędzie z archiwum
w prywatnym katalogu, skrypt CMake wywołuje `jh components install-archive`
z przypiętym adresem URL, sumą SHA-256 i znacznikiem wersji. Do tej operacji
i przygotowania narzędzi Windows buduje osobny wariant CLI z instalatorem.
Instalator sprawdza sumę i rozpakowuje ZIP lub tar.gz do katalogu tymczasowego
przed zastąpieniem instalacji.
Końcowy separator w `--dir` i `--component-dir` jest opcjonalny. Prywatny
instalator Windows może użyć katalogu narzędzi wspólnego instalatora.
Każda podmiana ma osobną nazwę kopii zapasowej. Jeżeli po udanej instalacji
nie uda się usunąć starego katalogu, ostrzeżenie podaje jego ścieżkę.
Kolejne uruchomienia pozostawiają tę kopię bez zmian.

`jh components ensure --root <ścieżka> --name <komponent>` instaluje albo
sprawdza cppcheck, PMD, toolchain RISC-V lub Xtensa, minimalny CMake
albo ccache. `--check` tylko sprawdza instalację. `--json` zwraca ścieżkę
narzędzia. `JHBASE_TOOLS_ROOT` pozwala dzielić instalację z jhbase. Bez tej
zmiennej HAL używa `.build/component-tools` w katalogu zależności.
To samo polecenie przygotowuje źródła Git z katalogu HAL, w tym Unity, Pico SDK,
FreeRTOS i ESP-IDF z przypiętymi podmodułami. Dla Pico SDK, FreeRTOS, ESP-IDF
i jhbase `--component-dir <ścieżka>` wskazuje checkout, którym zarządza
wywołujący, a jh tylko go sprawdza. Pozostałe komponenty jh przygotowuje w tym
katalogu, tak jak przy `--dir` w skryptach `ensure_*.sh`. jh zastępuje tam
tylko pusty katalog albo czysty checkout. Poprzedni checkout zachowuje, chyba
że sam go zainstalował i checkout się nie zmienił. Odmawia dla katalogu z
innymi plikami, katalogu głównego systemu plików i katalogu bieżącego.

Na Linuksie `--name picotool` buduje wersję określoną w HAL w katalogu
`.build/tools/picotool` i sprawdza polecenia udostępniane przez dostępne
zależności USB i podpisywania. Najpierw przygotuj Pico SDK. Opcja
`--sdk-dir` pozwala jawnie wskazać jego checkout.

Dla zewnętrznego checkoutu Pico SDK, ESP-IDF lub jądra FreeRTOS
`--init-submodules` pozwala zainicjalizować brakujące submoduły. Zwykła weryfikacja pozostaje tylko do odczytu.

## Generowanie i kontrola repozytorium

Po zmianie rejestru użyj `scripts/jh generate all --root . --write`.
Opcja `--check` wykrywa nieaktualne pliki. Grupy `generate workspace` i
`generate examples` dotyczą odpowiednio głównego projektu i przykładów.
Sprawdź odsyłacze poleceniem `scripts/jh docs links --root .`, a zgodność
EN/PL przez `scripts/jh docs parity --root .`. Kontrole domyślnie pomijają
`tests/hardware`. Opcja `--include-hardware-fixtures` rozszerza ich zakres.

`jh ide library --root . --action select --selection rp2040:pico` zapisuje profil
biblioteki. `--action config-dump` pokazuje ścieżki. Akcje `build`,
`refresh-intellisense`, `clean` i `install` przyjmują też `--config-dir`
z opcjonalnymi `--assembly` i `--variant`.

`jh ide vscode sync` i `check` przyjmują opcjonalny `--file <plik>`.
W projekcie konsumenta plik JSON `{"schemaVersion":1}` włącza generowanie
`keybindings.reference.json` i usuwa lokalny `jaszczurhal.uploadPort` z
ustawień wersjonowanych przy synchronizacji. Aby dodać zadanie `task`,
wskaż w `after` etykietę zadania poprzedzającego. Opcjonalny skrót
`binding` musi mieć `args` równe etykiecie `task.label`.

Polecenie `jh compiler-cache --root . --name <label>` wypisuje ustawienia
Bash. Z `--json` zwraca `unset` i `environment`. Opcja `--compiler-cache`
w `jh example build` włącza ccache i podsumowanie statystyk.

`jh tidy files --root . --build-dir <ścieżka> --profile host|mock|stm32|tools`
odczytuje `compile_commands.json` i wypisuje pliki źródłowe dla clang-tidy:
przenośny kod HAL, backend mock, backend STM32G474 albo jh host CLI razem
z `tools/quality`. Opcja `--output <ścieżka>` zapisuje przefiltrowaną bazę
kompilacji.

`jh ram check --file <ELF> --nm <ścieżka> --objdump <ścieżka>` sprawdza
funkcje RP, które muszą działać z RAM. Śledzi skoki o znanym adresie docelowym.
Domyślne `--atomic-helpers none` odrzuca funkcje pomocnicze operacji atomowych
we flash. Użyj `wide` lub `all` tylko wtedy, gdy dany układ na to pozwala.

## Kontrola pamięci

Etap `memcheck` uruchamia testy natywne pod Valgrindem, a zestawy testów CLI
przez `jh_cli_memory`. Ten drugi sprawdza każdy podproces `jh`, także
zainstalowany executable i polecenia, które mają zakończyć się błędem.
Raporty trafiają do `cli-memory-reports/` w katalogu builda testów; brakujący,
niepełny lub zawierający błąd raport zatrzymuje test. CMake i Python wykonują
asercje poza Valgrindem.

Skonfiguruj `tools/jh` z `-DJH_TEST_VALGRIND=ON`, potem uruchom
`ctest --test-dir <build> -R '^jh_cli_memory$' --output-on-failure`.
Test uruchamia dwa zestawy naraz; `CTEST_PARALLEL_LEVEL` zwiększa tę liczbę,
a bramka przekazuje w ten sposób swoje `-j`.
Etap `sanitizer-fuzz` uruchamia te same zestawy z ASan/UBSan i wykrywaniem
wycieków. Sprawdza też pliki raportów, więc oczekiwany błąd polecenia nie
ukryje błędu pamięci. Oba tryby korzystają z launchera testowego dla Unix.

## Źródła

Moduły C narzędzia kompilują się jako C11. [jh_failure.h](base/jh_failure.h)
definiuje rekord błędu, który każda funkcja C wypełnia dla wywołującego, oraz
wspólne dla modułów spany i listy napisów.
[jh_json_file.h](json/jh_json_file.h) czyta pliki JSON, ustawienia VS Code
i dokumenty schematów wczytywane podczas walidacji,
[jh_python_repr.h](json/jh_python_repr.h) cytuje tekst tak jak `repr()`
w Pythonie, a [jh_generated_output.h](src/jh_generated_output.h) publikuje
i sprawdza generowane artefakty. [jh_feature_registry.h](config/jh_feature_registry.h)
wczytuje rejestr funkcji HAL, renderuje jego artefakty i rozwiązuje żądania
funkcji; digesty liczy rdzeń SHA-256 z jhbase (`jb/sha256.h`), ten sam,
którego używa `hal_sha256_*`. [jh_feature_lint.h](config/jh_feature_lint.h) wyszukuje wejścia
lintu funkcji i sprawdza manifesty projektów.
[jh_board_registry.h](config/jh_board_registry.h) wczytuje i sprawdza rejestr
płytek, a [jh_clock_registry.h](config/jh_clock_registry.h) rejestr drzew
zegarów razem z kontrolami kodu, który ustawia zegary.
[jh_project_config.h](config/jh_project_config.h) czyta
`hal_project_config.h`: rozwija makra, rozstrzyga warunki, odczytuje
deklaracje targetów i wariantów, śledzi nazwy, których nie widzi, i składa
wynik `config inspect`. Operacje tekstowe czytnika, tokenizację warunków
i arytmetykę ze znakiem na liczbach 64-bitowych udostępnia
[jh_config_expression.h](config/jh_config_expression.h).
[jh_project_build.h](config/jh_project_build.h) wybiera z tego wyniku jedną
kompilację projektu, zbiera żądane funkcje i generuje plik CMake.
[jh_type_catalogue.h](hardware/jh_type_catalogue.h) wczytuje i sprawdza typy
HAL, a [jh_device_defaults.h](hardware/jh_device_defaults.h) generuje ich
wartości domyślne i pozycje enum jako makra C.
[jh_hardware.h](hardware/jh_hardware.h) rozwiązuje konfigurację sprzętu, a
[jh_hardware_build.h](hardware/jh_hardware_build.h) finalizuje ABI kompilatora
i artefakty buildu. [jh_effective_features.h](hardware/jh_effective_features.h)
sprawdza efektywne konfiguracje funkcji na podstawie tych samych rejestrów.
Te moduły oraz CLI w
[src/](src/) są w C11, z jawnym zwracaniem statusów i własnością zasobów.
[Walidator schematów](json/jh_json_schema.h) i jego testy również są w C11.
Jego tymczasowe teksty korzystają z kontenerów jhbase i alokatora areny. Każda
ocena przywraca pozycję scratch, a raporty zachowują swoje teksty do końca
raportowania. Walidacja i PCRE2 korzystają wyłącznie ze scratch użytkownika.
Diagnostyka `const` i `enum` rezerwuje zmierzoną długość raz, bez pozostawiania
porzuconych buforów wzrostu w arenie. Pomiar zachowuje budżet pracy.
[Czytnik pamięci](device/jh_firmware_read.h) wybiera fizyczną mapę flash buildu
i zleca odczyt urządzenia zarządzanemu programatorowi.

## Setup hosta i narzędzia pomocnicze

Skrypt `runmefirst.ps1` domyślnie używa
`jh windows tools` do wyboru programów Windows, kontroli lub naprawy
zarządzanych archiwów oraz zapisu obu plików stanu. Pierwsze uruchomienie
używa dostępnego CMake 3.22+ albo przypiętego archiwum startowego.
Przy Visual Studio 2026 i CMake starszym niż 4.2 przygotowuje Ninja, jeśli
brakuje go w systemie i w Visual Studio.
`-Force` wybiera zarządzane narzędzia, a `-VerifyOnly` sprawdza istniejącą
instalację. `jh windows inventory` raportuje wymagania hosta, w tym
opcjonalne sprawdzenia edytora.

`jh esp setup --root <checkout>` przygotowuje przypięte źródła, narzędzia
SDK i zweryfikowane wersje pakietów Espressif. `--check` sprawdza gotowe
narzędzia, a `--sources-only` ogranicza operację do checkoutu.
Instalator i build Pythona z SDK pozostają zależnościami.

- `jh project clean --root <checkout> --project <katalog>` usuwa wybrane
  zarządzane artefakty. Katalog artefaktów zachowuje blokadę buildu.
  `--target`, `--board`, `--assembly`, `--variant` i `--manifest-only`
  wybierają build tak jak w `jh compile`. Polecenie najpierw czeka na
  trwające buildy projektu; blokadę projektu opisuje rozdział
  [Kompilacje firmware](#kompilacje-firmware).
- `jh ide extensions --root <checkout>` pokazuje brakujące rozszerzenia.
  `--install` pozwala zainstalować je w aktualnym profilu edytora.
- `jh artifact image-base64 --file <obraz>` zapisuje deklarację C na stdout
  albo do `--output`. Obsługuje opcje `--name` i `--line-width`.
- `jh ota firewall --check` sprawdza regułę OTA ograniczoną do LAN,
  a `--dry-run` pokazuje plan. Linux obsługuje TCP i UDP.
  Windows ogranicza regułę callbacku TCP do profilu Private.
