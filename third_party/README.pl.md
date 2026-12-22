# Zarządzane komponenty zewnętrzne

Ten katalog zawiera dwa rodzaje wpisów:

- przechowywane w repozytorium pliki `*_version.conf`, które określają dokładną
  wersję zarządzanych komponentów; pinów utf8proc, Unity, cppcheck, PMD i toolchainu
  RISC-V nie ma wśród nich, bo dostarcza je przypięty checkout jhbase ze
  swojego `third_party/`;
- ignorowane przez Git instalacje źródeł, narzędzi i toolchainów, odtwarzane na
  podstawie tych plików.

Synchronizacja wszystkich komponentów:

```bash
./third_party/update_components.sh
```

Skrypt pobiera brakujące komponenty i zastępuje każdą instalację, której wersja
lub commit Git różni się od konfiguracji zapisanej w repozytorium. Następnie
uaktualnia SBOM, `security/sbom.cdx.json`, gdy piny zmieniają jego treść;
`--no-sbom` pomija ten krok. Aby sprawdzić obecne instalacje bez wprowadzania
zmian, uruchom:

```bash
./third_party/update_components.sh --verify-only
```

`runmefirst.sh` uruchamia go z `--no-sbom` po instalacji zależności wymaganych
w Linuksie, tak samo jak każdy linuksowy job CI.
`runmefirst.ps1` używa tego samego menedżera komponentów w Pythonie w natywnym
środowisku Windows. Poszczególne skrypty `scripts/ensure_*.sh` pozostają
dostępne jako wyspecjalizowane wrappery zachowujące zgodność w systemach
uniksowych, ale standardowym punktem wejścia jest centralny skrypt
aktualizujący.

## Zależności źródłowe

| Komponent | Plik wersji | Katalog utrzymywany przez projekt | Zastosowanie |
|-----------|-------------|--------------------------------------|---------------|
| jhbase | `jhbase_version.conf` | `jhbase/` | Biblioteka podstaw planu narzędzi w C (UTF-8, JSON, dokładne liczby, writer); definiuje `hal_status_t` i `COUNTOF` dla każdego buildu HAL, a jej `third_party/*_version.conf` są jedynymi pinami utf8proc, Unity, cppcheck, PMD i toolchainu RISC-V |
| utf8proc | `jhbase/third_party/utf8proc_version.conf` | `utf8proc/` | Opcjonalna normalizacja Unicode i właściwości znaków w jhbase; poza jego czystym checkoutem |
| libyaml | `libyaml_version.conf` | `libyaml/` | Odczytuje workflow GitHub Actions w testach hosta |
| tomlc17 | `tomlc17_version.conf` | `tomlc17/` | Odczytuje decyzje o podatnościach dla skanerów i testów hosta |
| PCRE2 | `pcre2_version.conf` | `pcre2/` | Regex dla hostowego walidatora schematów `jh`; statyczne PCRE2-8 bez JIT |
| BearSSL | `bearssl_version.conf` | `BearSSL/` | Silnik TLS używany w kompilacjach dla hosta, RP i STM32 |
| cJSON | `cjson_version.conf` | `cJSON/` | Parser JSON i pomocnicze API |
| LodePNG | `lodepng_version.conf` | `lodepng/` | Kodek PNG operujący na pamięci |
| TJpg_Decoder | `jpeg_version.conf` | `TJpg_Decoder/` | Mały rdzeń dekompresji JPEG dla wyjścia RGB565 |
| FatFs | `fatfs_version.conf` | `FatFs/` | Rdzeń systemu plików FAT dla wspólnej obsługi kart SD |
| Unity | `jhbase/third_party/unity_version.conf` | `Unity/` | Framework testów uruchamianych na hoście i targetach |
| lwIP | `lwip_version.conf` | `lwip/` | Stos TCP/IP używany przez integrację CYW43 w JaszczurHAL |
| littlefs | `littlefs_version.conf` | `littlefs/` | Rdzeń systemu plików używany przez wspólny provider, test integracyjny na hoście oraz natywną pamięć masową RP i STM32G474 |
| BTstack | `btstack_version.conf` | `BTstack/` | Stos hosta BLE i Classic używany przez integrację Bluetooth CYW43 |
| Kodek SBC Bluedroid | pin BTstack | `BTstack/3rd-party/bluedroid/` | Dekoder SBC na licencji Apache-2.0 dla A2DP Sink; encoder jest używany tylko przez fixture hostowe |
| cyw43-driver | `cyw43_driver_version.conf` | dołączony w `src/hal/network/cyw43/vendor/` | Stos WiFi i Bluetooth dla układów CYW43xx razem z redystrybuowanym firmware radia |
| Sterownik Semtech SX126x | `sx126x_driver_version.conf` | `sx126x_driver/` | Przenośny sterownik poleceń SX1261/SX1262 dla implementacji LoRa |
| FreeRTOS-Kernel | `freertos_core_version.conf` | `FreeRTOS-Kernel/` | Jądro FreeRTOS dla natywnego RP SMP i STM32G474 |
| Pico SDK | `pico_sdk_version.conf` | `pico-sdk/` | Natywne SDK dla RP2040/RP2350 |
| ESP-IDF | `esp_idf_version.conf` | `esp-idf/` | Natywne SDK dla rodziny ESP32 i narzędzia do przygotowania środowiska |
| picotool | `picotool_version.conf` | `picotool/` | Źródła natywnego narzędzia RP do wgrywania i odczytu metadanych |
| cppcheck | `jhbase/third_party/cppcheck_version.conf` | `../.build/component-tools/cppcheck/` | Źródła analizatora statycznego i addonu MISRA używanych przez bramki cppcheck |
| CMake (najstarszy obsługiwany) | `jhbase/third_party/cmake_minimum_version.conf` | `../.build/component-tools/cmake-minimum/` | Oficjalne wydanie Kitware w wersji minimum deklarowanej przez każde `cmake_minimum_required`; etapy bramki `host` i `library-*` budują nim (Linux) |

Integracja CMake w HAL wybiera `utf8proc/` przy `JHBASE_UNICODE=ON`.
Jawne `JHBASE_UTF8PROC_DIR` zmienia tę ścieżkę. Checkout przygotowuje
`scripts/ensure_utf8proc.sh`; CMake tylko go sprawdza.

Wrappery integracyjne BearSSL, cJSON, LodePNG, JPEG i FatFs należące do
JaszczurHAL, a także konfiguracja portu lwIP, pozostają w odpowiednich
katalogach `src/hal/network/`, `src/hal/codecs/` i `src/hal/storage/`. Integracja
Unity należy do infrastruktury testowej. W tym katalogu zarządzane są natomiast
drzewa źródeł projektów zewnętrznych. Każdy przypięty checkout musi być czystym
katalogiem roboczym z dokładnie wskazanym commitem: tryb `verify-only` odrzuca
zmiany lokalne oraz pliki nieśledzone i ignorowane przez Git, także w submodułach.
Odczytuje rzeczywiste pliki i porównuje ich hashe blobów Git z pinem, więc
`assume-unchanged` i `skip-worktree` nie ukrywają zmian. Obsługuje
checkouty z CRLF wybrane przez atrybuty Git `text`/`eol` i ustawienia
`core.autocrlf`/`core.eol`; nie uruchamia filtrów Git clean/process ani nie odświeża
indeksu. Zainicjowane submoduły sprawdza rekurencyjnie względem przypiętych
commitów i adresów repozytoriów. Niezainicjowane, nieużywane katalogi submodułów
muszą pozostać puste.
Gdy zarządzane źródła dopuszczają lokalne zmiany, natywny instalator
zapisuje stan Git świeżego checkoutu. Zmiana pinu może usunąć poprzedni
checkout po weryfikacji. Jeśli poprzedni checkout powstał przed
wprowadzeniem tego zapisu lub zawiera lokalne obiekty Git, jego kopia
zostaje w `third_party/.jh-component-state/`. Instalator wypisuje jej
ścieżkę, rozmiar i polecenie, które ją usuwa.

Skrypty przygotowania Linuksa i Windows domyślnie używają `jh components ensure`.
Najpierw przygotowują jhbase, utf8proc i PCRE2, żeby zbudować narzędzie `jh`.
ESP-IDF można przygotować przez `jh esp setup --root <JaszczurHAL>`.
Wspólne receptury instalują cppcheck, PMD, toolchain RISC-V,
minimalny CMake i ccache w `.build/component-tools/`.
Ustaw tę samą bezwzględną ścieżkę w `JHBASE_TOOLS_ROOT` dla HAL i
samodzielnego jhbase, aby oba korzystały z jednej instalacji narzędzi.
Katalog musi leżeć poza zarządzanym checkoutem `third_party/jhbase`.
Po aktualizacji istniejącego checkoutu uruchom ponownie skrypt
przygotowania. `JH_WITH_INSTALLER=OFF` wybiera poprzedni tryb instalacji.

CMake przechowuje źródła zależności natywnego instalatora według commitów
w `.build/installer-sources/`. Istniejące katalogi buildów CMake mogą
odwoływać się do źródeł konkretnego commita podczas ponownej konfiguracji
lub kompilacji.

Skrypty cJSON, LodePNG, TJpg_Decoder, Unity i SX126x dodatkowo
przywracają taki checkout w trybie normalnym. Sprawdzany
jest również adres repozytorium źródłowego, w tym repozytoriów BearSSL, LodePNG,
FatFs i Unity utrzymywanych przez projekt. `jaszczurtd/ff16` jest forkiem
archiwum ChaN R0.16 z poprawkami CVE-2026-6682 i CVE-2026-6686 i zastępuje
zawodny mechanizm pobierania z `elm-chan.org`.

Z jednej kopii littlefs korzystają wspólny provider systemu plików,
konfiguracje CMake natywnych targetów RP i STM32G474 oraz osobny test
integracyjny na hoście, wykorzystujący pamięć flash w RAM-ie. Backend danego
targetu dostarcza jedynie geometrię pamięci flash oraz operacje odczytu,
programowania, kasowania i synchronizacji ze sprawdzaniem błędów.

Kopia źródeł Semtech jest utrzymywana bez lokalnych zmian i dokładnie na
commicie `v2.5.0`. Plik
`LICENSE.SX126X` zawiera przechowywaną w repozytorium kopię licencji Clear BSD.
Integracja LoRa na etapie 1 używa wyłącznie `sx126x.c` i
`sx126x_driver_version.c`; opcjonalne źródła LR-FHSS i BPSK pozostają wyłączone
do czasu osobnego przeglądu.

Import CYW43 jako jedyny nie jest pobierany. Źródła sterownika, obrazy
firmware układów CYW43xx i pliki shared-bus Bluetooth leżą w
`src/hal/network/cyw43/vendor/`, bo firmware to redystrybuowany plik
binarny, który kompilacje RP2040 i STM32G474 muszą wkompilować bajt
w bajt. Zamiast kopii repozytorium mamy tu `cyw43_driver_version.conf`
z wersją źródła i `vendor/SHA256SUMS` ze skrótem każdego pliku;
`test_cyw43_dependency_boundary` sprawdza jedno i drugie, a plik spoza
manifestu odrzuca. Razem z importem przychodzą dwie alternatywne licencje
i to, która obowiązuje, zależy od platformy docelowej: zgoda George
Robotics ogranicza się do zastosowań osobistych i niekomercyjnych, a zgoda
Raspberry Pi w `src/hal/network/cyw43/LICENSE.RP` obejmuje wyłącznie układy
tego producenta, więc nie sięga kompilacji STM32G474. Obie są zapisane
w SBOM.

Submoduły Pico SDK wymagane przez natywne kompilacje wymieniono w
`PICO_SDK_SUBMODULES` w pliku `pico_sdk_version.conf`. JaszczurHAL celowo używa
osobnej kopii `lwip/` w wersji ustalonej przez projekt zamiast submodułu lwIP
z SDK.
BTstack jest kompilowany bezpośrednio z dokładnej rewizji utrzymywanego przez
projekt forka `jaszczurtd/btstack`, zapisanej w `btstack_version.conf`;
JaszczurHAL nie nakłada lokalnych patchy na źródła podczas konfiguracji.
Dołączone źródła kodeka SBC Bluedroid zachowują informacje o licencji
Apache-2.0. Jej kopia znajduje się w `LICENSE.BLUEDROID-SBC`, a kodek ma osobny
wpis w SBOM.

Zewnętrzne kopie FreeRTOS i Pico SDK można wskazać za pomocą udokumentowanych
zmiennych `JH_FREERTOS_KERNEL_DIR`, `JH_PICO_SDK_DIR` oraz opcji ścieżek w
skryptach pomocniczych. Takie katalogi zarządzane przez użytkownika są
sprawdzane pod względem origin, rewizji i zawartości, ale nigdy zastępowane
ani czyszczone.

ESP-IDF korzysta z dokładnie wskazanego commitu wydania i jest pobierany na
żądanie przez `scripts/ensure_esp_idf.sh --enable`. Rekurencyjne submoduły są
częścią sprawdzanego zestawu źródeł. To samo polecenie można bezpiecznie uruchamiać
wielokrotnie: uruchamia oficjalny instalator ESP-IDF dla `ESP_IDF_TARGETS`,
a następnie sprawdza toolchain i środowisko Pythona. `JH_ESP_IDF_DIR` lub
`--dir` pozwala wskazać i zweryfikować zewnętrzną kopię bez jej zastępowania.
W każdym terminalu, w którym narzędzia ESP-IDF są używane bezpośrednio, należy
wykonać `source third_party/esp-idf/export.sh`.

Manager i skrypt buildu kierują bytecode Pythona do `.build/python-cache`
(albo jawnie ustawionego `PYTHONPYCACHEPREFIX`), zamiast zapisywać go w SDK.
Weryfikacja wyłącza zapis bytecode. Zwykłe przygotowanie zarządzanego checkoutu
ESP-IDF usuwa stare, nieśledzone pliki cache CPythona z `__pycache__`, jeśli
ich źródło Python jest śledzone w Gicie; obejmuje to zainicjowane submoduły.
Pozostawia inne pliki i lokalne edycje źródeł, które nadal zatrzymują weryfikację.
Tryb verify-only i zewnętrzne checkouty pozostają tylko do odczytu.

Skrypt buildu produkcyjnego przyjmuje katalog projektu, wyznacza
target `esp32s3` i płytkę `waveshare-esp32-s3-zero`, przygotowuje środowisko SDK
w ustalonej wersji i sprawdza wszystkie wymagania buildu:

```bash
scripts/jh esp build --root . \
  --project tests/fixtures/esp32s3_phase3 \
  --target esp32s3 --board waveshare-esp32-s3-zero --clean
```

Jest to projekt testowy służący do sprawdzania kompilacji i linkowania, używany
przez CI oraz lokalną kontrolę. Sprawdza pełny graf funkcji dostarczanych dla
ESP32-S3 i powstające artefakty, ale nie potwierdza ich działania na sprzęcie.

Skrypt generuje domyślne `sdkconfig` na podstawie parametrów pamięci flash i
PSRAM płytki, używa wspólnego punktu wejścia `app_main()` oraz wygenerowanego
grafu komponentów ESP-IDF wyznaczonego po rozwiązaniu zależności aktywnych
funkcji. Odrzuca funkcje spoza listy dozwolonej dla targetu i tworzy manifest
`jh_esp_idf_artifacts.json`. Ścieżki manifestu są względne wobec katalogu
builda; wyjątkiem jest bezwzględna ścieżka skryptu `ESPTOOL_WRAPPER`, jeśli
build go użył. Manifest zapisuje każdy obraz flash wraz z
offsetem, rozmiarem i SHA-256, profil tabeli partycji, skrót końcowego
`sdkconfig`, dokładny commit ESP-IDF oraz rzeczywiste pochodzenie kompilatora,
CMake, Ninja, Pythona, esptool i rejestru narzędzi ESP-IDF. Domyślny katalog
wyjściowy to `<project>/.build/esp-idf/<target>/<board>/`; `--output` może wybrać
inny katalog poniżej `.build` projektu lub repozytorium.

Projekty, konfiguracje testowe i CI kompilują się przez `jh esp build`, a
`jh esp flash` wgrywa firmware na płytkę. `scripts/build_esp_idf.py flash`
pozostaje dla dotychczasowych skryptów i uruchamia `jh esp flash`. ESP32-S3
obejmuje bazowe implementacje systemu,
synchronizacji, GPIO, ADC, portu szeregowego, prostego PWM i timera. Graf
komponentów wyznaczony na podstawie aktywnych funkcji dodaje UART, I2C w roli
kontrolera lub targetu, SPI, PWM_FREQ, RMT/RGB, PCNT, konfigurację ochrony stosu,
natywną łączność i usługi oraz opcjonalne kierowanie pracy do APP_TASK1.

`security/esp_idf_tools.json` jest sprawdzonym zapisem środowiska narzędzi
wybranego na podstawie plików wersji. Zawiera sześć narzędzi binarnych lub
zasobów danych oraz jedenaście narzędzi Pythona firmy Espressif, zadeklarowanych
w podstawowych wymaganiach ESP-IDF. Dla każdego podaje dokładną wersję, projekt
źródłowy i znormalizowaną licencję SPDX. Generator SBOM korzysta z tego pliku
bezpośrednio; wpisy nie są powielane w `security/third_party.json`.

## Budowane narzędzia i toolchainy

PMD 7.26.0, przypięty w `pmd_version.conf` jhbase, jest instalowany
w `.build/component-tools/pmd/` ze zweryfikowanego archiwum
binarnego ZIP. Menedżer komponentów sprawdza skrót archiwum, pełny wykaz
rozpakowanych plików i wersję podawaną przez PMD. Jedynym wymaganiem po stronie
hosta jest systemowy runtime Java; `runmefirst.sh` instaluje
`default-jre-headless`.
Plik `config/tooling/cpd.json` określa zakres źródeł i progi dla
`jh cpd gate` w bramce oraz samodzielnego `scripts/run_cpd.py`.

Źródła picotool znajdują się w `third_party/picotool`, a wszystkie artefakty
buildu i plik wykonywalny trafiają do:

```text
.build/tools/picotool/
```

cppcheck, przypięty w `cppcheck_version.conf` jhbase, jest budowany w
`.build/component-tools/cppcheck/`. Jego `bin/` zawiera plik wykonywalny i `cfg/`,
`addons/` i `platforms/`. Bramki uruchamiają go przez `scripts/cppcheck.sh`,
który odrzuca build niezgodny z pinem.

Target `rp2350-riscv` używa gotowego toolchainu w wersji określonej przez
`riscv_toolchain_version.conf` z jhbase, instalowanego jako:

```text
.build/component-tools/riscv-toolchain/bin/riscv32-unknown-elf-gcc
```

Identyfikator wydania i pełny wykaz rozpakowanych plików są zapisane w
ignorowanym katalogu instalacji. Dzięki temu skrypt aktualizujący może zastąpić
nieaktualną lub zmienioną zawartość. Plik wersji wskazuje zweryfikowane pliki
dystrybucyjne dla Linuksa x86-64/AArch64 oraz archiwum ZIP dla natywnego
środowiska Windows na AMD64.
Natywne targety ARM nadal używają `arm-none-eabi` i nie korzystają z tego
toolchainu RISC-V. Podbicie tego pinu w jhbase musi pasować do przypiętego tu
Pico SDK: `tests/test_rp_sdk_support.cmake` sprawdza, czy SDK wykrywa przypięty
triple i czy kompilator przyjmuje któryś z zestawów flag Zcmp testowanych
przez SDK. jhbase przypina też toolchain Xtensa dla swojego profilu ESP32-S3.
HAL bierze kompilator Xtensa z ESP-IDF, a `tests/check_component_contracts.cmake`
sprawdza, czy pin jhbase wskazuje to samo wydanie i te same sumy SHA-256 co
manifest narzędzi ESP-IDF.

Wersje archiwów dla natywnego środowiska Windows określa
`windows_tools_version.conf`. `runmefirst.ps1` umieszcza instalacje Pythona,
CMake, Ninja, GNU Arm, OpenOCD, picotool i narzędzi RISC-V utrzymywane przez
projekt w lokalnym katalogu głównym użytkownika o krótkiej ścieżce oraz zapisuje
ustalone ścieżki do plików wykonywalnych w `resolved-tools.json`.

Linuksowe skanery etapu bezpieczeństwa są przypięte z adresami i SHA-256:
`osv-scanner` w `osv_scanner_version.conf` (binarki dla x86-64 i AArch64),
a `cve-bin-tool` w `cve_bin_tool_version.conf` (archiwum źródeł commita upstream; zależności
rozwiązuje pip). `scripts/install_host_tools.sh` instaluje je po sprawdzeniu
skrótu, `osv-scanner` do `/usr/local/bin`, a `cve-bin-tool` przez pipx do
`~/.local/bin`. Jego `--check` i `scripts/check_vulnerabilities.sh` uruchamiają
je stamtąd, niezależnie od zawartości `PATH`, i odrzucają inne wersje.
Dla `cve-bin-tool` sprawdzają także skrót archiwum źródeł zapisany przez pip
w metadanych instalacji; sam numer wersji nie potwierdza przypiętego commita.

Metrix++, z którego korzysta etap `complexity`, jest przypięty tak samo
w `metrixpp_version.conf` (archiwum źródeł commita upstream). Instalator
umieszcza go przez pipx w `~/.local/bin`, a etap odrzuca instalację z inną
wersją lub innym skrótem archiwum źródeł.

picotool wymaga `libusb-1.0-0-dev` i `pkg-config`, aby uzyskać dostęp do USB.
Jest budowany z Pico SDK w ustalonej wersji i używa zawartego w SDK submodułu
Mbed TLS do obliczania skrótów oraz podpisywania obrazów RP2350. W Linuksie i
Windows weryfikacja wymaga dostępności poleceń `load`, `verify` i `reboot`.
Instalacja w Linuksie jest przebudowywana, jeśli pojawienie się obsługi libusb
lub Mbed TLS z SDK oznacza, że dotychczasowy build nie ma możliwości USB albo
`seal`; sama zgodność wersji nie jest wtedy uznawana za wystarczającą.
