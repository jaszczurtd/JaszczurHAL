# Praca z projektem firmware

*Dostępne również [po angielsku](../en/FwProjectWorkflow.md).*

Ten rozdział opisuje tworzenie, konfigurowanie, kompilowanie i wgrywanie projektów firmware korzystających z JaszczurHAL. Te same zasady obowiązują w projektach użytkownika i przykładach z repozytorium. Omówiono nagłówek projektu z listą platform i wariantów, manifest przechowywany w Git, wybór platformy i płytki, dodawanie źródeł, pliki generowane oraz rozdzielenie pamięci podręcznej CMake między konfiguracjami.

Opis poleceń CLI i kontroli urządzenia przed wgrywaniem znajdziesz w [instrukcji narzędzia JaszczurHAL dla VS Code](../../vscode/README.pl.md). Pola deskryptorów i generowane metadane opisują [profile platform i płytek](boards_profiles_howto.md), a aktualizacje przez sieć - [instrukcja OTA](OTAWorkflow.md).

## Układ projektu

Projekt firmware zazwyczaj zawiera:

```text
my-device/
  app.c or app.cpp
  hal_project_config.h
  .vscode/
    jaszczurhal.project.json
    settings.json
    tasks.json
    launch.json
    keybindings.reference.json
    extensions.json
```

Plik `extensions.json` zawiera listę zalecanych rozszerzeń, od których zależą
pliki projektu:
`ms-vscode.cpptools` do IntelliSense, `ms-vscode.cmake-tools` do ustawień
`cmake.*` projektu CMake firmware'u,
`marus25.cortex-debug` do konfiguracji debugowania w `launch.json` oraz
`ms-vscode.vscode-serial-monitor` używane razem z akcjami monitora
`jh-vscode`.
VS Code proponuje instalację brakujących pozycji przy otwarciu folderu.

Po wyborze płytki albo montażu zadanie `Project: Select board` odświeża
bazę poleceń kompilacji IntelliSense dla podstawowej konfiguracji. Tak samo
działa wybór z menu graficznego. Jeśli odświeżanie się nie uda, wybór
pozostaje zapisany. Automatyczne odświeżanie pomija plik
`.vscode/c_cpp_properties.json`, gdy od ostatniego odświeżenia cokolwiek się
w nim zmieniło. Sprawdź ostrzeżenie przed ponowieniem operacji przez
`Project: Refresh IntelliSense`. To zadanie zastępuje plik, nawet jeśli
zawiera własne ustawienia.

W `settings.json`
pole `C_Cpp.default.configurationProvider` jest puste, więc CMake Tools nie
podmienia tej bazy konfiguracją `CMakeLists.txt`, który skonfigurował na
własną rękę, na przykład projektu testów hostowych. Do pierwszego odświeżenia
obowiązuje `C_Cpp.default.compileCommands`. Katalog `.build` widać
w eksploratorze, ale wyszukiwanie go pomija. `C_Cpp.files.exclude` wyłącza
go też z bazy symboli rozszerzenia C/C++, która inaczej indeksowałaby każdy
katalog buildu i stale rosła.

Wygenerowane pliki `launch.json` wskazują skrypty interfejsu i układu docelowego OpenOCD. W Windows uruchom `jh-vscode debug-tools --project <path> --json`, a następnie w ustawieniach użytkownika Cortex-Debug podaj wskazany plik wykonywalny OpenOCD i katalog narzędzi Arm. Rozszerzenie znajdzie w nim GDB. Ścieżki właściwe dla danego komputera nie są zapisywane w plikach projektu przechowywanych w Git.

W systemach Linux opartych na Debianie lub Ubuntu skrypt `runmefirst.sh` instaluje `gdb-multiarch`, a wygenerowana konfiguracja wybiera go przez `cortex-debug.gdbPath.linux`. Profil STM32G474 używa `board/st_nucleo_g4.cfg` z opcją connect-under-reset. Pozwala to wbudowanemu ST-Linkowi przejąć kontrolę nad działającym układem przed połączeniem GDB.

Dla RP i STM32 ustaw `toolchain: "cmake"` oraz `cmake.sourceDir` na dispatcher HAL `${jhRoot}/cmake/jh_firmware_project` (`${jhRoot}` to checkout HAL, z którego działa `jh-vscode`). Katalog aplikacji wskazuje `JH_PROJECT_DIR`. Dla ESP32 i ESP32-S3 wybierz `toolchain: "esp-idf"`; skrypt kompilacji i ścieżka manifestu plików wynikowych pochodzą wtedy z rejestru platform. Wspólne narzędzie uruchamia właściwy system kompilacji, więc projekt nie potrzebuje własnej konfiguracji CMake.

Wygeneruj działający samodzielny projekt poleceniem:

```bash
JaszczurHAL/scripts/jh ide create-example --root JaszczurHAL \
  --output my-device --target rp2040 --board pico
```

Wygenerowany `tasks.json` udostępnia wybór płytki w GUI lub terminalu, wykrywanie urządzeń OTA, wgrywanie oraz zadanie `Project: Sync board picker`. Zadanie synchronizacji uruchamia się przy `folderOpen`: odczytuje rejestr płytek JaszczurHAL i zmienia zapisane opcje GUI tylko wtedy, gdy wymagają aktualizacji. Tworzy lub naprawia także profile debugowania RP2040, RP2350 ARM i STM32G474/ST-Link w `launch.json`, korzystając z pliku ELF wskazanego w manifeście. Konfiguracje dodane przez użytkownika pozostają bez zmian. VS Code wymaga zaufanego obszaru roboczego i może poprosić o jednorazową zgodę na automatyczne zadania.

Zadanie terminala `Project: Select board` odczytuje rejestr przy każdym uruchomieniu. Wygenerowane zadania korzystają z ustawienia `jaszczurhal.vscodeEntry` w systemach Unix i zastępującego je `jaszczurhal.vscodeEntryWindows` w Windows. Ustawienia wskazują umieszczone obok siebie skrypty `jh-vscode` i `jh-vscode.cmd`, które uruchamiają to samo natywne polecenie `jh vscode`.

Aby sprawdzić lub odtworzyć pliki generowane przechowywane w repozytorium, w tym wspólne fragmenty konfiguracji i generowane pliki VS Code przykładów, uruchom:

```bash
scripts/jh generate all --root . --check
scripts/jh generate all --root . --write
```

Zalecane rozszerzenia można sprawdzić bez zmiany profilu VS Code:

```bash
scripts/jh ide extensions --root .
```

Opcja `--install` wymaga potwierdzenia przed instalacją brakujących rozszerzeń. W automatyzacji można użyć `--install --yes`, o ile wcześniej uzyskano zgodę na instalację.

## Podstawowe pojęcia

- **Katalog projektu**: ścieżka przekazywana do `--project`, zwykle zapisana jako `JH_PROJECT_DIR`.
- **Nagłówek projektu**: `hal_project_config.h`, cała konfiguracja HAL projektu: funkcje, wartości odczytywane przez kompilację, platformy i warianty.
- **Manifest**: plik `.vscode/jaszczurhal.project.json` przechowywany w Git, z ustawieniami narzędzi: ścieżkami, platformą, płytką, wgrywaniem, OTA, tożsamością USB i hookami.
- **Wariant**: nazwana konfiguracja kompilacji zadeklarowana w nagłówku projektu; dodaje własne definicje do konfiguracji bazowej.
- **Stan lokalny**: ignorowany przez Git plik `.vscode/jaszczurhal.local.json`, zawierający wybrane lokalnie platformę, płytkę i port szeregowy oraz sumę kontrolną ostatnio wygenerowanego `c_cpp_properties.json`.
- **Platforma docelowa (target)**: stały identyfikator konfiguracji kompilacji: `rp2040`, `rp2350-arm`, `rp2350-riscv`, `stm32g474`, `esp32`, `esp32s3` lub `mock`.
- **Płytka (board)**: stały identyfikator profilu sprzętu, np. `pico`, `picow`, `pico2`, `pico2w`, `rp2040-zero`, `rp2040-plus-4mb`, `rp2350-plus-4mb`, `rp2350-zero`, `nucleo-g474re`, `esp32-devkitc-v4` lub `waveshare-esp32-s3-zero`.
- **Rejestr płytek**: generowane dane dla narzędzi w `boards/targets/*.json`, `boards/profiles/*.json` i `boards/capabilities.json`.
- **`JH_TARGET` / `JH_BOARD`**: wartości w pamięci podręcznej CMake ustalane przed importem SDK i narzędzi kompilacji.
- **`HAL_TARGET_*`**: makro wybierające implementację HAL podczas kompilacji, generowane lub ustalane na podstawie wybranej platformy.

<a id="rozwiązywanie-targetu-i-konfiguracji"></a>

<a id="wybór-targetu-i-konfiguracji"></a>

## Wybór platformy i konfiguracji

Platforma jest wybierana według następujących priorytetów, od najwyższego:

1. `--target`;
2. `.vscode/jaszczurhal.local.json`;
3. pole `target` w manifeście;
4. `rp2040`.

Gdy nagłówek deklaruje platformy, wybrana platforma musi być jedną z nich;
w przeciwnym razie kompilacja kończy się błędem `[JH-CFG-TARGET]` (zobacz
[platformy i warianty](#platformy-i-warianty)).

Płytkę dla tej platformy wskazuje pierwsze z poniższych źródeł, które ją podaje:

1. `--board`;
2. `.vscode/jaszczurhal.local.json`;
3. `targetProfiles.<target>.board`;
4. pole `board` w manifeście;
5. domyślna płytka platformy w rejestrze.

Płytka, której nie ma w rejestrze żadnej platformy, przerywa polecenie
z diagnostyką `[JH-CFG-BOARD]`; tak samo kończy się podanie w `--board` płytki
innej platformy. Manifest jest sprawdzany w całości: jego pole `board` musi
należeć do platformy z pola `target`, a każde `targetProfiles.<target>.board`
do swojej platformy, nawet gdy wybrano inną płytkę. Płytka innej platformy
zapisana w stanie lokalnym oraz pole `board` manifestu przy innej aktywnej
platformie są pomijane, więc `--target` zmienia platformę bez edycji manifestu.

`select-board` zapisuje wybór dopiero wtedy, gdy da się go rozwiązać. Bez
`--board` zapisuje samą platformę, a płytkę wskazują wtedy `targetProfiles`
i domyślna płytka z rejestru. Polecenie zastępuje zepsuty wybór lokalny, ale
błąd w manifeście trzeba poprawić w samym manifeście.

<a id="projekty-z-device-tree"></a>

### Projekty z device_tree.json

Projekt z [`device_tree.json`](device_tree_format.md) zamiast platformy
i płytki wybiera jeden ze swoich montaży, a montaż ustala obie te rzeczy.
Montaż wskazuje pierwsze z poniższych źródeł:

1. `--assembly` albo `--target` jako filtr, który może wybrać jedyny montaż
   tej platformy;
2. pole `assembly` w `.vscode/jaszczurhal.local.json`, pomijane, gdy należy
   do innej platformy niż `--target`;
3. pole `assembly` w manifeście;
4. jedyny montaż w pliku.

Przy kilku montażach i braku wyboru polecenie zatrzymuje się i podaje ich
listę. Nieznany montaż albo montaż innej platformy niż `--target` również
kończy polecenie (`[JH-HW-ASSEMBLY]`). Selektory ścieżki płytek są odrzucane
z diagnostyką `[JH-HW-BOARD]`: `--board`, pola `target`, `board`
i `targetProfiles.<target>.board` w manifeście, `JH_BOARD` albo `JH_ASSEMBLY`
w pamięci podręcznej CMake manifestu oraz platforma lub płytka zapisana
w stanie lokalnym, o ile polecenie samo nie podaje `--assembly` ani
`--target`. Pozostałe ustawienia `targetProfiles.<target>` nadal działają dla
tej platformy. CMake dostaje `JH_ASSEMBLY` zamiast `JH_BOARD`.

`select-board` wypisuje montaże, przyjmuje wybór przez `--assembly`,
`--selection` albo `--interactive` i zapisuje w stanie lokalnym tylko klucz
montażu, usuwając pozostawioną tam platformę i płytkę. Taką pozostałość
usuwa też `Project: Sync board picker` uruchamiany przy otwarciu katalogu;
pozostałe wpisy, na przykład port, zostają. `--assembly` albo pole
`assembly` manifestu bez `device_tree.json` kończy się błędem
`[JH-HW-ASSEMBLY]`; montaż pozostawiony w stanie lokalnym po usunięciu pliku
jest pomijany.

`check-hardware` rozwiązuje każdy montaż tak jak build i podaje linię oraz
kolumnę każdego problemu w `device_tree.json`. W VS Code zadanie
`Project: Check device tree` uruchamia je w tle i powtarza po każdym zapisie,
więc panel Problems pokazuje błędy jeszcze przed buildem. Panel Run and Debug
ma osobny profil dla każdego montażu i wariantu debugowanego targetu, który
buduje i ładuje dokładnie tę konfigurację; zobacz
[Generowane zadania VS Code](../../vscode/README.pl.md#generowane-zadania-vs-code).

Następnie ustawienia są łączone w poniższej kolejności. Wartości z późniejszych pozycji zastępują wcześniejsze:

1. domyślne wartości rejestru targetu i płytki;
2. bazowy manifest;
3. aktywna nakładka `targetProfiles.<target>`;
4. ustalone wartości `JH_TARGET` i `JH_BOARD` (przy device tree `JH_ASSEMBLY`);
5. opcje właściwe dla danej akcji, takie jak `--port`, `--host`, `--verbose` i
   `--allow-unverified-port`.

Plik `.vscode/settings.json` zawiera ścieżki i ustawienia edytora. Tożsamość projektu, katalogi kompilacji, dodatkowe ścieżki źródeł, profile platform, pliki wynikowe i ustawienia OTA zapisuj w manifeście, a konfigurację HAL w `hal_project_config.h`. W samodzielnych projektach tworzonych przez `jh ide create-example` początkowe ustawienia wspólnej konfiguracji są dodatkowo kopiowane do `cmake.configureSettings`. Dzięki temu CMake Tools może skonfigurować projekt bez wywoływania `jh-vscode`.

Przed diagnozowaniem problemów z kompilacją lub wgrywaniem sprawdź pełną konfigurację po połączeniu wszystkich źródeł ustawień:

```bash
../JaszczurHAL/vscode/entry/jh-vscode \
  config-dump --project "$PWD"
```

Wynik zawiera obiekt `featureResolution` z polami `registryDigest`, `requestedFeatures`, `resolvedFeatures`, `resolvedFeaturesDigest` i `provenance`. Ostatnie pole wskazuje pochodzenie każdego żądanego ustawienia. Wynik uwzględnia aktywny profil platformy, wariant i wszystkie nakładki manifestu.

<a id="macierz-targetów"></a>

## Obsługiwane platformy

| Target | ISA | Domyślna płytka | Format firmware'u | Wgrywanie |
|---|---|---|---|---|
| `rp2040` | Cortex-M0+ | `pico` | ELF/BIN/HEX/UF2/MAP | weryfikacja tożsamości przez CDC, następnie BOOTSEL; albo bezpośredni BOOTSEL |
| `rp2350-arm` | Cortex-M33 | `pico2` | ELF/BIN/HEX/UF2/MAP | weryfikacja tożsamości przez CDC, następnie BOOTSEL; albo bezpośredni BOOTSEL |
| `rp2350-riscv` | Hazard3 RISC-V | `pico2` | ELF/BIN/HEX/UF2/MAP | weryfikacja tożsamości przez CDC, następnie BOOTSEL; albo bezpośredni BOOTSEL |
| `stm32g474` | Cortex-M4F | `nucleo-g474re` | ELF/BIN/HEX/MAP | OpenOCD |
| `esp32` | dwurdzeniowy Xtensa LX6 | `esp32-devkitc-v4` | ELF/MAP plus obrazy BIN bootloadera, tabeli partycji i aplikacji | flashowanie ESP-IDF przez zweryfikowany mostek USB-UART |
| `esp32s3` | dwurdzeniowy Xtensa LX7 | `waveshare-esp32-s3-zero` | ELF/MAP plus obrazy BIN bootloadera, tabeli partycji i aplikacji | flashowanie ESP-IDF przez zweryfikowany interfejs USB Serial/JTAG |
| `mock` | host | `host-mock` | plik wykonywalny/biblioteka hosta | brak |

Rejestr płytek sprawdza zgodność płytki z platformą. Dostarcza również informacje z pola `provider`, parametry fizycznej pamięci flash i PSRAM, zakres GPIO, komponenty i możliwości płytki, identyfikator programatora oraz domyślne ustawienia wgrywania. Nieznana para platforma-płytka powoduje błąd jeszcze przed uruchomieniem kompilatora.

## Minimalny manifest

```json
{
  "project": "my-device",
  "module": "tracker",
  "toolchain": "cmake",
  "target": "rp2040",
  "board": "pico",
  "buildDir": "${project}/.build",
  "cmakeBuildDir": "${buildDir}/cmake",
  "cmake": {
    "sourceDir": "${jhRoot}/cmake/jh_firmware_project",
    "cache": {
      "JH_PROJECT_DIR": "${project}",
      "JH_MODULE_NAME": "tracker"
    }
  },
  "identity": {
    "enabled": true,
    "usbManufacturer": "Jaszczur",
    "usbProduct": "My Device",
    "byIdHint": "My_Device"
  }
}
```

Domyślnym generatorem kompilacji jest Ninja. Inny generator ustaw w
`cmake.generator`. Narzędzie włącza generowanie bazy poleceń kompilacji.
W buildach firmware opartych na CMake polecenie `jh compile` wybiera
`Python3_EXECUTABLE` z opcji `--python`, zmiennej `JH_COMPONENT_PYTHON`
lub z `PATH`, w tej kolejności. Domyślna nazwa programu to `python3`
w systemach Unix i `python` w Windows. Z wybranego interpretera korzysta
konfiguracja FreeRTOS na STM32 oraz generator GATT BTstack. W natywnym
środowisku Windows katalog roboczy CMake
znajduje się pod krótką ścieżką zapisaną przez `runmefirst.ps1`. Pole
`buildDir` w manifeście nadal wskazuje stałą lokalizację plików wynikowych
i `compile_commands.json`.

Wspólne ustawienia zapisuj w bazowym manifeście, a różnice między platformami - w niewielkich nakładkach:

```json
{
  "targetProfiles": {
    "rp2350-arm": {
      "board": "pico2w"
    },
    "stm32g474": {
      "board": "nucleo-g474re"
    }
  }
}
```

Wybór ustalony na podstawie rejestru jest zawsze zapisywany w końcowych wartościach `JH_TARGET` i `JH_BOARD`.

Manifest zawiera wyłącznie ustawienia narzędzi. `jh-vscode` i linter rejestru funkcji
odrzucają z diagnostyką `[JH-CFG-MANIFEST]` usunięte pola `variants`
i `example` oraz następujące klucze w `cmake.cache` lub
`targetProfiles.<target>.cmake.cache`: `JH_EXTRA_DEFINES`, `EXTRA_HAL_DEFINES`,
`JH_PROJECT_SOURCES`, `JH_VARIANT` i dowolne `HAL_ENABLE_*` lub
`HAL_DISABLE_*`. Definicję zależną od platformy umieść w nagłówku, pod
warunkiem `#if defined(HAL_TARGET_STM32G474)` lub podobnym.

Dla ESP32-S3 użyj uproszczonego manifestu dostosowanego do ESP-IDF:

```json
{
  "project": "my-device",
  "module": "tracker",
  "toolchain": "esp-idf",
  "target": "esp32s3",
  "board": "waveshare-esp32-s3-zero",
  "buildDir": "${project}/.build/esp32s3"
}
```

Rejestr platform i płytek dostarcza skrypt kompilacji, manifest plików wynikowych, sposób wgrywania, wymagane włączenie FreeRTOS i identyfikator programatora `303a:1001`. Nie powielaj tych informacji w manifeście projektu.

## Dodawanie plików źródłowych projektu

Wspólny projekt CMake kompiluje wszystkie pliki `*.c` i `*.cpp` leżące
bezpośrednio w `JH_PROJECT_DIR`.

```text
tracker/
  app.cpp
  hal_project_config.h
  gps_filter.c
  gps_filter.h
```

Pliki z innych miejsc, w tym z podkatalogów projektu, dołącz przez
`JH_EXTRA_SOURCES`, czyli listę ścieżek względem `JH_PROJECT_DIR` rozdzielonych
średnikami:

```json
{
  "cmake": {
    "cache": {
      "JH_EXTRA_SOURCES": "filters/gps.c;../common/product_identity.cpp"
    }
  }
}
```

Wspólna konfiguracja CMake normalizuje ścieżki i usuwa powtórzone wpisy.
Wszystkie warianty kompilują ten sam zestaw plików. Wariant z inną aplikacją
osłania jej pliki warunkiem, jak opisano w części
[platformy i warianty](#platformy-i-warianty).

Skrypt ESP-IDF wykrywa pliki C, C++ i asemblera w katalogu projektu oraz rekurencyjnie w `src/`. Przy bezpośrednim wywołaniu skryptu można zastąpić wykrywanie listą powtarzanych argumentów `--source <relative-path>`. Wszystkie wskazane pliki muszą znajdować się wewnątrz projektu.

Katalogi nagłówków i gotowe archiwa spoza projektu, na przykład gotową
bibliotekę prywatną, podaj w `JH_EXTRA_INCLUDES` i `JH_LINK_LIBRARIES`, w obu
przypadkach rozdzielając wpisy średnikami. Archiwum jest zbudowane dla
jednego ABI. `${target}` w ścieżce manifestu zamienia się na platformę
wybranego builda, więc jeden wpis obsługuje wszystkie platformy:

```json
{
  "cmake": {
    "cache": {
      "JH_EXTRA_INCLUDES": "${project}/../mylib/include",
      "JH_LINK_LIBRARIES": "${project}/../mylib/build/${target}/libmylib.a"
    }
  }
}
```

`${target}` jest podstawiane dopiero po ustaleniu platformy z montażu,
`--target`, lokalnego wyboru albo manifestu, w polach `buildDir`,
`cmakeBuildDir`, `cmake.sourceDir`, `cmake.cache`, `artifacts`, `upload`,
`ota`, `hooks` i `espIdf`. Wartość, która różni się między platformami
w inny sposób, nadal trafia do `targetProfiles.<target>`.

Te katalogi nagłówków widzi aplikacja, a biblioteka HAL nie. Oba klucze
działają w buildach RP, STM32 i ESP-IDF. Build ESP-IDF zapisuje każde archiwum
wraz z jego SHA-256 w `jh_esp_idf_artifacts.json` i linkuje firmware od nowa,
gdy archiwum się zmieni. Na `JH_EXTRA_SOURCES` build ESP-IDF zatrzymuje się
z błędem zamiast go pomijać, bo jego źródła muszą leżeć w projekcie.

<a id="konfiguracja-funkcji-i-runtime"></a>

## Wybór funkcji i konfiguracji wykonawczej

Flagi funkcji i parametry aplikacji zapisuj w `hal_project_config.h`:

```c
#pragma once

#define HAL_ENABLE_WIFI
#define HAL_ENABLE_MQTT
#define HAL_ENABLE_APP_TASK1
#define APP_DIAGNOSTICS 1

#if defined(HAL_TARGET_STM32G474)
#define HAL_ENABLE_FREERTOS
#endif
```

Funkcję włącza zapis `HAL_ENABLE_X` albo `HAL_ENABLE_X=1`. Po ustaleniu aktywnej platformy i wariantu wspólna konfiguracja oraz `jh-vscode` odrzucają `HAL_ENABLE_X=0` i inne jawne wartości, zgłaszając `[JH-CFG-VALUE]`. Aby wyłączyć funkcję, pomiń jej symbol. Ta reguła nie dotyczy zwykłych parametrów, takich jak `APP_DIAGNOSTICS=0`.

Deskryptor `esp32s3` wymaga `HAL_ENABLE_FREERTOS` i obsługuje peryferia oraz usługi sieciowe opisane w dokumentacji jako zakres faz 2 i 3. Zestaw obejmuje APP_TASK1, UART, tryby kontrolera i urządzenia podrzędnego I2C, SPI, PWM_FREQ, RGB_LED, PCNT, STACK_GUARD, BLE, WiFi, TCP/UDP, gniazda BSD, TLS, klienta i serwer HTTP, pliki HTTP, serwer WebSocket, MQTT, czas, OTA oraz WireGuard.

Podstawowa konfiguracja zawsze zawiera prosty PWM oraz moduły systemowe, synchronizacji, GPIO, ADC, komunikacji szeregowej i timerów. Żądanie funkcji lub zależności spoza listy dopuszczonej przez deskryptor powoduje błąd `[JH-CFG-UNSUPPORTED]`.

Początkowy deskryptor `esp32` celowo obejmuje mniej funkcji. Obsługuje wymagany FreeRTOS oraz `HAL_ENABLE_BLUETOOTH_GAMEPAD`, które wybiera Bluedroid, BR/EDR i ESP HID Host. Funkcje dostępne tylko na ESP32-S3, w tym publiczne API BLE, są odrzucane podczas kontroli wstępnej.

W projekcie z `firmware_entry.h` (punkt wejścia `initialization`/`looper`, który wygenerowany adapter mostkuje do `app_*`) ustawienie `FIESTA_ENABLE_CORE1=1` wymaga również `HAL_ENABLE_APP_TASK1` w `hal_project_config.h` lub innym standardowym źródle konfiguracji funkcji. Zapewnia to zgodność wygenerowanego adaptera punktu wejścia, funkcji żądanych i wynikających z zależności oraz sygnatury linkowania.

Rejestr funkcji wyznacza pełny zestaw zależności przechodnich jednakowo dla wszystkich platform i narzędzi. Wygenerowany nagłówek C definiuje wynikające z nich makra, CMake dobiera źródła i zależności, a generator płytki oblicza `featureHash` i sygnaturę linkowania. `jh-vscode` używa tego samego zestawu podczas kontroli wstępnej i sprawdzania dostępności OTA; do CMake przekazuje przy tym pierwotnie żądane funkcje. Aby otrzymać podczas kompilacji raport wszystkich aktywnych funkcji z rejestru, zdefiniuj `HAL_CONFIG_VERBOSE`.

Reguły zależne od parametrów konfiguracji, systemu kompilacji, możliwości płytki lub platformy pozostają w `hal_config.h`. Obejmują automatyczne włączenie I2C dla wybranego typu EEPROM, domyślny transport GPS, kontrolę zgodności implementacji z systemem kompilacji, sprawdzanie możliwości płytki i ograniczenia poszczególnych platform.

Plik `hal_project_config.h` jest odczytywany przed automatycznym wykryciem platformy i utworzeniem pochodnych makr platformy oraz płytki. Umieszczaj w nim wyłącznie makra: bezpośrednie definicje `HAL_TARGET_*`, `HAL_BOARD_PROFILE_*`, `HAL_ENABLE_*` i parametrów konfiguracji. Nie dołączaj nagłówków JaszczurHAL ani nie uzależniaj zawartości od `HAL_TARGET_IS_*` / `HAL_BOARD_IS_*`.

Narzędzie `jh` odczytuje nagłówek dla wybranej platformy i wariantu. CMake wywołuje bezpośrednio `jh config cmake`. Tę samą konfigurację możesz sprawdzić przez `jh config build`. Program `jh` przygotowują `runmefirst`, `jh-vscode` i polecenia kompilacji przykładów. CMake sprawdza go podczas konfiguracji. Warunki mogą korzystać z makra wybranej platformy (`HAL_TARGET_RP2040`, `HAL_TARGET_STM32G474` itd.), definicji wariantu, `defined()`, wyrażeń całkowitych i makr zdefiniowanych w samym nagłówku. Dyrektywa `#include "..."` w cudzysłowie szuka pliku względem pliku, który go dołącza. Jeżeli funkcja HAL albo wartość odczytywana przez kompilację, np. rozmiar stosu lub rezerwacji flash, zależy od identyfikatora, którego kompilacja nie przekazuje do kompilatora, także przez lokalny alias, kompilacja i linter rejestru funkcji kończą się błędem `[JH-CFG-SCOPE]`. To samo dotyczy takiej wartości obliczanej z nazwy, której nagłówek nie definiuje, np. `(PICO_FLASH_SIZE_BYTES / 256)`: tę wartość zna tylko kompilator, więc wpisz w nagłówku liczbę.

Czytnik oblicza liczby całkowite ze znakiem na 64 bitach i sprawdza zakres:
obliczany warunek spoza tego zakresu kończy się błędem `[JH-CFG-SCOPE]` zamiast
zawinięcia, a wartości makra spoza zakresu kompilacja nie odczyta. Warunki nie
powinny zależeć od konwersji do liczb bez znaku ani przepełnienia.
Ujemna liczba bitów w wykonywanym przesunięciu jest interpretowana według
rozszerzenia GCC; Clang daje inny wynik. W przenośnych nagłówkach używaj
nieujemnej liczby bitów. Operandy pominięte przez `&&`, `||` i `?:` są
analizowane bez wykonywania ich działań arytmetycznych.

Platformę i fizyczną płytkę wybieraj w polach `target` i `board`. Projekt określa połączenia aplikacji, tożsamość USB, sekrety, zasady podziału pamięci na partycje i włączone funkcje.

<a id="platformy-i-warianty"></a>

## Platformy i warianty

`hal_project_config.h` deklaruje platformy, dla których projekt się kompiluje,
oraz jego nazwane warianty za pomocą dwóch makr X:

```c
#pragma once

#define JH_PROJECT_TARGETS(X)                                         \
    X(HAL_TARGET_RP2040)                                              \
    X(HAL_TARGET_STM32G474)

#define JH_PROJECT_VARIANTS(X)                                        \
    X(BENCH, "Bench firmware with test hooks", BENCH_TESTS=1)         \
    X(DISPLAY, "Status display on ILI9341", APP_DISPLAY=1,            \
      HAL_ENABLE_ILI9341, HAL_DISPLAY_ILI9341)

#define HAL_ENABLE_I2C

#if defined(APP_DISPLAY) && !defined(HAL_TARGET_STM32G474)
#error "DISPLAY: STM32G474 only"
#endif
```

`JH_PROJECT_TARGETS` wymienia makra platform: `HAL_TARGET_RP2040`,
`HAL_TARGET_RP2350_ARM`, `HAL_TARGET_RP2350_RISCV`, `HAL_TARGET_STM32G474`,
`HAL_TARGET_ESP32_S3` i `HAL_TARGET_ESP32`. Kompilacja dla platformy spoza
tej listy kończy się błędem `[JH-CFG-TARGET]`. Bez tego makra platformami
projektu są te skonfigurowane w manifeście: z pola `target` i kluczy
`targetProfiles`. Projekt z `device_tree.json` bierze platformy z montaży
i odrzuca `JH_PROJECT_TARGETS` błędem `[JH-HW-TARGETS]`. Jego konfiguracje to
każdy montaż razy wariant bazowy i każdy wariant, a nagłówek jest odczytywany
z `jh_hardware.h` danego montażu, więc wariant może zatrzymać się na `#error`
tylko dla jednego montażu. Żadna z tych list nie zależy od stanu lokalnego
i obie działają przed pierwszą kompilacją.

Każdy wpis `JH_PROJECT_VARIANTS` ma postać
`X(id, "description", NAME[=VALUE], ...)`. Zapis ze spacjami, `NAME = VALUE`,
taki jak po clang-format, też działa. Identyfikator składa się z wielkich
liter, cyfr i `_` oraz zaczyna się literą, dzięki czemu tworzone z niego
katalogi i nazwy modułów pozostają rozróżnialne także w systemach plików, które
nie rozróżniają wielkości liter. Kompilacja przekazuje definicje wariantu do
kompilatora jako `-D`, zarówno dla HAL, jak i dla aplikacji. Docierają więc
przed nagłówkiem i uzupełniają konfigurację bazową, a nie ją zastępują.
Nagłówek może je sprawdzać, tak jak `#error` w przykładzie powyżej: para
platforma-wariant, która dochodzi do `#error`, nie jest kompilowana. Sama
kompilacja kończy się wtedy błędem `[JH-CFG-ERROR]`, a dispatcher przykładów
i linter rejestru funkcji pomijają tę parę.

Oba makra zdefiniuj raz, bez warunków, bezpośrednio w `hal_project_config.h`,
a nie w dołączanym pliku. Klasyczna osłona `#ifndef` obejmująca cały plik jest
dozwolona.

Wariant wybierasz przez `jh-vscode build --variant <id>` lub
`jh-vscode upload --variant <id>`, w samym CMake przez `-DJH_VARIANT=<id>`,
a w skrypcie ESP-IDF przez `--variant <id>`. W VS Code to samo robią
wygenerowane zadania `Project: Build variant: <id>` i
`Project: Upload variant: <id>`. IntelliSense pokazuje build bazowy, dopóki nie
uruchomisz `Project: Refresh IntelliSense variant: <id>`, a zadanie
`Project: Refresh IntelliSense` przywraca build bazowy. `jh-vscode` kompiluje
wariant jako moduł `<module>_<id>` do `<buildDir>/variants/<id>`, z własnym
drzewem CMake i plikami wynikowymi. Wariant nigdy więc nie zastępuje
firmware bazowego, także gdy manifest zostawia `JH_ARTIFACT_DIR` z wartością
domyślną.

Wszystkie warianty kompilują te same pliki źródłowe. Wariant z inną aplikacją
trzyma ją w osobnym pliku, który najpierw dołącza `<hal/core/hal_config.h>`,
a resztę treści obejmuje warunkiem na definicji wariantu. Aplikacja bazowa
używa warunku przeciwnego:

```c
/* display_app.c */
#include <hal/core/hal_config.h>

#if defined(APP_DISPLAY)
#include <hal/core/hal_app.h>

void app_start(void) { /* ... */ }
void app_task0(void) { /* ... */ }
#endif
```

```c
/* app.c */
#include <hal/core/hal_config.h>

#if !defined(APP_DISPLAY)
#include <hal/core/hal_app.h>

void app_start(void) { /* ... */ }
void app_task0(void) { /* ... */ }
#endif
```

Przykłady z repozytorium działają według tych samych zasad, a ich sprzęt
opisuje `device_tree.json`. Dispatcher przykładów wyświetla i kompiluje każdy
montaż z każdym wariantem:

```bash
scripts/jh example list --root .
scripts/jh example build --root . --target rp2040 --example 01_core_runtime
```

Zobacz [przykłady JaszczurHAL](../../examples/README.pl.md).

<a id="katalogi-budowania-i-pliki-generowane"></a>

<a id="katalogi-buildu-i-pliki-generowane"></a>

## Katalogi kompilacji i pliki generowane

Zewnętrzny projekt firmware zapisuje wyniki w `${project}/.build`. Przykłady z repozytorium i konfiguracje testów sprzętowych używają stałych lokalizacji względem katalogu głównego JaszczurHAL:

```text
.build/examples/<example>/<target>/<assembly>/
.build/hardware/<fixture>/<target>/<assembly>/
```

W systemach Unix pamięć podręczna CMake jest oddzielna dla każdej pary platforma-płytka i znajduje się pod `cmakeBuildDir` wskazanym w manifeście:

```text
<cmakeBuildDir>/<target>/<board>/
```

Osobne katalogi rozdzielają zestawy narzędzi, nagłówki płytek i układy pamięci
linkera. Dla projektów z `device_tree.json` obowiązują następujące reguły:

- Każdy montaż otrzymuje `<buildDir>/<target>/<assembly>`. Jeśli istnieje
  `targetProfiles.<target>.buildDir`, to ono wskazuje katalog bazowy.
- Ścieżki wyprowadzone z `${buildDir}`, w tym pliki wynikowe i `cmakeBuildDir`,
  wskazują odpowiedni katalog montażu.
- `JH_ARTIFACT_DIR` domyślnie wskazuje katalog montażu, również w generowanych
  ustawieniach CMake Tools. Niezależnie ustawiony katalog CMake albo
  `JH_ARTIFACT_DIR` otrzymuje dopisek `<target>/<assembly>`.
- Warianty dodają pod tymi katalogami `variants/<id>`. Dwa montaże tej samej
  płytki mają więc osobne wyniki kompilacji.

W Windows katalog CMake znajduje się pod krótką ścieżką przygotowaną podczas
konfiguracji środowiska:

```text
<BuildRoot>/<project-name>-<path-hash>/cmake/<target>/<board albo assembly>/
```

Odświeżanie IntelliSense zapisuje w `buildDir` plik `compile_commands.json`.
Natywne projekty RP generują go bez kompilacji firmware. Debug i Release
publikują pliki firmware w tym samym katalogu `buildDir`. Przed udostępnieniem
firmware dla RP narzędzie `jh` sprawdza zgodność rodziny UF2 z wybranym
targetem, również wtedy, gdy Ninja nie musi ponownie kompilować źródeł.
Podsumowanie zawiera nazwę płytki, procesor i zweryfikowaną rodzinę UF2.

`jh-vscode` zapisuje klucze pamięci podręcznej zarządzane przez manifest w `.jh-vscode-cache-keys.json`. Usunięcie klucza z manifestu powoduje jego usunięcie z pamięci podręcznej przy następnej konfiguracji. Zmiana katalogu źródłowego CMake powoduje odtworzenie nieaktualnej pamięci podręcznej, jeśli znajduje się ona w zarządzanym katalogu wynikowym.

W projektach ESP-IDF `buildDir` jest bezpośrednio katalogiem kompilacji IDF, przy `device_tree.json` katalogiem danego montażu. Musi znajdować się w `.build` projektu lub repozytorium JaszczurHAL, ewentualnie w podkatalogu jednej z tych lokalizacji. Skrypt zarządza tam wygenerowaną konfiguracją projektu i SDK; nie tworzy drugiego rejestru płytek.

<a id="partycje-esp32"></a>

Na płytkach ESP32 z co najmniej 4 MB pamięci flash projekt bez OTA dostaje jedną partycję aplikacji o rozmiarze 3,5 MiB z tabeli `cmake/esp-idf/project/partitions.csv`. Projekt z `HAL_ENABLE_OTA` używa tabeli ESP-IDF z dwiema partycjami aplikacji po 1700 KiB. Gdy w partycji aplikacji zostaje mniej niż 5% wolnego miejsca, ESP-IDF wypisuje ostrzeżenie, a `jh` kończy wtedy build błędem.

Inną tabelę wybierz opcjami `CONFIG_PARTITION_TABLE_*` w pliku `sdkconfig.defaults` w katalogu projektu. ESP-IDF czyta go po ustawieniach wygenerowanych. Własny plik CSV wymaga `CONFIG_PARTITION_TABLE_CUSTOM=y` oraz `CONFIG_PARTITION_TABLE_CUSTOM_FILENAME` ze ścieżką bezwzględną albo liczoną od `cmake/esp-idf/project`.

Generowane pliki obejmują:

- pliki CMake, nagłówki i JSON wygenerowane dla płytki oraz jednostki
  translacji z sygnaturą linkowania;
- `compile_commands.json` w drzewie CMake oraz w `buildDir` po odświeżeniu IntelliSense;
- `.vscode/c_cpp_properties.json`;
- artefakty targetu ELF/BIN/HEX/UF2/MAP lub ELF/BIN/HEX/MAP;
- dla ESP-IDF: `jh_esp_idf_artifacts.json`, ELF/MAP/BIN aplikacji, obrazy
  bootloadera i tabeli partycji, `sdkconfig`, log kompilacji, wygenerowane
  metadane płytki i linkowania, informację o źródle toolchainu oraz pierwotną
  bazę poleceń kompilacji;
- kontener OTA i scalony plik UF2 do odzyskiwania, gdy OTA jest włączone.

Ustawienia przechowywane w Git nadal zapisuj w manifeście i `hal_project_config.h`.

<a id="akcje-buildu-i-wgrywania"></a>

## Kompilowanie i wgrywanie

```bash
../JaszczurHAL/vscode/entry/jh-vscode build --project "$PWD"
../JaszczurHAL/vscode/entry/jh-vscode upload --project "$PWD"
../JaszczurHAL/vscode/entry/jh-vscode monitor --project "$PWD"
../JaszczurHAL/vscode/entry/jh-vscode clean --project "$PWD"
```

`clean` czeka na trwające buildy projektu, a build uruchomiony w trakcie `clean` czeka na jego zakończenie; czekające polecenie wypisuje `waiting for project lock`. Buildy różnych platform lub wariantów jednego projektu mogą działać jednocześnie, z wyjątkiem Windows, gdzie buildy jednego projektu działają po kolei.

Zadanie `Project: Upload` wybiera sposób wgrywania na podstawie rejestru. Na RP z działającym firmware najpierw weryfikuje tożsamość przez USB CDC, a następnie przełącza urządzenie do BOOTSEL i wgrywa UF2. Dla niezaprogramowanej płytki użyj `Project: Upload (UF2 / BOOTSEL)`. Na STM32G474 zadanie uruchamia odpowiedni cel OpenOCD.

Na ESP32-S3 narzędzie wykonuje kompilację z kontrolą konfiguracji, sprawdza wszystkie ścieżki w manifeście obrazów i przekazuje zweryfikowany port do wgrywania przez ESP-IDF. Profil płytki podaje VID/PID `303a:1001`. Brak urządzenia, nieaktualna ścieżka, niezgodna tożsamość lub kilka pasujących urządzeń przerywają operację. Opcja `--allow-unverified-port` jawnie omija kontrolę portu i wymaga jednoczesnego podania `--port`.

Na czas wgrywania narzędzie zwalnia port zajęty przez monitor szeregowy projektu. Monitor może ponownie się połączyć, gdy urządzenie zgłosi interfejs USB. Niejednoznaczny wybór woluminu BOOTSEL lub urządzenia na podstawie tożsamości szeregowej przerywa operację.

Na ESP32-S3 zadanie `Project: Serial Monitor` wybiera jedno urządzenie zgodne z identyfikatorem programatora z rejestru, chyba że jawnie podano port. `Project: Refresh IntelliSense` korzysta z poleceń kompilacji Xtensa wygenerowanych przez ESP-IDF; nie zastępuje ich trybem Arm. Dla ESP32-S3 nie dostarczono `build-debug` ani zarządzanych profili Cortex-Debug.

## Konfiguracja manifestu OTA

OTA włącza `#define HAL_ENABLE_OTA` w `hal_project_config.h`. W projektach RP korzystających z CMake manifest wskazuje wygenerowany kontener OTA i jego metadane kompilacji oraz wspólne ustawienia połączenia OTA:

```json
{
  "cmake": {
    "cache": {
      "JH_OTA_GENERATION": 7,
      "JH_OTA_VERSION": "1.4.0"
    }
  },
  "artifacts": {
    "ota": "${buildDir}/firmware.ota"
  },
  "ota": {
    "hostname": "tracker-office",
    "port": 8266,
    "listenPort": 8266,
    "passwordEnv": "TRACKER_OTA_PASSWORD"
  }
}
```

Projekty ESP-IDF nie używają wpisów `cmake` i `artifacts.ota` przeznaczonych dla RP. Ich manifest kompilacji wskazuje surowy obraz binarny aplikacji. Obiekt `ota` z powyższego przykładu nadal określa adresy, porty i uwierzytelnianie po stronie komputera.

`ota.broadcast` wskazuje adres wyszukiwania urządzeń przez UDP, a `ota.host` - stały adres konkretnego urządzenia. `ota.listenPort` określa port, na którym komputer oczekuje na zwrotne połączenie TCP i na odpowiedzi na wyszukiwanie urządzeń przez UDP. Domyślne `8266` odpowiada trwałym regułom zapory ograniczonym do LAN, tworzonym przez `runmefirst.sh`. Wartość `0` wybiera porty efemeryczne. `ota.passwordEnv` pozwala przechowywać sekret w zmiennej środowiskowej zamiast w manifeście śledzonym przez Git.

Nazwa hosta urządzenia, port UDP i hasło muszą być zgodne z konfiguracją firmware. [Instrukcja OTA](OTAWorkflow.md) opisuje pliki wynikowe poszczególnych platform, pierwsze programowanie, zadania, uwierzytelnianie, zaporę komputera, potwierdzanie rozruchu próbnego, wycofanie aktualizacji i odzyskiwanie. Przy aktualizacji RP narzędzie podpisuje kontener JaszczurHAL. Przy aktualizacji ESP-IDF sprawdza manifest kompilacji i przesyła wskazany surowy obraz aplikacji bez konwersji do kontenera RP.
