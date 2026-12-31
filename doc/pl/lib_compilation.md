# Kompilacja biblioteki JaszczurHAL

*Dostępne również [po angielsku](../en/lib_compilation.md).*

<a id="tldr"></a>

## Podstawowe polecenia

```bash
./scripts/build_link_library.sh --target rp2040
./scripts/build_link_library.sh --target rp2350-arm
./scripts/build_link_library.sh --target rp2350-riscv
./scripts/build_link_library.sh --target stm32g474
./scripts/build_link_library.sh --target esp32s3
```

> **Część [Dokumentacji API JaszczurHAL](JaszczurHAL_API.md)**

JaszczurHAL używa CMake do kompilacji dla komputera, RP i STM32. Dla ESP32 `jh esp` uruchamia ESP-IDF w ustalonej wersji. Przy kompilacji na urządzenie wybiera się platformę docelową i fizyczną płytkę z rejestru opisanego w [profilach platform i płytek](boards_profiles_howto.md).

Runnery bibliotek linkowalnych znajdują się w [`link_libraries/`](../../link_libraries/README.pl.md), po jednym katalogu na rodzinę buildów. `scripts/build_link_library.sh --target <id>` odczytuje provider builda targetu z rejestru i uruchamia właściwy runner z pozostałymi opcjami. Każdy runner przyjmuje ten sam zestaw podstawowych opcji: `--target`, `--board`, `--all-features`, `--library-only`, `--freertos`, `-p`/`--project-config`, `-D`, `-o`/`--output`, `--clean` i `-j`/`--jobs`. `-p` wskazuje jeden katalog z `hal_project_config.h`. Ten nagłówek i definicje `-D` przetwarza `jh config cmake`, ten sam mechanizm, którego używają projekty firmware, więc nagłówek może sprawdzać makro platformy i te definicje.

W rodzinach Pico SDK i STM32 skrypty runnerów sprawdzają provider i uruchamiają `jh library build`. To polecenie pilnuje reguł katalogu wyjściowego, przygotowuje zarządzane komponenty, konfiguruje i kompiluje projekt CMake oraz sprawdza wynik. Opcje i ich znaczenie pozostają takie jak w runnerach; wymienia je [README `tools/jh`](../../tools/jh/README.pl.md).

| Target | Domyślna płytka | Punkt wejścia kompilacji | Selektor backendu |
|---|---|---|---|
| Mock hosta | - | CMake w katalogu głównym repozytorium | `HAL_TARGET_MOCK` |
| RP2040 | `pico` | `link_libraries/rp_pico_lib/` | `HAL_TARGET_RP2040` |
| RP2350 ARM | `pico2` | `link_libraries/rp_pico_lib/` | `HAL_TARGET_RP2350_ARM` |
| RP2350 RISC-V | `pico2` | `link_libraries/rp_pico_lib/` | `HAL_TARGET_RP2350_RISCV` |
| STM32G474 | `nucleo-g474re` | `link_libraries/stm32_lib/` | `HAL_TARGET_STM32G474` |
| ESP32-S3 | `waveshare-esp32-s3-zero` | `link_libraries/esp32_lib/` | `HAL_TARGET_ESP32_S3` |
| ESP32 (eksperymentalny) | `esp32-devkitc-v4` | `link_libraries/esp32_lib/` | `HAL_TARGET_ESP32` |

Wszystkie artefakty tworzone przez repozytorium są zapisywane w `.build/`.
Skrypty pomocnicze odrzucają ścieżki wyjściowe prowadzące poza ten katalog.

<a id="zgodność-targetu-i-płytki"></a>

`--all-features` wybiera dostępne funkcje platformy z uwzględnieniem sprzętu.
Na STM32G474 bez `device_tree.json` pomija sieć, Bluetooth i funkcje od nich
zależne: żadna bazowa płytka STM32 nie ma radia. Aby je uwzględnić, wskaż
montaż z PIM730, na przykład:

```bash
./scripts/build_link_library.sh --target stm32g474 \
  --project-config examples/08_mqtt --assembly nucleo-pim730 \
  --all-features --library-only
```

Jawne żądanie CYW43 na bazowym Nucleo bez węzła radia jest błędem;
`--all-features` nie dobiera połączeń modułu.

## Zgodność platformy i płytki

Makra wybierające platformę są zdefiniowane w `src/hal/core/hal_target.h`. Gdy narzędzia kompilacji nie dostarczają danych wystarczających do automatycznego wykrycia platformy, zdefiniuj dokładnie jedno z tych makr:

```c
#define HAL_TARGET_RP2040
#define HAL_TARGET_RP2350_ARM
#define HAL_TARGET_RP2350_RISCV
#define HAL_TARGET_STM32G474
#define HAL_TARGET_ESP32
#define HAL_TARGET_ESP32_S3
#define HAL_TARGET_MOCK
```

Po wyborze platformy `hal_target.h` definiuje wartości dla kodu backendów:

| Makro | Platforma wskazana przez wartość `1` |
|---|---|
| `HAL_TARGET_IS_RP2040` | RP2040 |
| `HAL_TARGET_IS_RP2350_ARM` | RP2350 Arm |
| `HAL_TARGET_IS_RP2350_RISCV` | RP2350 RISC-V |
| `HAL_TARGET_IS_STM32G474` | STM32G474 |
| `HAL_TARGET_IS_ESP32` | ESP32 |
| `HAL_TARGET_IS_ESP32_S3` | ESP32-S3 |
| `HAL_TARGET_IS_MOCK` | Mock |
| `HAL_TARGET_IS_RP` | Dowolna platforma RP |
| `HAL_TARGET_IS_ESP32_FAMILY` | Jedna z platform ESP32 |
| `HAL_RP_ARCH_ARM` | RP2040 lub RP2350 Arm |
| `HAL_RP_ARCH_RISCV` | RP2350 RISC-V |

Każde z tych makr jest zawsze zdefiniowane jako `0` albo `1`; sprawdzaj
wartość przez `#if`, np. `#if HAL_TARGET_IS_RP`. `HAL_TARGET_NAME` zawiera
tekstowe ID platformy używane przez narzędzia, np. `"rp2350-arm"` lub
`"esp32s3"`. Nagłówki konfiguracji projektu używają pierwotnych selektorów
`HAL_TARGET_*`, ponieważ wartości pochodne jeszcze nie istnieją podczas
odczytu nagłówka.

`JH_TARGET` określa procesor i platformę wykonawczą, a `JH_BOARD` - profil fizycznej płytki. Wygenerowany rejestr globalny i konfiguracja zastępcza są przechowywane w `src/hal/generated/`. Każda kompilacja tworzy ponadto:

```text
include/generated/
  jh_board_config.h
  jh_link_contract.h
```

Wygenerowany symbol zgodności ma postać
`jh_board_contract_<target>_<board>_<featureHash>`. Dzięki niemu linkowanie
kończy się błędem, jeśli biblioteka, nagłówki płytki i zestaw funkcji nie
pochodzą z tej samej konfiguracji. Przechowuj `libJaszczurHAL.a` razem
z wygenerowanymi nagłówkami z tej samej kompilacji.

Przy ustalaniu konfiguracji funkcji rozróżnia się:

- `requestedFeatures`: funkcje wskazane bezpośrednio w definicjach CMake i `hal_project_config.h`;
- `resolvedFeatures`: posortowany zestaw tych funkcji wraz ze wszystkimi zależnościami przechodnimi z rejestru, używany do doboru źródeł, zależności i sygnatury linkowania.

Wpisy funkcji mogą zawierać dodatkowe `buildEffects`. Wygenerowane dane CMake wskazują źródła danej funkcji i manifesty źródeł BearSSL, LittleFS lub SX126x zarządzane przez JaszczurHAL dla RP i STM32. ESP-IDF korzysta z tych samych wpisów dla źródeł przenośnych i dodaje lokalnie pliki właściwe dla ESP32. Konfigurację płytki, adaptery platform, układ pamięci flash i specjalne obrazy firmware określają odpowiednie skrypty kompilacji.

Platforma może wymagać dodatkowej funkcji. ESP32-S3 zawsze dodaje `HAL_ENABLE_FREERTOS` i zapisuje platformę jako źródło tego wymagania, ponieważ ESP-IDF uruchamia scheduler przed `app_main()`.

Wynikowy JSON płytki zapisuje oba zestawy funkcji i pełny skrót zestawu po rozwiązaniu zależności. Pole `features` pozostaje aliasem `resolvedFeatures`. `featureHash` ma 12 znaków i jest wyznaczany z SHA-256 dla `hal.profileId` oraz posortowanych funkcji zapisanych z wartością `=1`. Dodatkowe żądanie, które nie zmienia wynikowego zestawu, nie zmienia też sygnatury biblioteki.

JSON zawiera również `boardCompileDefinitions`. CMake udostępnia je jako `JH_BOARD_COMPILE_DEFINITIONS`, a `jh_board_config.h` - jako definicje dla projektów kompilowanych bezpośrednio.

Dwie warunkowe reguły pozostają poza rejestrem v1: EEPROM AT24C256 może
dodać I2C, a GPS może dodać UART, gdy nie zażądano żadnego transportu
szeregowego. Pozostają one w `hal_config.h` i nie są uwzględniane przy
porównywaniu konfiguracji za pomocą `featureHash`. Sprawdzenia targetu, płytki,
systemu budowania, cech sprzętowych i regulowanych parametrów konfiguracyjnych
również pozostają w tym pliku.

Przed przygotowaniem wydania sprawdź poprawność żądanych funkcji:

```bash
scripts/jh feature lint --root . --input-root .
scripts/jh feature lint --root . --effective --input-root . \
  --resolution-output .build/effective-feature-resolution.json
```

Oba polecenia zgłaszają błąd przy nieprawidłowej konfiguracji. Opcja `--report-only` służy do tymczasowego audytu podczas migracji; nie zastępuje standardowej kontroli jakości.

## Zainstalowany pakiet i bezpośrednie użycie kompilatora

Po skonfigurowaniu i skompilowaniu biblioteki statycznej dla wybranej platformy utwórz kompletny pakiet instalacyjny z tej samej konfiguracji:

Szablon - przed uruchomieniem zastąp wartości w `<...>`:

```text
cmake --install .build/static/<target>/<board> \
  --prefix .build/install/<target>/<board>
```

`scripts/jh library install --build-dir <build> --prefix <prefix>` wykonuje tę samą instalację i zgłasza błąd, gdy brakuje zainstalowanego archiwum. `scripts/jh library inspect --prefix <prefix>` wypisuje zainstalowane pliki z ich SHA-256, a dla pakietu z device tree także tożsamość z jego rekordu.

Instalacja zawiera między innymi:

```text
include/
  JaszczurHAL.h
  hal/generated/
    jh_hal_features.h
    jh_board_registry.h
    jh_board_fallback_config.h
  generated/
    jh_board_config.h
    jh_link_contract.h
  jb/
    abi.h
    array.h
    status.h
lib/
  libJaszczurHAL.a
  cmake/jhbase/
share/JaszczurHAL/generated/
  jh_link_contract_reference.c
  jh_board_resolved.json
```

Pozostałe nagłówki publiczne HAL są instalowane w `include/`. W `include/jb/` leżą nagłówki jhbase, które dołączają nagłówki HAL (kody statusów, `COUNTOF`, funkcje kolejności bajtów, adresy sieciowe, rdzeń SHA-256, serwer HTTP i jego obsługa plików; ich kod jest częścią `libJaszczurHAL.a`), a `lib/cmake/jhbase/` zapisuje rewizję jhbase i profil ABI. Traktuj całe drzewo instalacji jako jeden pakiet. Przy bezpośrednim wywołaniu kompilatora dodaj `include/` i `include/generated/` do ścieżek nagłówków, a do definicji - makro platformy i żądane funkcje zapisane w `jh_board_resolved.json`. Skompiluj także `share/JaszczurHAL/generated/jh_link_contract_reference.c` i zlinkuj otrzymany plik obiektowy z `lib/libJaszczurHAL.a`. Przykładowy układ poleceń:

Szablon - przed uruchomieniem zastąp wartości w `<...>`:

```text
"${CXX}" <target compile flags> \
  -I<prefix>/include -I<prefix>/include/generated \
  -DHAL_TARGET_<TARGET>=1 -D<REQUESTED_FEATURE>=1 \
  -c app.cpp -o app.o
"${CC}" <target compile flags> \
  -I<prefix>/include -I<prefix>/include/generated \
  -c <prefix>/share/JaszczurHAL/generated/jh_link_contract_reference.c \
  -o jh_link_contract_reference.o
"${CXX}" <target link flags> app.o jh_link_contract_reference.o \
  <prefix>/lib/libJaszczurHAL.a <platform libraries> -o firmware.elf
```

Jeżeli żądane funkcje obejmują `HAL_ENABLE_STACK_PROTECTOR`, dodaj `-fstack-protector-strong` przy kompilowaniu każdego pliku C/C++ aplikacji. Natywna konfiguracja CMake firmware robi to automatycznie. Zainstalowana biblioteka zawiera już implementacje `__stack_chk_guard` / `__stack_chk_fail`; nie dołączaj drugiej implementacji ochrony stosu.

Pakiety RP i STM32 z włączonym TLS zawierają `lib/libjh_bearssl.a`
oraz licencję BearSSL w `share/JaszczurHAL/licenses/`. Przy bezpośrednim
linkowaniu umieść archiwum BearSSL po `lib/libJaszczurHAL.a` i przed
bibliotekami platformy. Dla pakietu z device tree `jh_link_hal_package`
odczytuje wpis BearSSL z metadanych pakietu i dołącza oba archiwa w tej
kolejności. Przy starszym pakiecie z TLS dodaj własne archiwum BearSSL do
targetu aplikacji po wywołaniu `jh_link_hal_package`.

`hal_config.h` dołącza zainstalowany, wygenerowany nagłówek funkcji. Bezpośrednie wywołanie kompilatora otrzymuje dzięki temu ten sam zestaw zależności bez uruchamiania Pythona. `jh_board_config.h` udostępnia też definicje z `jh_board_resolved.json.boardCompileDefinitions`, w tym wybór implementacji radiowej, magistrali, stosu i pinów. W wierszu poleceń podawaj wyłącznie makro platformy i zapisane żądania funkcji. Nie powtarzaj definicji profilu płytki przez `-D`.

Wygenerowane odwołanie do sygnatury korzysta z atrybutów GCC/Clang `constructor, used`. Kontrola zgodności pozostaje aktywna przy `--gc-sections`, o ile obsługiwany skrypt linkera zachowuje tablice konstruktorów. Nadal wymagane są SDK platformy, pliki startowe, skrypt linkera i biblioteki właściwe dla używanych narzędzi.

### Pakiet z device tree

Gdy w katalogu `--project-config` leży `device_tree.json`, zamiast płytki wybierz montaż:

Szablon - przed uruchomieniem zastąp wartości w `<...>`:

```text
./scripts/build_link_library.sh --target stm32g474 \
  --assembly canhat -p sciezka/do/konfiguracji --library-only
cmake --install .build/static/stm32g474/canhat/<klucz> --prefix <prefix>
```

Pakiet zawiera wtedy także `include/generated/jh_hardware.h`, a w `share/JaszczurHAL/generated/` zamiast `jh_board_resolved.json` leżą `jh_hardware_resolved.json`, `jh_hardware_config.json` i `jh_hardware_config.cmake`. Konfiguracja pochodzi wyłącznie z katalogu: runner nie dokłada własnych domyślnych funkcji ani definicji płytki przez `-D`.

Aplikacja korzystająca z pakietu sama wylicza oczekiwaną konfigurację ze swoich `device_tree.json` i `hal_project_config.h`:

- W CMake dołącz `cmake/jh_hal_package.cmake` z repozytorium JaszczurHAL i wywołaj `jh_link_hal_package(app PACKAGE <prefix> CONFIG_DIR <konfiguracja> ASSEMBLY <klucz>)`. Wywołaj ją po ustawieniu opcji kompilacji celu, bo oczekiwana konfiguracja obejmuje ABI, które kompilator zgłasza dla tych opcji oraz `CMAKE_C_FLAGS` i `CMAKE_C_FLAGS_<CONFIG>`. Opcje zapisane w wyrażeniach generatora sprawdza kompilacja odwołania do sygnatury w aplikacji; inne ABI zatrzymuje wtedy build na `#error`. Dodatkowo `jh_board_config.h` z pakietu sprawdza układ struktur w każdej jednostce, która dołącza nagłówki HAL, więc pakowanie albo rozmiar typu wyliczeniowego ustawione dla jednego pliku, a także `#pragma pack` wokół dołączenia, również zatrzymują kompilację. Pakiet zbudowany dla innego sprzętu, innych funkcji, innego ABI albo innego układu struktur przerywa konfigurację błędem `JH-HW-PACKAGE`.
- Przy samym kompilatorze uruchom `scripts/jh hardware resolve` i `finalize` dla konfiguracji aplikacji, podając `--compiler` i każdą flagę ABI jako `--compiler-flag=...`, i skompiluj zapisany przez nie `jh_link_contract_reference.c` zamiast kopii z pakietu. Do ścieżek include dodaj `include/`, `include/generated/` i katalog konfiguracji, a zdefiniuj selektor targetu, `JH_HARDWARE_HEADER="<prefix>/include/generated/jh_hardware.h"` oraz definicje `JH_BOARD_COMPILE_DEFINITIONS` z danych pakietu. Inny pakiet nie zlinkuje się wtedy, bo zabraknie symbolu `jh_board_contract_*`.

<a id="mock-hosta"></a>

## Testy na komputerze z implementacją mock

Projekt w katalogu głównym repozytorium kompiluje deterministyczną implementację mock oraz programy testowe:

```bash
cmake -S . -B .build/host
cmake --build .build/host --parallel
ctest --test-dir .build/host --output-on-failure
```

Kompilacja na komputerze wymaga natywnych narzędzi C/C++ i CMake. Nie wymaga SDK urządzenia ani kompilatora krzyżowego.

## RP2040 i RP2350

Dla RP używane są oficjalne Pico SDK w wersji ustalonej w repozytorium, wygenerowany profil płytki i punkt wejścia aplikacji dostarczany przez HAL.

### Skrypt pomocniczy

Z katalogu głównego repozytorium:

```bash
# RP2040 / Pico
./scripts/build_rp_pico_lib.sh

# RP2040 / Pico z przykładową aplikacją
./scripts/build_rp_pico_lib.sh \
  --target rp2040 \
  --assembly pico \
  --example 01_core_runtime

# RP2350 ARM
./scripts/build_rp_pico_lib.sh --target rp2350-arm

# RP2350 RISC-V
./scripts/build_rp_pico_lib.sh --target rp2350-riscv

# Natywny FreeRTOS SMP
./scripts/build_rp_pico_lib.sh --target rp2040 --freertos

# Tylko linkowalna biblioteka statyczna, bez kontrolnych obrazów firmware'u
./scripts/build_rp_pico_lib.sh --target rp2040 --library-only
```

Główne opcje to:

| Opcja | Znaczenie |
|---|---|
| `--target NAME` | `rp2040`, `rp2350-arm` lub `rp2350-riscv` |
| `--board NAME` | Profil płytki zgodny z wybranym targetem |
| `--example NAME` | Zbuduj `examples/NAME` jako firmware ze wszystkich jego źródeł i z jego własnym `hal_project_config.h` |
| `--freertos` | Włącz jądro FreeRTOS SMP w wersji wskazanej przez repozytorium |
| `--library-only` | Zbuduj wyłącznie linkowalny target `libJaszczurHAL.a`, bez kontrolnych obrazów firmware'u |
| `-p`, `--project-config DIR` | Katalog zawierający `hal_project_config.h` |
| `-D KEY=VALUE` | Dodatkowa definicja HAL; opcję można podać wielokrotnie |
| `--sdk-dir PATH` | Katalog z repozytorium Pico SDK |
| `--toolchain PATH` | Katalog główny toolchainu krzyżowego |
| `--picotool-dir PATH` | Katalog z repozytorium źródeł `picotool` |
| `-o`, `--output DIR` | Katalog kompilacji poniżej `.build/` |
| `--clean` | Utwórz od nowa wybrany katalog kompilacji |
| `-j`, `--jobs N` | Liczba równoległych zadań kompilacji |

Przy przejściu istniejącego buildu RP2350 RISC-V na wspólny toolchain użyj
`--clean` w skrypcie biblioteki lub nowego katalogu dla bezpośredniego CMake.
Pico SDK zapisuje ścieżkę kompilatora w wygenerowanym drzewie CMake.

Domyślny katalog wynikowy to `.build/static/<target>/<board>/`. Standardowa kompilacja sprawdza bibliotekę statyczną i komplet kontrolnych plików ELF/BIN/UF2. Opcja `--library-only` ogranicza kontrolę do samej biblioteki:

```text
.build/static/<target>/<board>/
  libJaszczurHAL.a
  include/generated/
  jh_rp_pico_artifact_probe.{elf,bin,uf2}
  jh_rp_pico_core1_probe.{elf,bin,uf2}
  jh_rp_pico_firmware.{elf,bin,uf2}  # z opcją --example
```

Program kontrolny rdzenia 1 sprawdza symbole punktu wejścia i obsługi wielu rdzeni. Bez systemu operacyjnego `app_task1()` działa na rdzeniu 1 uruchamianym przez Pico SDK. Przy FreeRTOS HAL tworzy zadania przypisane do rdzeni (CPU affinity) i uruchamia scheduler.

<a id="bezpośredni-build-cmake"></a>

### Bezpośrednie użycie CMake

Skrypt przygotowuje zależności w ustalonych wersjach i przekazuje ustawienia
pamięci podręcznej CMake. Przy `HAL_ENABLE_FREERTOS` CMake sprawdza
FreeRTOS-Kernel przez `jh components ensure --check`. Przypięty checkout
przygotujesz skryptem instalacyjnym lub przez
`scripts/ensure_freertos_kernel.sh --enable`. We własnym checkoucie
zainicjuj przypięte podmoduły i wskaż go przez `JH_FREERTOS_KERNEL_DIR`.
Po przygotowaniu zależności skonfiguruj podstawowy build RP2040:

```bash
cmake -S link_libraries/rp_pico_lib -B .build/manual/rp2040-pico \
  -DPICO_SDK_PATH="$PWD/third_party/pico-sdk" \
  -DJH_PICOTOOL_EXECUTABLE="$PWD/.build/tools/picotool/picotool" \
  -DJH_TARGET=rp2040 \
  -DJH_BOARD=pico
cmake --build .build/manual/rp2040-pico --parallel
```

Dla katalogu aplikacji dodaj:

```bash
-DJH_RP_PICO_APP_DIR="$PWD/examples/01_core_runtime" \
-DHAL_PROJECT_CONFIG_DIR="$PWD/examples/01_core_runtime"
```

Aplikacja dostarcza `app_start()`, `app_task0()` oraz opcjonalnie
`app_task1()`. Plik `src/hal_app_entry.cpp` zawiera `main()` i uruchamia te
funkcje zgodnie z wybranym modelem wykonania: bare-metal albo FreeRTOS.

### Dołączanie obsługi CMake dla RP do własnego projektu

Projekty używające wspólnego wyboru platformy korzystają z `cmake/targets/rp-pico.cmake`. Tę samą integrację można dołączyć do własnego projektu CMake opartego na Pico SDK:

```cmake
include(path/to/JaszczurHAL/cmake/jh_rp_pico_sdk.cmake)

add_executable(firmware
    app.cpp
)
jh_add_rp_pico_firmware(firmware)
```

Funkcja pomocnicza dołącza HAL, wygenerowane metadane płytki, wybrane
biblioteki Pico SDK, układ linkera, punkt wejścia aplikacji oraz końcowe
przetwarzanie plików ELF/BIN/UF2.

Układ pamięci flash, pamięć trwała, sloty OTA i przydział pamięci RAM są
udokumentowane w
[Mapie pamięci RP](../../link_libraries/rp_pico_lib/MEMORY_MAP.md).

## STM32G474

Dla STM32G474 powstaje biblioteka statyczna zgodna z wygenerowanym profilem płytki. `--target` wybiera target STM32 z rejestru; `stm32g474` jest domyślny i na razie jedyny:

```bash
# Bare-metal
./scripts/build_stm32_lib.sh

# FreeRTOS
./scripts/build_stm32_lib.sh --freertos

# Konfiguracja projektu i dodatkowe funkcje
./scripts/build_stm32_lib.sh \
  --board nucleo-g474re \
  -p /path/to/firmware \
  -D HAL_ENABLE_MCP2515 \
  -D HAL_ENABLE_LITTLEFS
```

Domyślny katalog wyjściowy ma następującą zawartość:

```text
.build/static/stm32g474/nucleo-g474re/
  libJaszczurHAL.a
  include/generated/
```

Przy bezpośrednim użyciu CMake wskaż dostarczony zestaw narzędzi:

```bash
cmake -S link_libraries/stm32_lib -B .build/manual/stm32g474-nucleo \
  -DCMAKE_TOOLCHAIN_FILE=link_libraries/stm32_lib/toolchain_stm32g474.cmake \
  -DJH_TARGET=stm32g474 \
  -DJH_BOARD=nucleo-g474re
cmake --build .build/manual/stm32g474-nucleo --parallel
```

Tę samą implementację można skompilować kompilatorem komputera, aby wykonać podstawowe kontrole i utworzyć bazę poleceń dla clang-tidy analizującego STM32. Tryb ten nie definiuje `JH_STM32G474_HW` i wymaga jawnego włączenia. Brak narzędzi krzyżowych nie może więc niepostrzeżenie spowodować utworzenia biblioteki dla komputera zamiast firmware:

```bash
cmake -S link_libraries/stm32_lib -B .build/manual/stm32g474-host \
  -DJH_STM32_HOST_SANITY=ON \
  -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
cmake --build .build/manual/stm32g474-host --parallel
```

Bez `CMAKE_TOOLCHAIN_FILE` lub `JH_STM32_HOST_SANITY` konfiguracja kończy się błędem wskazującym obie możliwości. Wygenerowane pliki płytki pozostają w katalogu kompilacji CMake, który musi znajdować się pod `.build`.

Funkcje projektu przekaż przez `EXTRA_HAL_DEFINES` lub
`scripts/build_stm32_lib.sh -D ...`. `HAL_ENABLE_FREERTOS` włącza przypięte
jądro. Skrypt buildu przygotowuje je dla `--freertos` lub jawnego
`-D HAL_ENABLE_FREERTOS`. Jeżeli funkcję wybrano w `hal_project_config.h`,
przed konfiguracją przygotuj zależności skryptem instalacyjnym.
CMake sprawdza checkout wskazany przez `JH_FREERTOS_KERNEL_DIR`.

Bez systemu operacyjnego wygenerowany punkt wejścia HAL pracuje w pętli kooperacyjnej. Przy FreeRTOS zadaniami zarządza scheduler.

Podczas linkowania firmware'u trzeba dołączyć wygenerowany obiekt z odwołaniem
do sygnatury linkowania i użyć pasującej konfiguracji linkera. Wpis w sekcji
konstruktorów zachowuje to odwołanie przy włączonym `--gc-sections`. Brakujące
lub niedopasowane archiwum nadal powoduje oczekiwany błąd niezdefiniowanego
symbolu zgodności. Zobacz
[Mapę pamięci STM32G474](../../link_libraries/stm32_lib/MEMORY_MAP.md), aby sprawdzić rezerwacje
flash, SRAM, pamięci trwałej i OTA.

## ESP32-S3 z ESP-IDF

`scripts/build_esp32_lib.sh` tworzy ten sam układ biblioteki co runnery RP i STM32. Sprawdza provider i uruchamia `jh library build`, które buduje minimalną aplikację ESP-IDF z `link_libraries/esp32_lib/` backendem ESP-IDF polecenia `jh esp` i publikuje archiwum komponentu JaszczurHAL obok wygenerowanych nagłówków płytki:

```bash
# Sam rdzeń runtime, domyślna płytka.
./scripts/build_esp32_lib.sh --target esp32s3

# Wszystkie funkcje obsługiwane przez target.
./scripts/build_esp32_lib.sh --target esp32s3 --all-features

# Konfiguracja projektu i dodatkowe funkcje.
./scripts/build_esp32_lib.sh \
  --target esp32s3 \
  -p /path/to/firmware \
  -D HAL_ENABLE_WIFI \
  -D HAL_ENABLE_MQTT
```

```text
.build/static/esp32s3/waveshare-esp32-s3-zero/
  libJaszczurHAL.a
  include/generated/
  esp32_lib.elf              # aplikacja kontrolna linkowania
  esp-idf/, bootloader/, ... # drzewo builda ESP-IDF
```

Bez `-p` własny `hal_project_config.h` aplikacji kontrolnej nie żąda żadnych funkcji, więc archiwum zawiera sam rdzeń runtime; FreeRTOS zawsze dostarcza ESP-IDF. `--all-features` żąda każdej funkcji z listy `supportedFeatures` targetu, którą można wskazać bezpośrednio. `--library-only` i `--freertos` są przyjmowane dla zgodności z pozostałymi runnerami: ESP-IDF zawsze linkuje aplikację kontrolną i zawsze dostarcza FreeRTOS.

Po zbudowaniu użyj `cmake --install` zgodnie z sekcją "Zainstalowany pakiet i bezpośrednie użycie kompilatora". Instalacja zawiera archiwum HAL, nagłówki publiczne i generowane, pakiet statusów jhbase z rewizją i profilem ABI oraz dane konfiguracji tego buildu. Archiwum nadal zależy od komponentów ESP-IDF i `sdkconfig`, które je utworzyły. Cały firmware linkuj z projektu ESP-IDF skonfigurowanego dla tego samego targetu, płytki i zestawu funkcji.

Zbuduj firmware poleceniem `scripts/jh esp build`. Aby sprawdzić build, użyj `scripts/jh esp artifacts`. Polecenie `scripts/jh esp flash` sprawdza obrazy i wgrywa je przez wybrany port szeregowy.

Szablon - przed uruchomieniem zastąp wartości w `<...>`:

```text
# Czysty build z domyślną płytką targetu.
scripts/jh esp build --root . \
  --project tests/fixtures/esp32s3_phase3 \
  --target esp32s3 --board waveshare-esp32-s3-zero --clean

# Ponowne sprawdzenie istniejącego buildu bez kompilowania.
scripts/jh esp artifacts --root . \
  --project tests/fixtures/esp32s3_phase3 \
  --target esp32s3 --board waveshare-esp32-s3-zero

# Ponowne sprawdzenie, a następnie wgranie projektu pod adresy z manifestu.
scripts/jh esp flash --root . \
  --project path/to/esp32-project \
  --target esp32s3 --board waveshare-esp32-s3-zero \
  --port /dev/serial/by-id/<Espressif-USB-Serial-JTAG-device>
```

`tests/fixtures/esp32s3_phase3` jest konfiguracją do testów kompilacji i linkowania, używaną przez CI i Gate 8. Włącza wszystkie implementacje ESP32-S3 dostarczone do fazy 3 i sprawdza zależności funkcji, dobór komponentów, kompilację, linkowanie, generowanie partycji i publikowanie plików wynikowych. Nie jest testem działania na sprzęcie.

Domyślny katalog kompilacji to
`<project>/.build/esp-idf/esp32s3/waveshare-esp32-s3-zero/`. `--output`
może wybrać inną lokalizację poniżej katalogu głównego `.build` projektu
lub repozytorium. Argument `--source` można podać wielokrotnie, aby zastąpić
automatyczne wykrywanie; bez niego skrypt dołącza obsługiwane pliki źródłowe
z katalogu głównego projektu oraz, rekurencyjnie, z katalogu `src/`.
`--variant <id>` wybiera wariant zadeklarowany w nagłówku projektu.
Powtarzalne argumenty `--define` są przeznaczone dla kompilacji bibliotek
statycznych; `--all-features` żąda pełnego zestawu funkcji targetu, a `--project-config DIR` czyta `hal_project_config.h` z katalogu spoza
projektu. Opcja `--idf-dir` lub zmienna
`JH_ESP_IDF_DIR` wskazuje zewnętrznie zarządzane repozytorium dopiero po
zweryfikowaniu jego dokładnej wersji i narzędzi.

Skrypt generuje na podstawie profilu płytki domyślne wartości `sdkconfig` dla
pamięci flash i PSRAM, wybiera
[tabelę partycji](FwProjectWorkflow.md#partycje-esp32), buduje źródła projektu
z niewielkim komponentem integracyjnym JaszczurHAL i waliduje wynik przed opublikowaniem
`jh_esp_idf_artifacts.json`. Manifest zawiera względne ścieżki do ELF,
MAP, BIN aplikacji, bootloadera, tabeli partycji, bazy poleceń kompilacji,
wygenerowanych metadanych płytki i linkowania oraz logów. Pole `flashImages`
zawiera uporządkowaną listę obrazów wraz z ich przesunięciami, rozmiarami i
skrótami SHA-256. Dane o
konfiguracji obejmują końcowy skrót `sdkconfig` oraz wybrany profil partycji;
dane o toolchainie obejmują wersję i commit ESP-IDF wskazane przez
repozytorium, faktycznie użyty kompilator, wersje CMake, Ninja, IDF Python i
esptool oraz skrót pliku `tools.json` ESP-IDF.

ESP32-S3 zawsze włącza `HAL_ENABLE_FREERTOS`. Obsługuje również dostarczone flagi peryferiów fazy 2, funkcje sieciowe i usługi fazy 3 oraz przenośne sterowniki, którym wystarczają te magistrale: czujniki, wyświetlacze, dotyk, NFC, ekspandery I/O, CAN przez MCP2515, GPS i modemy komórkowe, router komend, kodeki JSON i obrazów, FatFs po SPI oraz audio PWM przez DACless. Skrypt przygotowuje na żądanie zarządzane źródła cJSON, LodePNG, TJpgDec i FatFs i dodaje ich katalogi include do komponentu. Podstawowy komponent zawiera system, synchronizację, GPIO, ADC, prosty PWM, komunikację szeregową, diagnostykę, timery sprzętowe i programowe oraz regulator PID. Funkcja żądana bezpośrednio lub przez zależność, lecz nieobecna na liście deskryptora, powoduje `[JH-CFG-UNSUPPORTED]`.

Wygenerowany CMake projektu zawiera wynikowy zestaw funkcji, listę źródeł i publiczne oraz prywatne zależności komponentów ESP-IDF. Konfiguracja komponentu korzysta z tych list, zamiast utrzymywać osobny graf źródeł. Listy źródeł i zależności komponentów dla poszczególnych funkcji pochodzą z `config/tooling/esp_idf_components.json`.

<a id="workspace-repozytorium-i-vs-code"></a>

## Repozytorium w VS Code

Aby kompilować bibliotekę statyczną w VS Code, otwórz katalog główny repozytorium JaszczurHAL. Ten tryb pracy jest niezależny od kompilowania projektu firmware, ale używa tych samych nazw zadań:

| Skrót | Zadanie repozytorium |
|---|---|
| `Ctrl+Shift+1` | `Project: Build` |
| `Ctrl+Shift+6` | `Project: Refresh IntelliSense` |
| `Ctrl+Shift+7` | `Project: Clean` |
| `Ctrl+Shift+0` | `Project: Install library` |
| `Ctrl+Shift+Alt+1` | `Project: Select board (GUI)` |
| `Ctrl+Shift+Alt+2` | `Project: Select board` |

Domyślny profil to `rp2040:pico`. Dane platformy i płytki pochodzą z `boards/`, a lokalny wybór jest zapisywany w ignorowanym przez Git `.vscode/jaszczurhal.library.local.json`. Obsługiwane są mock, trzy targety RP, STM32G474 i targety ESP-IDF. Profile sprzętowe budują przez `scripts/build_link_library.sh --library-only`. Pliki wynikowe trafiają do:

```text
.build/vscode/library/<target>/<board>/
```

Profil może też pochodzić z katalogu konfiguracji z `device_tree.json`.
Zadanie `Library: Select device tree configuration` pyta o katalog i wypisuje
jego montaże z wariantami, a z terminala to samo robi
`scripts/jh ide library --root . --action select --config-dir <katalog>
--assembly <klucz> [--variant <id>]`. Stan lokalny przechowuje wtedy tylko
katalog, montaż i wariant; platformę i płytkę ustala montaż. Taki profil
buduje i instaluje do `<target>/<assembly>/<skrót>/`, gdzie skrót wynika
z katalogu i wariantu, więc dwa projekty ani dwa warianty nie dzielą katalogu.
`--config-dir`, `--assembly` i `--variant` podane do `build`, `install`,
`clean`, `refresh-intellisense` albo `config-dump` zastępują zapisany profil
w tym jednym poleceniu i wtedy nie jest on odczytywany; `select` zastępuje
zapisany profil także wtedy, gdy nie da się go już rozwiązać.

`Project: Build` tworzy bibliotekę dla aktywnego profilu i wybiera jej bazę poleceń kompilacji dla cpptools. `Project: Refresh IntelliSense` wykonuje tę samą kompilację przyrostową, a następnie odtwarza ignorowany przez Git `.vscode/c_cpp_properties.json`. Konfiguracje sprzętowe tworzą `libJaszczurHAL.a`, a mock - `libhal_mock.a`.

`Project: Install library` kompiluje aktywny profil RP lub STM32 i instaluje bibliotekę, publiczne i wygenerowane nagłówki oraz dane sygnatury w `.build/install/<target>/<board>/`. Mock i profile ESP-IDF nie obsługują tego zadania IDE. Dla ESP-IDF zainstaluj gotowy build poleceniem `cmake --install`, zgodnie z opisem powyżej. `Project: Clean` usuwa tylko katalog kompilacji i instalacji aktywnego profilu oraz odpowiadający mu wygenerowany plik IntelliSense. Nie usuwa innych konfiguracji, zarządzanych narzędzi ani źródeł zależności.

Pliki `.vscode` przechowywane w katalogu głównym repozytorium są generowane na podstawie rejestru płytek. Po zmianie rejestru lub zadań sprawdź albo odtwórz pliki generowane:

```bash
scripts/jh generate all --root . --check
scripts/jh generate all --root . --write
```

Skróty wgrywania, monitora szeregowego i sondy debugowej dotyczą wyłącznie projektów firmware. Celowo nie są zdefiniowane dla otwartego katalogu głównego repozytorium.

## Projekty firmware i VS Code

Utwórz projekt, sprawdź jego konfigurację i skompiluj go następującymi poleceniami:

```bash
./scripts/jh ide create-example --root . --output /path/to/project
./vscode/entry/jh-vscode config-dump --project /path/to/project
./vscode/entry/jh-vscode build --project /path/to/project
```

Wygenerowane projekty udostępniają zadania kompilacji, wgrywania, monitorowania, debugowania, OTA i testów dostosowane do płytki. Szczegóły opisują [Praca z projektem firmware](FwProjectWorkflow.md) i [Integracja VS Code](../../vscode/README.pl.md).
