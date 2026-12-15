<a id="skrypty-obsługi-repozytorium-jaszczurhal"></a>

# Skrypty konfiguracji, kompilacji i kontroli repozytorium

*Dostępne również [po angielsku](../en/00_scripts.md).*

Ten rozdział pomaga wybrać skrypt do przygotowania środowiska, kompilacji biblioteki lub aplikacji, uruchomienia testów i zarządzania zależnościami. Obejmuje skrypty z `scripts/` oraz główne polecenia dostępne w innych katalogach repozytorium.

Uruchamiaj polecenia z katalogu głównego repozytorium, chyba że instrukcja wskazuje inny katalog. Szczegóły opcji sprawdzaj przez `--help`. W razie rozbieżności z opisem należy sprawdzić implementację skryptu.

<a id="główne-punkty-wejścia"></a>

## Wybór polecenia

| Cel | Polecenie | Rezultat |
|---|---|---|
| Przygotowanie stacji roboczej Debian/Ubuntu | `./runmefirst.sh` | Instaluje wymagane narzędzia hostowe, toolchain ARM, narzędzia analizy i bezpieczeństwa, obsługę USB oraz integrację z VS Code przez `scripts/install_host_tools.sh`, ten sam skrypt, którego używa linuksowe CI; synchronizuje zarządzane komponenty i konfiguruje hooki Git. |
| Przygotowanie natywnej stacji roboczej Windows | `powershell -NoProfile -ExecutionPolicy Bypass -File .\runmefirst.ps1` | Przygotowuje zarządzane środowisko Pythona w wersji wskazanej przez repozytorium, natywne toolchainy, komponenty źródłowe i ścieżki użytkownika Cortex-Debug, a następnie sprawdza konfigurację hosta Windows. |
| Synchronizacja zarządzanych zależności | `./third_party/update_components.sh` | Pobiera brakujące komponenty, zastępuje zarządzane instalacje niezgodne z wersjami zapisanymi w repozytorium i uaktualnia SBOM, gdy piny zmieniają jego treść. |
| Weryfikacja zależności bez ich zmiany | `./third_party/update_components.sh --verify-only` | Sprawdza wersje wszystkich zarządzanych komponentów, commity, wymagane pliki, brak lokalnych zmian w przypiętych checkoutach (także w submodułach), stan archiwum PMD, zbudowane picotool i cppcheck oraz stempel łańcucha narzędzi RISC-V. |
| Odświeżenie wszystkich wersjonowanych plików generowanych | `python3 scripts/sync_generated.py --write` | Uruchamia generatory funkcji, płytek, wartości domyślnych urządzeń, przykładów, głównego VS Code oraz SBOM i wypisuje każdy plik zmieniony podczas synchronizacji. |
| Weryfikacja wszystkich wersjonowanych plików generowanych | `python3 scripts/sync_generated.py --check` | Uruchamia każdy generator w trybie weryfikacji tylko do odczytu i zgłasza błąd, gdy pliku wynikowego brakuje lub jest on nieaktualny. |
| Pełna kontrola jakości repozytorium | `./runalltests.sh`; przed wysłaniem zmian `./runalltests.sh --commit` | Czyści katalogi robocze bramki i uruchamia wszystkie etapy: testy, kontrole Clang ASan/UBSan/TSan/libFuzzer, Valgrind, analizę statyczną, CPD, kompilacje targetów, bibliotek i przykładów oraz skan podatności. Linuksowe CI wykonuje te same etapy poza kompilacją przykładów. |
| Testy z sanitizerami i fuzzingiem | `scripts/run_sanitizer_fuzz.sh` | Odtwarza konfigurację testów na komputerze i CLI jh z instrumentacją Clang, uruchamia wszystkie testy hosta i natywne testy CLI jh pod ASan/UBSan, natywne testy hosta pod TSan i wykonuje krótkie fuzzowanie parserów sieciowych. |
| Obsługa projektu firmware | `vscode/entry/jh-vscode <action> --project <dir>` w Uniksie lub `vscode/entry/jh-vscode.cmd ...` w Windows | Udostępnia stały interfejs poleceń do kompilacji, wgrywania, monitorowania, wyboru płytki, konfiguracji IntelliSense i czyszczenia używany przez projekty VS Code. |
| Plan kompilacji firmware | `scripts/jh compile --root . --project <dir> --dry-run` (`--json` dla pełnego wyniku) | Wypisuje polecenia configure i build, które uruchomiłby `jh-vscode build`; `--json` dodaje model projektu (pola `config-dump`), drzewa CMake i klucze cache. Polecenie niczego nie uruchamia i nie zmienia plików. |
| Configure kompilacji firmware | `scripts/jh compile --root . --project <dir> --configure-only` | Uruchamia configure CMake, od którego zaczyna `jh-vscode build`, i kończy przed buildem: czyści nieaktualny cache w projekcie albo w `.build` checkoutu, przekazuje zaplanowane środowisko i zapisuje klucze cache dla następnego configure. |
| Kompilacja firmware | `scripts/jh compile --root . --project <dir>` (`--debug` dla buildu debug) | Kompiluje firmware tak jak `jh-vscode build`. Drugi `jh compile` tego samego katalogu artefaktów czeka na pierwszy. Polecenie usuwa stare artefakty, konfiguruje i kompiluje projekt przez CMake, wyjaśnia przepełnienie pamięci przy nieudanym linkowaniu, publikuje `firmware.elf`, `.bin`, `.hex` i `.map` razem z obrazami UF2 i OTA, a na koniec wypisuje podgląd mapy pamięci. |
| Utworzenie bazy poleceń kompilacji firmware | `scripts/jh compile --root . --project <dir> --compile-db` | Zapisuje `compile_commands.json` w katalogu artefaktów. Z opcją `--json` ścieżkę można odczytać z pola `plan.compileDatabase`. |
| Kompilacja biblioteki linkowalnej dla dowolnego targetu | `scripts/build_link_library.sh --target <id>` | Wybiera runner rodziny z `link_libraries/` na podstawie providera builda targetu i przekazuje pozostałe opcje. |
| Kompilacja lub sprawdzenie projektu ESP-IDF | `scripts/jh esp build --root . --project <dir>` (albo `artifacts`) | Ustala metadane targetu i płytki ESP, w razie potrzeby przygotowuje SDK w wersji wskazanej przez repozytorium, kompiluje albo ponownie sprawdza projekt i zapisuje przenośny manifest zawierający wiele obrazów. |
| Wgrywanie projektu ESP-IDF | `scripts/jh esp flash --root . --project <dir> --port <port>` | Ponownie sprawdza istniejący build i wgrywa jego obrazy pod adresy z manifestu. |
| Kompilacja przykładów z repozytorium | `scripts/examples_dispatcher.py build --target <target>` | Kompiluje manifesty przykładów przez `jh compile`. |
| Ręczna kompilacja testów działania na RP | `scripts/build_rp_pico_parity_fixtures.sh` | Kompiluje testy USB wielordzeniowego i SDLogger dla wszystkich obsługiwanych natywnych kombinacji target/runtime. |

<a id="polityka-artefaktów"></a>

### Gdzie powstają pliki wynikowe

Pliki wynikowe kompilacji i testów trafiają do `.build/`, a zarządzane zależności są instalowane w `third_party/`. Ręczną konfigurację CMake również kieruj do `.build/<nazwa>`, na przykład `cmake -S . -B .build/host`. CMake przerywa pracę z komunikatem `[JH-BUILD-DIR]`, gdy katalog kompilacji wewnątrz repozytorium nie leży pod katalogiem `.build`, a pełna kontrola jakości nie przejdzie, dopóki zostaje taki `CMakeCache.txt`. Katalogi kompilacji poza repozytorium, np. projektów korzystających z biblioteki, nie są sprawdzane. Testy Python uruchamiaj poleceniem `python3 tests/test_<nazwa>.py .`; pierwszy argument, który nie jest katalogiem głównym repozytorium, zatrzymuje test, zanim cokolwiek zapisze. Zasady rozdzielania katalogów według platformy i płytki oraz utrzymywania plików generowanych opisuje sekcja [Katalogi kompilacji i pliki generowane](../../pl/FwProjectWorkflow.md#katalogi-budowania-i-pliki-generowane).

<a id="interfejsy-narzędziowe"></a>

## Wspólna konfiguracja narzędzi

W katalogu `config/tooling/` znajdują się wersjonowane dane konfiguracyjne używane przez skrypty, generatory, CMake i narzędzia przygotowujące komputer. Każdy plik JSON ma `schemaVersion: 1` i opisuje jeden obszar konfiguracji:

| Plik danych | Znaczenie |
|---|---|
| `artifacts.json` | Określa nazwy plików metadanych archiwów oraz wersjonowanych plików generowanych. |
| `board_components.json` | Definiuje prawidłowe komponenty płytek, providerów i wzajemnie wykluczające się grupy. |
| `managed_components.json` | Definiuje zarządzane komponenty źródłowe/narzędziowe, metadane walidacji, domyślną kolejność oraz skrypty startowe zgodności. |

Skrypty Pythona odczytują tę konfigurację przez `scripts/tooling_contract.py`, a ścieżki nazwanych plików wynikowych ustalają przez `scripts/repository_layout.py`. Podczas zwykłej konfiguracji CMake nie odczytuje tych plików JSON: korzysta z `cmake/generated/jh_board_components_registry.cmake`, który generator płytek tworzy na podstawie `board_components.json`.

Po zmianie konfiguracji komponentów płytki lub innych danych wejściowych generatora odśwież pliki generowane, a następnie sprawdź ich aktualność:

```bash
python3 scripts/sync_generated.py --write
python3 scripts/sync_generated.py --check
```

Stałe tekstowe protokołu i formatu przechowuj blisko operacji, których dotyczą. W
szczególności jawne argumenty `encoding="utf-8"` dokumentują format tekstu na
dysku i celowo nie są zastępowane globalną stałą tekstową. Komunikaty
skierowane do użytkownika oraz tokeny składniowe używane tylko raz również
pozostają przy kodzie, który je obsługuje.

<a id="orkiestratorzy-na-poziomie-repozytorium"></a>

## Główne skrypty repozytorium

Poniższe skrypty znajdują się poza `scripts/`. Służą do konfiguracji środowiska i wykonywania operacji obejmujących całe repozytorium.

### `runmefirst.sh`

Przygotowuje środowisko na Debianie, Ubuntu i systemach zgodnych z tymi dystrybucjami. Można uruchomić go ponownie, aby uzyskać tę samą konfigurację. Skrypt:

- usuwa drzewo `.build/` repozytorium przed konfiguracją;
- uruchamia `scripts/install_host_tools.sh`, opisany niżej;
- instaluje regułę udev dla dostępu USB BOOTSEL/picotool do RP2040/RP2350
  oraz portu `/dev/ttyACM*` w trybie aplikacji używanego przez automatyczny
  reset przy 1200 bps;
- sprawdza obecność trwałych reguł ograniczonych do sieci LAN dla połączeń
  zwrotnych OTA przez TCP/8266 i odpowiedzi na wyszukiwanie urządzeń przez
  UDP/8266, i pyta przed zmianą zapory sieciowej lub instalacją
  `iptables-persistent`;
- buduje CLI hosta `jh` (`scripts/jh --version`), które configure firmware
  tylko sprawdza;
- konfiguruje hooki Git repozytorium.

Skrypt używa `sudo` dla pakietów systemowych, `/usr/local/bin`, reguły udev
oraz zaakceptowanej przez użytkownika zmiany zapory sieciowej. Pobiera narzędzia i
zależności, więc wymaga dostępu do sieci. Dedykowany skrypt zapory
sieciowej to `scripts/configure_ota_firewall.py`; obsługuje `--check`, jawne
`--interface` / `--network`; zmiany wymagają potwierdzenia lub opcji `--yes`.

### `scripts/install_host_tools.sh`

Instaluje narzędzia kontroli jakości i generowanych projektów: kompilatory,
CMake, Ninja, Python z PyYAML, Java, Valgrind, narzędzia Clang do sanitizerów
i fuzzowania, clang-tidy, clang-format, toolchain Arm z newlib, OpenOCD,
`gdb-multiarch`, obsługę portu szeregowego, libusb, rsync, `osv-scanner` oraz
`cve-bin-tool`. Potem uruchamia `third_party/update_components.sh --no-sbom`,
który buduje też przypięty cppcheck i zostawia SBOM z commita do sprawdzenia
przez bramkę, a na końcu sprawdza każde wymagane polecenie i moduł Pythona. Wołają go `runmefirst.sh` i każdy linuksowy job CI, więc
lokalna kontrola i CI pracują na tym samym zestawie narzędzi. Wydanie `osv-scanner`
i commit upstream `cve-bin-tool` są przypięte w `third_party/osv_scanner_version.conf`
i `third_party/cve_bin_tool_version.conf`, instalowane po sprawdzeniu SHA-256
i wymieniane, gdy zainstalowany jest inny kod; `osv-scanner` trafia do
`/usr/local/bin`, a `cve-bin-tool` przez pipx do `~/.local/bin`, skąd uruchamia
je skan. `cve-bin-tool` jest instalowany z archiwum źródeł; kontrola sprawdza
wersję i skrót archiwum zapisany przez pip w metadanych instalacji.
Opcja `--check` tylko zgłasza brakujące narzędzia i skanery pochodzące z innego
kodu; tak uruchamia go etap `tools`.

### `runmefirst.ps1`

Idempotentna konfiguracja natywnego środowiska Windows. Przed wprowadzeniem
zmian skrypt wyświetla pełny plan. Używa krótkich katalogów narzędzi i kompilacji
w profilu użytkownika, tworzy środowisko Python 3.12 w wersji wskazanej przez
repozytorium, ze sprawdzonym
skrótem pakietu pyserial, synchronizuje komponenty źródłowe i przypięty ccache
oraz odnajduje CMake, Ninja, GNU Arm, GNU RISC-V, OpenOCD i picotool, a potem
buduje CLI hosta `jh` odnalezionym CMake (`-VerifyOnly` tylko sprawdza, czy
jest zbudowane z bieżących źródeł). Zgodne narzędzia systemowe
są używane ponownie, chyba że podano `-Force`. Systemowy OpenOCD jest używany
tylko wtedy, gdy dostępne są także wymagane skrypty interfejsu i targetu. W
przeciwnym razie instalowane jest zarządzane archiwum o zweryfikowanej
autentyczności.

Zapisuje zweryfikowany zestaw plików wykonywalnych, zarządzany Python oraz
krótki katalog główny kompilacji w `.build/windows/host-environment.json` dla
wspólnych narzędzi firmware. Tryb edytora dodatkowo
zachowuje i aktualizuje standardowy `settings.json` użytkownika VS Code o
specyficzne dla Windows ścieżki OpenOCD i GNU Arm dla Cortex-Debug; tworzy
odzyskiwalny plik `.jaszczurhal.bak` przed zmianą istniejących ustawień.

`-VerifyOnly` jest tylko do odczytu. `-ConfigureHost` jawnie zezwala na
naprawę udokumentowanych ustawień długich ścieżek, a `-InstallExtensions`
jawnie zezwala na zmiany profilu VS Code. `-FirmwareOnly` nadal pokazuje
wyniki sprawdzania edytora, lecz traktuje je jako opcjonalne w środowiskach
bez interfejsu graficznego i w CI. Pomija również konfigurację profilu
Cortex-Debug.
`-VerifyOnly` sprawdza skonfigurowane ścieżki debuggera bez zapisywania.
Skrypt nigdy się sam nie podnosi do uprawnień administratora. Zobacz
[Natywna konfiguracja dla Windows](../../pl/windows_setup.md), gdzie opisano
wymagania hosta, polecenia, ścieżki i obecnie obsługiwany zakres.

### `scripts/windows_host_inventory.ps1`

Skrypt diagnostyczny PowerShell 5.1 dla Windows - nie wprowadza zmian.
`runmefirst.ps1` używa go do końcowego sprawdzenia wymagań hosta. Gdy
natywne narzędzie jest dostępne, skrypt wywołuje `jh windows inventory`
i odczytuje JSON w UTF-8. Przed przygotowaniem narzędzia skrypt może
sprawdzić host bezpośrednio. Podaje
wersję kompilacji i architekturę Windows, ustawienia długich ścieżek, Git, Python,
CMake, Ninja, GNU Arm, GNU RISC-V, OpenOCD, picotool, rozszerzenia VS Code
oraz opcjonalne sprawdzenia zakończeń linii w repozytorium. Niepowodzenie
obowiązkowej kontroli daje niezerowy kod wyjścia. `-Json` zwraca
ustrukturyzowane rekordy, `-RepoPath` włącza sprawdzenia checkoutu, a
`-FirmwareOnly`
pokazuje pozycje dotyczące edytora, ale traktuje je jako opcjonalne. Skrypt nie
zmienia konfiguracji hosta i może służyć jako samodzielne narzędzie
diagnostyczne.

### `third_party/update_components.sh`

Główny punkt wejścia do zarządzania zależnościami. Jest to adapter zgodności
dla `scripts/component_manager.py all`, który przetwarza szesnaście
komponentów bazowych w kolejności zależności zadeklarowanej przez
`config/tooling/managed_components.json`:

1. BearSSL
2. cJSON
3. LodePNG
4. TJpg_Decoder
5. FatFs
6. Unity
7. lwIP
8. littlefs
9. BTstack
10. Sterownik Semtech SX126x
11. FreeRTOS-Kernel
12. Pico SDK
13. PMD CPD
14. cppcheck
15. picotool
16. Łańcuch narzędzi RISC-V

ESP-IDF jest siedemnastym zarządzanym komponentem, lecz jest instalowany tylko
na żądanie,
ponieważ jego checkout, rekurencyjne submoduły i narzędzia targetu są duże.
Skrypt obsługi ESP-IDF przygotowuje go przy pierwszym użyciu; dedykowana
konfiguracja jest dostępna przez `scripts/ensure_esp_idf.sh --enable` lub
`JH_ENABLE_ESP_IDF=1`.

Tryb normalny doprowadza każdą zarządzaną instalację do wersji zapisanej w
konfiguracji. `--verify-only` nie wykonuje pobierania, ekstrakcji, zastąpienia
checkoutu ani kompilacji, a odrzuca checkout z lokalnymi zmianami lub plikami
spoza Gita, także w submodułach. Dzięki temu kontrola jakości nie sprawdza
innych źródeł niż te, które pobiera CI. Skrypt obsługi ESP-IDF stosuje tę samą
regułę przed każdą kompilacją. Tryb normalny naprawia taki checkout tylko dla
komponentów oznaczonych jako `clean`. Weryfikacja picotool obejmuje jego wymagane
polecenia oraz możliwości USB/podpisywania włączone przez aktualnie dostępne
zależności. Weryfikacja cppcheck sprawdza zgłaszaną wersję, addon MISRA obok
pliku wykonywalnego i stempel builda.

Po udanej synchronizacji skrypt generuje SBOM od nowa i podmienia
`security/sbom.cdx.json` tylko wtedy, gdy zmieniła się jego treść. SBOM
zapisuje wersję i commit każdego pinu, także pinów odczytanych ze świeżo
zsynchronizowanego checkoutu jhbase, więc zaraz po zmianie pinu drzewo robocze
przechodzi kontrolę SBOM w bramce. `--verify-only` i `--help` nigdy nie
zapisują tego pliku, a `--no-sbom` pomija odświeżenie. `scripts/install_host_tools.sh`
przekazuje `--no-sbom`, dzięki czemu `runmefirst.sh` i każdy linuksowy job CI
zostawiają SBOM z commita, a bramka nadal odrzuca nieaktualny plik.
`runmefirst.ps1` woła menedżer komponentów bezpośrednio i nie zmienia SBOM.

Układ wersji zapisanych w repozytorium i katalogów opisano w dokumencie
[Zarządzane komponenty zewnętrzne](../../../third_party/README.pl.md).

### `runalltests.sh`

Kontrola jakości repozytorium. Jej etapy, wypisywane przez `--list-stages`,
to jedyna lista kontroli: lokalne uruchomienie wykonuje je po kolei, a
linuksowe joby CI uruchamiają te same etapy przez
`--stage NAZWA[,NAZWA...]`, każdy dokładnie raz, po instalacji narzędzi przez
`scripts/install_host_tools.sh`. Wyjątkiem są kompilacje przykładów:
wypisuje je `--list-local-stages` i działają wyłącznie lokalnie. Przed
pierwszym etapem bramka przygotowuje CLI hosta `jh`, które configure firmware
i bibliotek w etapach tylko sprawdza. `tests/test_ci_gate_stages.py` kończy się
błędem, gdy workflow i lista się rozjadą. `--commit [REV]` uruchamia kontrolę
na czystym checkoucie `REV` (domyślnie `HEAD`) w
`~/.cache/jaszczurhal/commit-gate/<id>`, poza repozytorium, żeby narzędzia
uwzględniające `.gitignore` katalogów nadrzędnych go widziały;
uruchamiaj go przed wysłaniem zmian. Komponenty z Gita w wersjach wskazanych
przez repozytorium trafiają tam z tego drzewa przez `rsync`, a zanim ruszy
którykolwiek etap, niezależnie od wyboru, ich weryfikacja odrzuca każdą
lokalną zmianę. PMD i łańcuch narzędzi RISC-V są instalowane
w checkoucie z przypiętych archiwów, a cppcheck i picotool budowane na
miejscu; wszystko zostaje na kolejny przebieg. `--list-libraries` wypisuje target i
płytkę każdego etapu bibliotek. `--clean-artifacts` nie uruchamia żadnego
etapu: usuwa katalogi kompilacji bramki, buildy, które fixture'y ESP-IDF
i testy sprzętowe trzymają we własnym `.build/`, checkouty `commit-gate` po
kopiach repozytorium, których już nie ma, oraz nieaktualne rejestracje
worktree. Przygotowane narzędzia, komponenty, pamięć podręczna kompilatora
i checkouty `commit-gate` istniejących repozytoriów zostają. Opcje `-j N`, `--jobs N` i `-jN` określają
liczbę równoległych zadań kompilacji. Kontrola sprawdza wersjonowane pliki
modułów, płytek, wartości domyślnych urządzeń, przykładów, głównej
konfiguracji VS Code i SBOM przez
`scripts/sync_generated.py --check` i nigdy ich nie przepisuje. Etapy:

1. `tools`: weryfikacja wymaganych narzędzi i zarządzanych komponentów;
2. `repository`: artefakty generowane, metadane wydania i efektywna
   konfiguracja funkcji każdego projektu;
3. `host`: testy hosta, w tym opcjonalny zestaw FreeRTOS POSIX;
4. `sanitizer-fuzz`: testy Clang ASan/UBSan, testy natywne pod
   ThreadSanitizerem i krótkie kontrole libFuzzer;
5. `memcheck`: Valgrind memcheck;
6. `cppcheck`: przypięty build (`scripts/run_cppcheck.sh`);
7. `clang-tidy`: kod hosta/współdzielony w bazach hosta z testami FreeRTOS
   POSIX i bez nich oraz backend STM32 w bazie `JH_STM32_HOST_SANITY`
   kompilatora hosta i w prawdziwej bazie ARM;
8. `cpd`: wykrywanie duplikatów PMD CPD w implementacjach C/C++ utrzymywanych
   w repozytorium oraz w skryptach Python;
9. `stm32`: biblioteki STM32G474 dla kompilatora hosta, ARM i SX1276/SX1278;
10. `rp`: kompilacje RP2040/RP2350, natywnego FreeRTOS i profili funkcji
    RP2040 z walidacją artefaktów;
11. `esp-idf`: czyste kompilacje fixture'ów ESP-IDF dla ESP32-S3/ESP32,
    z porównaniem ich `sdkconfig` z rejestrem zegarów, oraz biblioteka
    ESP32-S3 ze wszystkimi funkcjami;
12. `library-<target>`: biblioteki ze wszystkimi funkcjami dla każdego targetu
    RP i STM32, bez nagłówka projektu oraz dla aplikacji w ścieżce ze spacjami;
13. `examples-<target>`: każda zadeklarowana konfiguracja przykładów dla
    RP2040, STM32G474 i ESP32-S3, tylko lokalnie;
14. `security`: `scripts/check_vulnerabilities.sh` ze skanem CVE na SBOM.

Pełne uruchomienie usuwa na starcie tylko zarządzane drzewa `.build/gate`,
`.build/examples` oraz `.build/tests`; uruchomienie z `--stage` je zostawia,
więc etapy korzystające z tego samego buildu używają go ponownie. Skrypt
kończy działanie po pierwszym nieudanym etapie.
Etap memcheck uruchamia każdy bezpośrednio zarejestrowany natywny test wykonywalny
C/C++ oznaczony jako `memcheck`, w buildzie hosta i w buildzie Debug CLI jh
(`tools/jh`). `MEMCHECK_REQUIRED_TESTS` i `JH_MEMCHECK_REQUIRED_TESTS` zawierają
obowiązkowe, krytyczne podzbiory i zapobiegają niezauważonemu pominięciu tych
testów. Testy
skryptów w Pythonie, CMake i shellu są
wykluczone: opakowanie ich interpretera nadrzędnego mierzyłoby to narzędzie
hosta, a nie skompilowane krzyżowo firmware lub procesy potomne.
Valgrind korzysta ze sprawiedliwego planowania wątków, dzięki
czemu natywne testy schedulera FreeRTOS POSIX są uwzględnione bez zawieszania
się. Postęp CTest jest wyświetlany bez filtrowania zarówno w terminalu,
jak i do `.build/gate/logs/jh_memcheck.log` (`jh_cli_memcheck.log` dla CLI
jh).

### `scripts/run_sanitizer_fuzz.sh`

Wspólny skrypt sanitizerów dla Linuksa, używany przez etap `sanitizer-fuzz`,
lokalnie i w CI. Wyszukuje dostępny toolchain Clang, z numerem wersji w nazwie
lub bez niego, odtwarza konfigurację kompilacji w `.build/`, włącza ASan, UBSan i libFuzzer oraz uruchamia
kompletny zestaw CTest hosta z wykrywaniem wycieków i natychmiastowym
zatrzymaniem po wykryciu niezdefiniowanego zachowania, a następnie wykonuje
krótkie testy fuzz dla parserów HTTP, WebSocket i multipart. Wejście, na
którym któryś z nich zakończy się błędem, trafia do
`<build-dir>/fuzz-artifacts/`. Druga kompilacja
obok pierwszej (`<build-dir>-tsan`) uruchamia natywne testy C/C++ pod
ThreadSanitizerem i zatrzymuje się na pierwszym zgłoszonym wyścigu. Trzecia
kompilacja (`<build-dir>-jh`) uruchamia natywne testy CLI jh pod ASan/UBSan.
`--build-dir`, `--jobs` oraz `--fuzz-runs` wybierają zarządzane wyjście i
obciążenie; `--check-tools` tylko sprawdza dostępność Clanga.

### `scripts/jh`, `scripts/jh.ps1` oraz `scripts/jh_bootstrap.cmake`

Launchery hostowego CLI jh. Oba najpierw budują narzędzie, gdy zmieniło się
którekolwiek z jego wejść, przez wspólny bootstrap `cmake -P`, a potem
uruchamiają opublikowany program z podanymi argumentami; stdout należy do
narzędzia, a bootstrap raportuje na stderr. Bootstrap wymaga CMake co najmniej
3.22, Gita i hostowego kompilatora C11/C++17: GCC albo Clang z Ninja lub Make
na Linuksie, Visual Studio 2019, 2022 lub 2026 albo `cl.exe` w PATH
z `-Generator Ninja` na Windows. CMake starszy niż generator zainstalowanego
Visual Studio (2026 przed CMake 4.2) buduje przez Ninja w środowisku, które
ustawia `vcvarsall.bat` tej instalacji; Ninja pochodzi z PATH albo z instalacji.
To środowisko przejmuje `scripts/jh_msvc_environment.cmake`, zachowując katalogi
ze znakami spoza ASCII, np. profil użytkownika.
Niczego nie pobiera; zarządzane checkouty przygotowują
`scripts/ensure_jhbase.sh`, `scripts/ensure_utf8proc.sh`
i `scripts/ensure_pcre2.sh`.

Klucz buildu obejmuje źródła `tools/jh` oraz pliki spoza `tools/jh`
wymienione w `scripts/jh_tool_inputs.cmake` (czytane przez nie moduły CMake
i pliki pinów, skrypty bootstrapu i rdzeń SHA-256 HAL), zweryfikowane rewizje jhbase, utf8proc
i PCRE2, wariant hosta, kompilator, generator, typ buildu i wersję CMake.
Wynik leży w `.build/host-tools/<wariant>/<klucz>/bin` razem z `manifest.json`
zapisującym te wejścia i SHA-256 programu; ponowne użycie wymaga tego samego
klucza w manifeście i zgodnej sumy pliku, nigdy PATH, numeru wersji ani
czasu modyfikacji. Uszkodzony program albo przerwany build są odbudowywane
od czystego drzewa, a każdy klucz ma własną blokadę, więc równoległe
launchery dzielą jeden build. Po publikacji build usuwa swoje drzewo robocze
i zostawia `JH_KEPT_RESULTS` (opcja `-D`, domyślnie 8) najnowszych wyników
danego wariantu hosta. Starsze klucze, pozostałe po wcześniejszych źródłach,
pinach lub kompilatorach, znikają, chyba że inny proces trzyma ich blokadę
albo, na Windows, wciąż uruchamia ich program. Zostaje kilka, bo migawka
indeksu hooka i drzewo robocze mogą potrzebować różnych kluczy w jednym
katalogu wyjściowym. Ponowne użycie wyniku niczego nie usuwa. Wariant to `linux-<triple kompilatora>`,
`windows-x64` albo `windows-x86` (`-Arch x86` buduje proces 32-bitowy na
Windows x64); przed publikacją narzędzie musi się uruchomić.
`JH_DEPENDENCY_ROOT` bierze zarządzane checkouty z innego checkoutu,
sprawdzone względem pinów tego checkoutu, dzięki czemu wyeksportowane drzewo,
np. migawka indeksu hooka, buduje się bez nich; `JH_OUTPUT_ROOT` publikuje
wynik w innym katalogu, dzięki czemu taka migawka używa narzędzia zbudowanego
już w tym checkoutcie dla tych samych wejść; `JH_JHBASE_DIR` wskazuje
zewnętrzny jhbase, którego zawartość wchodzi do klucza; `JH_BOOTSTRAP_CMAKE`
wybiera program cmake.

`-DJH_VERIFY_ONLY=ON` niczego nie buduje ani nie tworzy: zwraca opublikowany
program zbudowany z bieżących źródeł albo kończy się błędem z poleceniem, które
go przygotuje. Najpierw szuka bieżącego klucza, a potem dowolnego wyniku tego
samego wariantu hosta, którego manifest ma ten sam `sourceKey` (wejścia
i zależności bez kompilatora, generatora, typu buildu i wersji CMake), więc
configure z innym CMake albo `PATH` niż przy przygotowaniu nadal znajduje
narzędzie. Z tego trybu korzystają configure firmware i bibliotek;
`runmefirst.sh`, `runmefirst.ps1`, `runalltests.sh`, `jh-vscode` i dispatcher
przykładów przygotowują narzędzie wcześniej i przekazują jego ścieżkę do CMake
i uruchamianych procesów w `JH_EXECUTABLE`, a `JH_EXECUTABLE_ROOT` wskazuje
checkout. Inny checkout, np. kopia tworzona przez test, pomija je i sprawdza
własne narzędzie. Scenariusze te sprawdza
`tools/jh/tests/check_bootstrap.cmake` w teście `jh_bootstrap` zestawu CTest
narzędzia.

### `vscode/entry/jh-vscode` oraz `jh-vscode.cmd`

Skrypty startowe dla Uniksa i Windows uruchamiają ten sam publiczny punkt
wejścia w Pythonie i wspólny interfejs CLI projektu firmware. Wersja dla
Windows sprawdza dostępność Pythona 3 i przekazuje argumenty CLI oraz kod
wyjścia. Konfiguracja firmware domyślnie używa Ninja, przekazuje
aktywny interpreter Python, eksportuje bazę poleceń kompilacji oraz ustala
ścieżki picotool i toolchainu właściwe dla platformy. Przed configure
przygotowuje CLI hosta `jh` przez bootstrap, tym samym CMake i w tym samym
środowisku, i przekazuje je do configure w `JH_EXECUTABLE`. Natywne drzewa CMake na
Windows używają krótkiego katalogu kompilacji przygotowanego podczas konfiguracji
hosta, a artefakty końcowe zachowują ścieżki zapisane w manifeście.

`debug-tools` podaje zweryfikowany OpenOCD, GDB obsługujący ARM,
katalog główny skryptów oraz konfigurację targetu używaną przez
Cortex-Debug. Generowane ustawienia dla Linuksa wybierają `gdb-multiarch`;
Windows używa GDB GNU Arm zainstalowanego przez skrypt konfigurujący host.

Akcje, opcje,
zabezpieczenia urządzenia oraz zachowanie monitora są udokumentowane
wyłącznie w
[Wejście JaszczurHAL do VS Code](../../../vscode/README.pl.md). Zasady dotyczące
manifestu, wykrywania źródeł, targetu, płytki, cache i artefaktów opisuje
[Proces obsługi projektu firmware](../../pl/FwProjectWorkflow.md).

<a id="skrypty-buildu"></a>

## Kompilacja biblioteki i firmware

### `scripts/build_link_library.sh`

Jeden punkt wejścia dla każdej kompilacji biblioteki linkowalnej. `--target <id>`
wskazuje target z rejestru; skrypt odczytuje jego provider builda przez
`jh target facts` i uruchamia runner rodziny:
`pico-sdk` wybiera `build_rp_pico_lib.sh`, `jh-stm32-baremetal` wybiera
`build_stm32_lib.sh`, a `esp-idf` wybiera `build_esp32_lib.sh`. Pozostałe
opcje są przekazywane bez zmian. Mock hosta nie ma runnera i jest odrzucany.
`--help` bez targetu wypisuje runnery i targety.

Każdy runner przyjmuje `--target`, `--board`, `--all-features`,
`--library-only`, `--freertos`, `--project-config`, powtarzalne `-D`,
`--output`, `--clean` oraz `--jobs`; domyślny katalog wyjściowy to
`.build/static/<target>/<board>/`. `--project-config` wskazuje jeden katalog.
Jego `hal_project_config.h` i definicje `-D` przetwarza `jh config build`
przez adapter `scripts/project_config.py`. CMake używa `jh config cmake`
z tym samym ewaluatorem.

Gdy w tym katalogu leży `device_tree.json`, runner buduje z niego bibliotekę
tak jak projekt firmware: wybór należy do `--assembly` i `--variant`,
`--target` tylko zawęża wybór montażu, a `--board` jest odrzucany. Biblioteka
nie dostaje wtedy domyślnego zestawu funkcji runnera, `--all-features` nie
dodaje sprzętu, a domyślnym katalogiem staje się
`.build/static/<target>/<assembly>/<klucz>/`; klucz wynika z katalogu
konfiguracji, wariantu i żądanych definicji. Obok archiwum leży też
`include/generated/jh_hardware.h`.

### `scripts/build_rp_pico_lib.sh`

Kompiluje JaszczurHAL przy użyciu oficjalnego Pico SDK dla następujących
platform. Skrypt sprawdza, czy target korzysta z Pico SDK, i uruchamia
`jh library build`, które wykonuje opisaną tu kompilację (README `tools/jh`).

| Target skryptu | Platforma Pico SDK | Domyślna płytka |
|---|---|---|
| `rp2040` | `rp2040` | `pico` |
| `rp2350-arm` | `rp2350-arm-s` | `pico2` |
| `rp2350-riscv` | `rp2350-riscv` | `pico2` |

Przed kompilacją przygotowuje Pico SDK i picotool. Opcja `--freertos` dodatkowo przygotowuje FreeRTOS-Kernel, a platforma `rp2350-riscv` wymaga przygotowania narzędzi RISC-V. Argument `--example <directory>` pozwala także skompilować przenośną aplikację; kompilowane są wtedy wszystkie pliki źródłowe przykładu z jego własnym `hal_project_config.h`.

Domyślnie każda kompilacja sprawdza bibliotekę statyczną, artefakty ELF/BIN/UF2,
symbole punktu wejścia rdzenia oraz opcjonalny firmware przykładu.
`--library-only` kompiluje wyłącznie target CMake `JaszczurHAL` i sprawdza, czy
archiwum `libJaszczurHAL.a` nadaje się do linkowania. Domyślny katalog wyjściowy to
`.build/static/<target>/<board>/`.

Ważne opcje to `--target`, `--board`, `--sdk-dir`,
`--toolchain`, `--picotool-dir`, `--picotool-build-dir`, `--example`,
`--freertos`, `--library-only`, `--project-config`, powtarzalne `-D`,
`--output`, `--clean` oraz `--jobs`.
Oba katalogi wyjścia kompilacji muszą pozostać poniżej `.build/`.

### `scripts/build_stm32_lib.sh`

Kompiluje bibliotekę statyczną STM32 przy użyciu narzędzi GNU Arm Embedded. Skrypt sprawdza, czy target jest targetem STM32 bare-metal, i uruchamia `jh library build`, które wykonuje kompilację. `--target` wybiera target STM32 z rejestru (domyślnie `stm32g474`), a `--board` jego profil płytki. Przyjmuje konfigurację projektu, wielokrotne definicje HAL, niestandardowy plik narzędziowy CMake oraz opcjonalną ścieżkę do FreeRTOS-Kernel.

Domyślne wyjście:

```text
.build/static/stm32g474/nucleo-g474re/libJaszczurHAL.a
```

`--freertos` lub jawna definicja `HAL_ENABLE_FREERTOS` wywołuje
`ensure_freertos_kernel.sh` przed konfiguracją CMake. Ważne opcje to
`--target`, `--board`, `--all-features`, `--project-config`, powtarzalne `-D`,
`--freertos`, `--freertos-kernel`, `--output`, `--toolchain`, `--clean` oraz
`--jobs`. `--library-only` jest przyjmowane dla zgodności; ten runner i tak
buduje wyłącznie archiwum.

### `scripts/build_esp32_lib.sh`

Kompiluje bibliotekę statyczną ESP-IDF dla targetu z providerem `esp-idf`
(domyślnie `esp32s3`). Skrypt sprawdza provider i uruchamia
`jh library build`, które kompiluje minimalną aplikację kontrolną
z `link_libraries/esp32_lib/` backendem ESP-IDF polecenia `jh esp`, a następnie publikuje
archiwum komponentu JaszczurHAL jako `libJaszczurHAL.a` i kopiuje
wygenerowane nagłówki płytki do `include/generated/` w tym samym katalogu
builda. Bez `--project-config` archiwum zawiera sam rdzeń runtime;
`--all-features` żąda każdej funkcji z `supportedFeatures` targetu, którą
można wskazać bezpośrednio. `--library-only`, `--freertos` i `--jobs` są
przyjmowane dla zgodności z pozostałymi runnerami i niczego nie zmieniają:
ESP-IDF zawsze linkuje aplikację kontrolną, zawsze dostarcza FreeRTOS i sam
dobiera liczbę zadań. `--idf-dir` wskazuje zewnętrznie zarządzane
repozytorium.

### Polecenia firmware ESP-IDF

Użyj `jh esp`, aby zbudować, sprawdzić lub wgrać firmware. VS Code i dispatcher
przykładów korzystają przy kompilacji z tego samego backendu przez `jh compile`.
Runner bibliotek wywołuje backend bezpośrednio. Źródła i zależności komponentów
określa `config/tooling/esp_idf_components.json`. Dotychczasowe skrypty mogą
wywoływać `scripts/build_esp_idf.py flash`, który uruchamia `jh esp flash`.

| Polecenie | Zachowanie |
|---|---|
| `jh esp build` | Opcjonalnie usuwa wybrane wyjście przy `--clean`, generuje wejścia projektu/płytki/SDK, kompiluje przy użyciu ESP-IDF w wersji wskazanej przez repozytorium, zapisuje informacje o pochodzeniu toolchainu oraz waliduje artefakty. |
| `jh esp artifacts` | Ponownie waliduje dotychczasowe wyniki kompilacji i zapisuje deterministyczny manifest `jh_esp_idf_artifacts.json` bez kompilowania projektu; build z device tree uruchamia jedynie ponownie próby ABI w kompilatorze. |
| `jh esp flash` | Sprawdza istniejący build i przez port podany w `--port` zapisuje każdy obraz pod adresem z manifestu. Opcja `--sha256 <suma>` wymaga manifestu z konkretnego buildu. |

Procesy ESP-IDF uruchamiane przy kompilacji lub wgrywaniu dostają `TMPDIR` wskazujący na
`tmp/` w katalogu builda; runner opróżnia ten katalog przed ich startem i usuwa
go po zakończeniu. Kconfgen z ESP-IDF przy każdej konfiguracji zostawia w
katalogu tymczasowym pusty `kconfgen_tmp*.old`; takie pliki znikają razem z
przebiegiem, zamiast gromadzić się w systemowym katalogu tymczasowym. Przy
wgrywaniu trafiają tam też kopie obrazów. Esptool działa wtedy w katalogu
builda, tak jak przy `idf.py flash`, więc czyta z niego `esptool.cfg`.

`--project` jest wymagane. `--target` domyślnie to `esp32s3`; jego deskryptor
targetu wybiera `waveshare-esp32-s3-zero`, gdy pominięto `--board`.
`--output` może wskazać podkatalog `.build` projektu lub repozytorium albo
podkatalog bezwzględnej ścieżki `JH_MANAGED_BUILD_ROOT` poza oboma drzewami
źródeł. Powtarzalne argumenty `--source` zastępują automatyczne
wykrywanie; w przeciwnym razie skrypt uwzględnia obsługiwane pliki w
katalogu głównym projektu i rekurencyjnie pod `src/`. Powtarzalne
`--include-dir` i `--link-library` dodają katalogi nagłówków dla aplikacji
i gotowe archiwa, które mogą leżeć poza projektem; jh-vscode przekazuje
przez nie `JH_EXTRA_INCLUDES` i `JH_LINK_LIBRARIES` z manifestu, a generowany
opis projektu podaje każde archiwum z jego SHA-256. `--variant <id>`
wybiera wariant zadeklarowany w nagłówku projektu. Powtarzalne argumenty
`--define` służą kompilacjom bibliotek statycznych, `--all-features`
żąda każdej funkcji z `supportedFeatures` targetu, którą można wskazać
bezpośrednio, a `--project-config DIR` czyta `hal_project_config.h` z katalogu
spoza projektu. Funkcje opakowujące cJSON, LodePNG, TJpgDec lub FatFs
sprawiają, że skrypt przygotowuje te zarządzane źródła i dodaje ich katalogi
include do komponentu. `--idf-dir` lub
`JH_ESP_IDF_DIR` wybiera dokładny, zgodny zewnętrzny checkout.
Przy `device_tree.json` akcja `build` najpierw konfiguruje projekt, odczytuje
z `compile_commands.json` polecenie kompilacji komponentu HAL i kończy
konfigurację z ABI i układem struktur, które zgłasza to polecenie, zanim
cokolwiek się skompiluje. Sprawdzenie wygenerowanych plików powtarza pomiar
z tym samym poleceniem.

Skrypt odczytuje bezpośrednio `boards/` i rejestr modułów. Moduły wymagane
przez target są dodawane do ostatecznego zestawu. Moduł żądany bezpośrednio
lub jako zależność, którego nie ma w `supportedFeatures`, powoduje błąd
`[JH-CFG-UNSUPPORTED]`. Lista dozwolonych funkcji ESP32-S3 zawiera wymagany
FreeRTOS, dostarczone flagi peryferiów Fazy 2 oraz graf sieci/usług Fazy 3.
Podstawę tworzą źródła systemu, synchronizacji, GPIO, ADC, prostego PWM,
portu szeregowego/debug oraz timera. Skrypt odpowiada też za ustawienie
`HAL_PROVIDE_APP_ENTRY`, dokładne selektory targetu i płytki, domyślne
wartości generowanego `sdkconfig` oraz kontrolowany graf komponentów.
Zapisuje rozwiązane listy źródeł i zależności do generowanego wejścia CMake,
którego używa komponent ESP-IDF.

Manifest wyjściowy używa ścieżek względnych wobec katalogu builda. Jedynym
wyjątkiem jest bezwzględna ścieżka skryptu `ESPTOOL_WRAPPER`, jeśli build go
użył. Manifest zapisuje uporządkowane obrazy flash i skróty; artefakty kompilacji; dane
targetu, płytki, funkcji, partycji i `sdkconfig`; wersję/commit ESP-IDF;
rzeczywiste wersje kompilatora, CMake, Ninja, IDF Python i esptool; oraz
skrót pliku `tools.json` właściwy dla wybranej wersji.
Projekt testowy fazy 0 zbudujesz poleceniem `scripts/jh esp build --root . --project tests/fixtures/esp_idf_phase0 --source main/phase0_main.c --name jh_esp_idf_phase0`.

### `scripts/build_rp_pico_parity_fixtures.sh`

Kompiluje `tests/hardware/rp_usb_multicore` oraz `tests/hardware/rp_sdlogger`
przez standardowy proces `jh-vscode` dla:

- RP2040/Pico;
- RP2350 ARM/Pico 2;
- RP2350 RISC-V/Pico 2;
- bare-metal i FreeRTOS na każdym targecie.

Czyści wyłącznie dwa zarządzane drzewa kompilacji testów poniżej
`.build/hardware/`. `--jobs N` kontroluje równoległość CMake. Skrypt trzeba
uruchomić jawnie; nie wywołuje go ani `runalltests.sh`, ani CI. Odpowiadające
mu weryfikatory Python wymagają fizycznych płytek, a dla SDLogger - karty SD
SPI.

### `scripts/lib/build_artifacts.sh`

Wewnętrzny moduł powłoki dołączany przez wszystkie trzy skrypty kompilacji.
Definiuje:

- `jh_tool_path <repo>` do wyboru CLI `jh`: `JH_EXECUTABLE`, gdy należy do
  tego checkoutu (bramka przygotowuje go raz), w przeciwnym razie `scripts/jh`;
- `jh_target_facts <repo> <target>` do wypisania faktów targetu przez
  `jh target facts`;
- `jh_link_library_runner <provider>` do wskazania runnera rodziny dla
  providera builda.

Jest to biblioteka, nie samodzielne polecenie.

Po pełne wymagania targetu, opcje, wyjścia oraz ręczne odpowiedniki CMake
zobacz [Kompilacja biblioteki JaszczurHAL](../../pl/lib_compilation.md).

<a id="skrypty-komponentów-zarządzanych"></a>

## Zarządzanie zależnościami

`scripts/component_manager.py` zawiera wieloplatformową implementację operacji
Git `clone`/`fetch` oraz sprawdzania ref, origin i submodułów. Obsługuje również
pobieranie i weryfikację SHA-256 archiwów, rozpakowywanie ZIP/`tar.gz`, atomową
wymianę instalacji, manifesty zawartości i znaczniki wersji. Pliki
`ensure_*.sh` są uniksowymi adapterami zgodności, które przekazują dotychczasowe
argumenty CLI do tego menedżera w Pythonie. Metadane walidacji komponentów,
domyślna kolejność i przypisanie adapterów znajdują się w wersjonowanym modelu
`config/tooling/managed_components.json`.

Dedykowane skrypty wczytują wersje zapisane w
`third_party/*_version.conf`. Normalnie używaj
`third_party/update_components.sh`; wywołuj pojedynczy skrypt tylko dla
konkretnej kompilacji lub do diagnostyki.

<a id="wspólne-zasady-dotyczące-kopii-roboczych"></a>

### Zasady pracy z kopiami źródeł

Katalog zarządzany przez Git zawsze odpowiada dokładnie wskazanemu commitowi.
Jeśli go brakuje, repozytorium jest klonowane ze wskazanego ref. Katalog z innym
commitem albo katalog niebędący repozytorium Git w zarządzanej lokalizacji jest
zastępowany. `--verify-only` zgłasza niezgodność bez wprowadzania zmian.

Zarządzane katalogi oparte na archiwach używają dokładnie określonego skrótu
SHA-256 oraz deterministycznego manifestu wyodrębnionych plików.
Brakująca lub zmodyfikowana instalacja jest zastępowana w trybie normalnym i
odrzucana przez `--verify-only`.

Po przejściowym błędzie sieci skrypt ponawia pobieranie najwyżej trzy razy,
co pięć sekund, a każda próba zaczyna od pustego pliku. Przejściowy błąd to
timeout, nieudane rozwiązanie nazwy hosta, odrzucone lub zerwane połączenie,
transfer zakończony przed zapowiedzianym `Content-Length` oraz odpowiedź HTTP
408, 429, 500, 502, 503 lub 504. Połączenie, które przez 60 sekund się nie
otworzy albo nie odbierze żadnych danych, kończy się timeoutem. Inne błędy HTTP
przerywają pracę od razu, podobnie jak kompletne archiwum z innym SHA-256 niż
w pinie. Na Windows archiwa HTTPS pobiera systemowy `curl.exe` według tych
samych zasad.

Ścieżki FreeRTOS, Pico SDK i picotool dostarczone przez użytkownika są
traktowane jako zarządzane zewnętrznie. Są weryfikowane i nie są zastępowane
przez ich dedykowane skrypty.

### `scripts/ensure_bearssl.sh`

Synchronizuje `third_party/BearSSL` z
`third_party/bearssl_version.conf`, weryfikuje dokładny commit oraz wymagane
nagłówki/źródła i obsługuje `--verify-only`, `--repo-root` oraz `--dir`.
`--enable` i `--force` są akceptowane dla jednolitego interfejsu updatera.

### `scripts/ensure_cjson.sh`

Synchronizuje `third_party/cJSON` z `third_party/cjson_version.conf` i
weryfikuje dokładny commit, licencję, źródła rdzenia oraz źródła narzędziowe.
Opcje są takie same jak w skrypcie BearSSL.

### `scripts/ensure_lodepng.sh`

Synchronizuje `third_party/lodepng` z `third_party/lodepng_version.conf` i
weryfikuje czysty, dokładny commit, licencję, nagłówek oraz implementację.
Opcje są takie same jak w skrypcie BearSSL.

### `scripts/ensure_jpeg.sh`

Synchronizuje `third_party/TJpg_Decoder` z `third_party/jpeg_version.conf` i
weryfikuje czysty, dokładny commit, licencję oraz rdzeń Tiny JPEG
Decompressor. Opcje są takie same jak w skrypcie BearSSL.

### `scripts/ensure_fatfs.sh`

Synchronizuje `third_party/FatFs` z dokładnego commita repozytorium projektu
`jaszczurtd/ff16`, zapisanego w
`third_party/fatfs_version.conf`. Repozytorium zawiera niezmienione
archiwum R0.16 autorstwa ChaN. Skrypt weryfikuje pochodzenie repozytorium,
dokładny commit, wymagane pliki źródłowe oraz licencyjne i obsługuje
`--verify-only`, `--repo-root` oraz `--dir`.

### `scripts/ensure_jhbase.sh`

Synchronizuje `third_party/jhbase` z `third_party/jhbase_version.conf`:
czysty checkout dokładnego commita biblioteki podstaw jhbase. Jej własne
pliki `third_party/*_version.conf` są jedynymi pinami Unity, cppcheck, PMD
i toolchainu RISC-V; to repozytorium nie ma ich kopii i wybiera tylko
katalog instalacji każdego narzędzia (`jhbasePins` w
`config/tooling/managed_components.json`). Skrypt aktualizujący synchronizuje
jhbase przed nimi. `--dir` albo `JH_JHBASE_DIR` wskazuje zewnętrzny checkout,
który jest weryfikowany (dokładny commit, wymagane pliki pinów), lecz nie
zastępowany. HAL nie buduje ani nie linkuje jeszcze samej biblioteki.

### `scripts/ensure_unity.sh`

Synchronizuje `third_party/Unity` z pinu Unity dostarczanego przez jhbase
(`third_party/jhbase/third_party/unity_version.conf`) i weryfikuje czysty,
dokładny commit, pochodzenie repozytorium, licencję oraz źródła rdzenia
frameworka. Opcje są takie same jak w skrypcie BearSSL.

### `scripts/ensure_lwip.sh`

Synchronizuje `third_party/lwip` z `third_party/lwip_version.conf`. Oprócz
dokładnego commita i wymaganych ścieżek, weryfikuje makra
major/minor/revision lwIP względem skonfigurowanej wersji. Opcje
są takie same jak w skrypcie BearSSL.

### `scripts/ensure_littlefs.sh`

Synchronizuje `third_party/littlefs` z
`third_party/littlefs_version.conf`. Weryfikuje dokładny commit, wymagane
źródła rdzenia i licencję oraz skonfigurowaną główną i poboczną wersję API
littlefs. Natywne kompilacje RP i STM32G474 kompilują ten zarządzany
checkout bezpośrednio. Opcje są takie same jak w skrypcie BearSSL.

### `scripts/ensure_btstack.sh`

Synchronizuje `third_party/BTstack` z `third_party/btstack_version.conf`
przez `python3 scripts/component_manager.py component btstack`. Opcje
są takie same jak w skrypcie BearSSL.

### `scripts/ensure_sx126x.sh`

Synchronizuje `third_party/sx126x_driver` z
`third_party/sx126x_driver_version.conf` przez
`python3 scripts/component_manager.py component sx126x`. Weryfikuje czysty,
dokładny commit, licencję Clear BSD, zestaw źródeł bazowego sterownika i
wersji oraz nagłówki HAL/status/rejestry. Opcje odzwierciedlają skrypt
BearSSL.

### `scripts/ensure_freertos_kernel.sh`

Synchronizuje lub weryfikuje FreeRTOS-Kernel oraz jego wymagane porty
RP/STM32. Jeśli nie wystąpi żaden z poniższych warunków, skrypt nic nie robi.
Uruchamia się, gdy:

- podano `--enable`, `--freertos`, `--force` lub `--verify-only`;
- `EXTRA_HAL_DEFINES` zawiera `HAL_ENABLE_FREERTOS`; lub
- `HAL_ENABLE_FREERTOS` jest obecne w środowisku.

`--kernel-dir` oraz `JH_FREERTOS_KERNEL_DIR` wybierają zewnętrzny checkout,
który jest weryfikowany, ale nie zastępowany. Zarządzane submoduły oraz
wersja jądra są również sprawdzane. Natywne, bezpośrednie integracje CMake
RP i STM32G474 wywołują `scripts/component_manager.py` bezpośrednio; ten
skrypt shell jest punktem wejścia zgodności używanym przez skrypty
kompilacji biblioteki statycznej.

### `scripts/ensure_pico_sdk.sh`

Synchronizuje lub weryfikuje oficjalny Pico SDK i inicjalizuje submoduły
wymienione w `third_party/pico_sdk_version.conf`. Jest włączany przez
`--enable`, `--native`, `--force`, `--verify-only` lub
`JH_ENABLE_PICO_SDK`.

`--sdk-dir` oraz `JH_PICO_SDK_DIR` wybierają zewnętrzny checkout.
`--no-submodules` pomija skonfigurowaną inicjalizację submodułów, natomiast
`--with-submodules "A B"` nadpisuje listę dla tego wywołania.

### `scripts/ensure_picotool.sh`

Synchronizuje źródła picotool i kompiluje plik wykonywalny względem
wybranego Pico SDK. Źródło znajduje się pod `third_party/picotool`; pliki
generowane oraz plik wykonywalny domyślnie trafiają do
`.build/tools/picotool/`.

Jest kompilowany ponownie, gdy zmieni się checkout źródeł, wersja podawana
przez picotool jest błędna, obsługa USB staje się dostępna lub SDK zapewnia
obsługę podpisywania, której brakowało w starszej kompilacji. `--rebuild`
wymusza czystą, ponowną kompilację. `--verify-only` sprawdza zarówno źródło, jak i
plik wykonywalny bez ich zmiany.

Skrypt jest włączany przez `--enable`, `--build`, `--force`,
`--verify-only`, `--rebuild` lub `JH_ENABLE_PICOTOOL`. Jego katalog
kompilacji musi pozostać poniżej `.build/`.

### `scripts/ensure_pmd.sh`

Instaluje lub weryfikuje binarną dystrybucję PMD 7.26.0 wskazaną przez jhbase w
`third_party/jhbase/third_party/pmd_version.conf`. Menedżer weryfikuje plik ZIP na podstawie
SHA-256,
śledzi pełny manifest rozpakowanych plików, wybiera skrypt startowy dla danej
platformy i sprawdza wersję podaną przez PMD. Wymagane jest środowisko Java;
`runmefirst.sh` dla Linuksa instaluje domyślny runtime bez interfejsu
graficznego.

### `scripts/ensure_cppcheck.sh`

Buduje cppcheck z commita tagu przypiętego przez jhbase w
`third_party/jhbase/third_party/cppcheck_version.conf`. Źródła trafiają do `third_party/cppcheck`,
a build do `.build/tools/cppcheck/`; jego `bin/` zawiera plik wykonywalny razem
z `cfg/`, `addons/` i `platforms/`. Wyniki analizy i addon MISRA zmieniają się
między wydaniami cppcheck, dlatego bramki używają tego builda zamiast pakietu
z dystrybucji i na każdym hoście dają te same wyniki.

Przebudowuje go, gdy zmieni się checkout, plik wykonywalny zgłasza inną wersję,
brakuje addonu MISRA albo stempel builda nie pasuje już do pinu i opcji
kompilacji. `--rebuild` wymusza czysty build; `--verify-only` sprawdza checkout
i build bez ich zmiany. Build wymaga CMake, kompilatora C++ i Pythona i działa
tylko na Linuksie.

### `scripts/ensure_riscv_toolchain.sh`

Instaluje gotowy łańcuch narzędzi `riscv32-unknown-elf` firmy Raspberry Pi
w wersji, którą jhbase wskazuje w
`third_party/jhbase/third_party/riscv_toolchain_version.conf`, dla natywnego
targetu `rp2350-riscv`. Dobiera archiwum
wydania do architektury hosta i rozpakowuje je do
`third_party/riscv-toolchain`, zapisuje stempel komponentu oraz weryfikuje
główną wersję GCC.

Jeśli plik wykonywalny, manifest zawartości, tożsamość archiwum lub stempel
różnią się od konfiguracji zapisanej w repozytorium, tryb normalny zastępuje instalację.
`--verify-only` nie wykonuje pobierania ani ekstrakcji. Archiwa o
zweryfikowanej autentyczności są dostępne dla Linuksa x86-64 i AArch64 oraz
natywnego Windows AMD64.

<a id="skrypty-przykładów-i-wsparcia-vs-code"></a>

## Przykłady i integracja z VS Code

### `scripts/examples_dispatcher.py`

Traktuje każdy katalog w `examples/` jak zwykły projekt: jego
`hal_project_config.h` deklaruje platformy, funkcje i warianty, a pisany
ręcznie `.vscode/jaszczurhal.project.json` zawiera ustawienia narzędzi.
Skrypt udostępnia cztery subpolecenia:

| Polecenie | Zachowanie |
|---|---|
| `generate` | Zapisuje `settings.json`, `tasks.json`, `launch.json`, `keybindings.reference.json` i `extensions.json` każdego przykładu oraz `vscode/examples`. Nigdy nie zapisuje manifestu. |
| `check` | Kończy się niepowodzeniem, gdy któryś z tych plików różni się od wyniku `generate` albo gdy manifest zawiera konfigurację projektu. |
| `list` | Wypisuje każdy przykład z platformami i wariantami, dla których się kompiluje. |
| `build` | Kompiluje przez `jh compile` wszystkie konfiguracje wybranych przykładów dla jednej platformy. |

`build` wymaga `--target` z jedną z wartości `rp2040`, `rp2350-arm`,
`rp2350-riscv`, `stm32g474` lub `esp32s3`. Powtarzalne `--example` ogranicza
uruchomienie, `--jobs` kontroluje równoległe projekty przykładów, a
`--verbose` zapisuje wywołane polecenia w logach poszczególnych przykładów.
Konfiguracja to zadeklarowana platforma z kompilacją bazową albo jednym
wariantem; pary zatrzymane w nagłówku przez `#error` są pomijane. Każdy
przykład kompiluje się dla płytki, którą jego manifest wybiera dla danej
platformy. Przykład z `device_tree.json` kompiluje każdy montaż tej platformy
z każdym wariantem przez `jh compile --assembly`. Polecenie `list` pokazuje je
jako `<target>/<assembly>`. Lokalny wybór nie zawęża żadnej z tych list.
`jh compile` sprawdza manifest artefaktów podczas każdego builda ESP-IDF.

Etapy `examples-<target>` skryptu `runalltests.sh` uruchamiają `build` dla
`rp2040`, `stm32g474` i `esp32s3`. Aktualną macierz pokazuje `list`, dlatego ta strona nie podaje
liczby konfiguracji. Przykłady RISC-V WiFi pozostają wykluczone, dopóki
RP2350 RISC-V + CYW43 jest nieobsługiwane.

Macierz targetów, interfejs aplikacji i polecenia kompilacji opisano w dokumencie
[Przykłady JaszczurHAL](../../../examples/README.pl.md).

### `scripts/sync_generated.py`

Jeden skrypt obsługuje wszystkie wersjonowane pliki generowane. `--write`
odświeża rejestr funkcji, statyczny rejestr płytek, wartości domyślne typów
urządzeń, pliki VS Code przykładów, główne pliki VS Code oraz SBOM repozytorium.
Trzy pierwsze dają `jh generate features`, `jh generate boards`
i `jh generate device-defaults`, uruchamiane przez launcher `scripts/jh`
(`scripts/jh.ps1` na Windows), który najpierw buduje narzędzie, gdy zmieniły
się jego wejścia; pozostałe kroki to skrypty Pythona. `--check` wywołuje ich tryby weryfikacji tylko do odczytu
i kończy się niepowodzeniem, jeśli brakuje pliku wyjściowego albo jest on
nieaktualny. Przed uruchomieniem skrypt zapisuje stan plików wersjonowanych oraz
nieignorowanych, a po zakończeniu wypisuje wykryte zmiany.
`--report-file <path>` zapisuje tę końcową listę również do pliku dla skryptów,
takich jak `runalltests.sh`.

Wyliczanie plików również przechodzi przez launcher: `jh repository files`
otrzymuje bezwzględną ścieżkę Gita znalezioną w PATH. Wyjście rozdzielane NUL
zachowuje bajty nazw, wybór plików wersjonowanych i niewersjonowanych oraz
reguły ignorowania Gita.

### `scripts/generate_board_config.py`

Udostępnia importującym go narzędziom Pythona deskryptory targetów, płytek
i ich cech w `boards/` w postaci sprawdzonej przez `jh board list`, każdy
rejestr czytany raz na proces, dopóki jego pliki się nie zmienią, oraz pliki
jednej kompilacji z `jh board config`
([README jh](../../../tools/jh/README.pl.md#rejestr-płytek)). `build_outputs()`
zwraca te pliki dla targetu i płytki; `generate()` zapisuje je dla kompilacji
ESP-IDF bez device tree. Buildy z device tree używają bezpośrednio
`jh hardware resolve` i `finalize`. Skrypt nie ma wiersza poleceń:
CMake i `scripts/sync_generated.py`
wołają `jh` bezpośrednio.

### `scripts/generate_hal_features.py`

Daje importującym go narzędziom Pythona zamkniętą przestrzeń nazw
`HAL_ENABLE_*` / `HAL_DISABLE_*` i niezależny od targetu graf zależności pod
`config/features/` w postaci sprawdzonej przez `jh feature list` oraz
rozwiązania żądań z `jh feature resolve`
([README jh](../../../tools/jh/README.pl.md#rejestr-funkcji)); każdy rejestr
czyta raz na proces, dopóki jego pliki się nie zmienią. Jego `--lint`
uruchamia `jh feature lint` i dodaje lint efektywny. Wersjonowany, produkcyjny
nagłówek C i mechanizm rozwiązywania zależności w CMake generuje
`jh generate features`
([README jh](../../../tools/jh/README.pl.md#rejestr-funkcji)), uruchamiany
przez `scripts/sync_generated.py`. Wywołanie wymaga `--lint`, który akceptuje
powtarzalne argumenty `--input-root`. `jh feature lint` sprawdza definicje modułów w każdym
`hal_project_config.h`, we wszystkich gałęziach i wariantach, pod kątem
nieznanych symboli, nieobsługiwanych wartości `=0` oraz bezpośrednich żądań
symboli pochodnych. Zgłasza też nagłówki, których mechanizm odczytu
konfiguracji projektu nie potrafi przetworzyć. Manifest projektu zawierający
konfigurację projektu jest zgłaszany z diagnostyką `[JH-CFG-MANIFEST]`.
Wykryte problemy domyślnie kończą polecenie niepowodzeniem; `--report-only`
jest jawnym, ręcznym trybem diagnostycznym.

`--effective` wywołuje `jh feature lint --effective`. Implementacja C
rozwiązuje każdą konfigurację, dla której projekt się kompiluje, współdzieląc
rejestry funkcji, płytek i sprzętu w jednym procesie. Sprawdza każdy
zadeklarowany target z kompilacją bazową i każdym wariantem, pomijając pary
odrzucone przez `#error`. Płytki pochodzą z manifestu; lokalny stan wyboru
płytki nie jest odczytywany. Projekt z `device_tree.json` daje każdy montaż
z każdym wariantem, a jego rekordy podają też `assembly`.

Dla każdej konfiguracji sprawdza ograniczenia oraz powtórzone żądania modułów. Plik `.vscode/jaszczurhal.project.json` oznacza projekt.

Niepowiązany z manifestem `hal_project_config.h`, który żąda co najmniej jednego modułu HAL, jest przetwarzany dla każdej zadeklarowanej w nim platformy (bez platformy, gdy nie deklaruje żadnej), z kompilacją bazową i każdym wariantem. Samodzielne nagłówki bez żądań modułów i manifesty referencyjne są jedynie analizowane składniowo, bez rozwiązywania konfiguracji.

`--resolution-output <path>` zapisuje deterministyczne `requestedFeatures`,
`resolvedFeatures`, skróty pełnego zbioru zależności oraz pochodzenie żądań
bezpośrednich dla każdej efektywnej konfiguracji. Test rejestru zamraża skrót macierzy w
`config/effective-features-baseline.json`. Każdy rekord opisuje sprawdzoną,
unikalną krotkę target/płytka/żądanie dla preprocesorów C oraz sprawdzony,
unikalny zestaw żądań dla niezależnego od targetu mechanizmu CMake.

Generowany nagłówek C jest dołączany przez `hal_config.h` i rozwija każdą
niezależną od targetu, przechodnią implikację. Jego generowana sekcja
`HAL_CONFIG_VERBOSE` wypisuje każdy aktywny, zarejestrowany moduł po
uruchomieniu pozostałych reguł konfiguracji. Generowany mechanizm CMake
udostępnia ten sam pełny zbiór do wyboru źródeł i zależności RP oraz
STM32G474. Skrypt ESP-IDF również rozwiązuje wszystkie zależności, a następnie
sprawdza listę dozwolonych `supportedFeatures` targetu przed skonfigurowaniem
minimalnego grafu komponentów określonego przez konfigurację.

Generowanie płytki
używa rozwiązanego zestawu dla `featureHash` i sygnatury linkowania,
zachowując przy tym zestaw bezpośredni jako `requestedFeatures`.

`jh-vscode` rozwiązuje rejestr dla nagłówka projektu przetworzonego dla
aktywnej platformy i wariantu,
udostępnia wynik przez `featureResolution` i używa ostatecznego zestawu podczas
wstępnej kontroli oraz podejmowania decyzji OTA. Bezpośrednie żądania przekazuje do
CMake.

Warunkowe wartości domyślne, wybór providera, sprawdzanie cech płytki
oraz ograniczenia targetu pozostają w `hal_config.h`. Etap `repository`
sprawdza oba artefakty przez `scripts/sync_generated.py --check` i uruchamia
ścisłą analizę konfiguracji źródłowej i wynikowej,
a CI publikuje deterministyczny raport. Zainstalowane pakiety RP i STM32G474 zawierają
generowane nagłówki modułów i płytki, rozwiązany JSON płytki, nagłówek sygnatury
linkowania oraz źródło referencyjne; projekt korzystający bezpośrednio z
kompilatora może skompilować i zlinkować te artefakty bez wywoływania Pythona.

### `scripts/project_config.py`

Udostępnia narzędziom Pythona natywne polecenia konfiguracji projektu.
Nagłówek oblicza `jh config inspect`, tak jak zrobiłby to preprocesor C;
`jh config build` wybiera target i wariant oraz zbiera żądania funkcji
wraz z ich źródłami. Czytnik i jego 64-bitową arytmetykę opisuje
[README jh](../../../tools/jh/README.pl.md#konfiguracja-projektu). Moduł
zamienia wyniki na obiekty dla `jh-vscode`, lintera funkcji, skryptu ESP-IDF,
generatora zadań VS Code i dispatchera przykładów. Narzędzie bierze
z `JH_EXECUTABLE` (chyba że `JH_EXECUTABLE_ROOT`
wskazuje inny checkout) albo przygotowuje przez bootstrap i udostępnia obie
zmienne uruchamianym procesom.

Podpolecenie `cmake` przekazuje argumenty do `jh config cmake`. To natywne
polecenie sprawdza żądane funkcje i zapisuje funkcje, definicje, targety,
warianty i wartości makr jednej kompilacji jako plik CMake. CMake wywołuje
je bezpośrednio, bez tego adaptera i Pythona, po sprawdzeniu przygotowanego
programu; configure nie buduje narzędzia. Wartość spoza
zakresu 64 bitów albo ponad limit `jh` nie ma liczby i błędem kończy się tylko
odczyt tej wartości przez `jh_project_value()`; błędny literał w dowolnej
wartości przerywa configure. Diagnostyka używa prefiksów
`[JH-CFG-TARGET]`, `[JH-CFG-VARIANT]`, `[JH-CFG-ERROR]` i `[JH-CFG-SCOPE]`.
Zasady dotyczące nagłówka opisuje część
[platformy i warianty](../../pl/FwProjectWorkflow.md#platformy-i-warianty).

### `scripts/device_tree_project.py`

Moduł odczytuje listę montaży z katalogu konfiguracji z `device_tree.json`
i wybiera jeden według zasad z części
[projekty z device_tree.json](../../pl/FwProjectWorkflow.md#projekty-z-device-tree).
Odczytuje konfigurację projektu z `jh_hardware.h` wybranego montażu i udostępnia
macierz kompilacji montaż × wariant zwracaną przez `project_config.py`.
Korzystają z niego `jh-vscode`, dispatcher przykładów, linter funkcji
oraz obsługa bibliotek w VS Code.

Runnery bibliotek pobierają nazwę katalogu kompilacji z `jh library key`.

### `scripts/device_tree_check.py`

Moduł importowany przez `jh-vscode check-hardware`. Rozwiązuje każdy montaż
z `device_tree.json` projektu tak jak build, zachowuje pierwszy błąd każdego
z nich, błąd wspólny dla kilku montaży zgłasza raz i umieszcza każdy błąd
w linii i kolumnie elementu JSON wskazanego przez jego JSON Pointer. Podaje też
pliki, które obserwuje kontrola w trybie `--watch`: `device_tree.json`
i wymienione w nim bindingi projektu.

### `scripts/board_registry.py`

Udostępnia innym skryptom sprawdzone dane platform i płytek z `boards/`. Korzystają z niego `jh-vscode`, generatory projektów i narzędzia obsługujące przykłady. Moduł nie ma własnego rejestru; źródłem danych pozostają deskryptory.

`build_link_library.sh` wybiera runner przez `jh target facts`, a dostępne
targety wyświetla przez `jh target list`.

### Schematy sprzętu i typy komponentów

Moduły C w `tools/jh/json` i `tools/jh/hardware` czytają dane sprzętu
z `config/hardware/`. `jh hardware resolve` sprawdza schemat, typy
komponentów, zakresy właściwości, połączenia, funkcje, cechy sprzętowe oraz
rekurencyjne rozwijanie dzieci. Odrzuca powtórzone klucze JSON i liczby
nieskończone przed walidacją. Diagnostyka używa kodów `JH-HW-*` i wskaźników
JSON z [formatu drzewa urządzeń](../../pl/device_tree_format.md).
Katalog łączy bindings HAL z `config/hardware/bindings/` oraz bindings
projektu wymienione w `device_tree.json`.

### `jh hardware`

Rozwiązuje `device_tree.json` z katalogu konfiguracji do sprzętu jednego
montażu, według [formatu drzewa urządzeń](../../pl/device_tree_format.md).
`list --config-dir DIR` wypisuje montaże jako JSON. `resolve` wybiera montaż
(`--assembly` albo `--target`, gdy pasuje jeden montaż) i zapisuje
`jh_hardware.h` oraz `jh_hardware_resolved.json`. `finalize` czyta ten model
i odrzuca go, gdy któreś wejście zmieniło się od `resolve` albo nagłówek nie
jest tym, który daje model. Potem odczytuje
`hal_project_config.h` po `jh_hardware.h`, z `--variant` i `--define`,
sprawdza, czy żądane funkcje mają swój sprzęt, i zapisuje `jh_board_config.h`,
`jh_hardware_config.cmake`, `jh_hardware_config.json`, sygnaturę linkowania,
przenośne dane pakietu `jh_hardware_package.cmake` oraz `generation.d`.
`identity` wypisuje wybór, `hardwareSha256` i `configSha256` jednej
konfiguracji bez zapisywania wyników. Z `--compiler` i `--compiler-flag=...`
`finalize` i `identity` dodają do konfiguracji ABI i układ struktur, które
kompilator zgłasza dla tych flag. Nieudane polecenie wypisuje jedną
diagnostykę (kod, plik, wskaźnik JSON) i usuwa wyniki, które miało zapisać;
nieudane `resolve` usuwa też to, co `finalize` zapisało dla wcześniejszego
modelu. Wyniki muszą leżeć w katalogu `.build`.

Buildy wywołują generator przez `cmake/jh_hardware_config.cmake`. Aplikacja
linkująca zainstalowany pakiet z device tree korzysta z `jh_link_hal_package()`
z `cmake/jh_hal_package.cmake`, które porównuje skrót konfiguracji pakietu
z tym, który generuje sama aplikacja.

### `jh clock`

`jh clock list` czyta `config/hardware/clocks/<target>.json` i rejestr
płytek. Wypisuje drzewa zegarów, ich komponenty płytek STM32G474 oraz powody,
dla których płytka nie może pracować z drzewem. Generator sprzętu korzysta
z tego samego rejestru C. Rejestr sprawdza
`jh clock check`: częstotliwości wyjściowe każdego drzewa muszą wynikać z jego
parametrów, każda płytka musi mieć źródła zegara domyślnego drzewa każdego
z jej targetów, drzewa muszą zgadzać się z nagłówkami startowymi STM32G474
i domyślnymi ustawieniami przypiętego Pico SDK, a żaden plik kompilacji HAL
ani przykład nie może nadpisywać makra zegara Pico SDK. Opcja
`--esp-sdkconfig TARGET=PATH`, którą można powtórzyć, porównuje dodatkowo
`sdkconfig` kompilacji ESP-IDF z domyślnym drzewem `TARGET`; etap bramki
`esp-idf` przekazuje konfiguracje swoich kompilacji fixture'ów. Oba polecenia
opisuje [README jh](../../../tools/jh/README.pl.md).

### `scripts/tooling_contract.py` oraz `scripts/repository_layout.py`

Moduły do wczytywania wersjonowanych modeli danych z
`config/tooling/`. `tooling_contract.py` waliduje wspólny schemat i pola o
zadeklarowanych typach; `repository_layout.py` udostępnia nazwane metadane
archiwów oraz wersjonowane ścieżki plików generowanych. Katalogi domenowe pozostają
oddzielnymi dokumentami JSON zamiast jednego globalnego modułu tekstowego.
Wykaz danych, polecenia generujące pliki oraz zasady utrzymania formatu są
zdefiniowane w [Interfejsach narzędziowych](#interfejsy-narzędziowe).

### `scripts/vscode_task_config.py`

Moduł źródłowy używany do generowania rozszerzeń VS Code, opisu
skrótów klawiszowych, definicji zadań, pola wyboru płytki oraz
zarządzanych profili Cortex-Debug. Udostępnia również funkcje migracji i
synchronizacji używanych przez `sync-board-picker`. Generowane projekty,
samodzielny generator projektów oraz testy aktualności plików generowanych importują te funkcje
zamiast utrzymywać osobne szablony JSON. Zachowanie widoczne dla użytkownika
każdego generowanego zadania jest udokumentowane w
[Generowanych zadaniach VS Code](../../../vscode/README.pl.md#generowane-zadania-vs-code).

Przy zmianie nazwy zadania zarządzanego zmień jego etykietę w tym module,
zapisz starą etykietę w `config/tooling/vscode_task_aliases.json` i
wpisz aktualną etykietę jako jej wartość. Skieruj też wszystkie wcześniejsze
aliasy tego zadania bezpośrednio na aktualną etykietę. Jedno wywołanie
`scripts/examples_dispatcher.py generate` przepisuje najpierw
`vscode/examples/tasks.json`, a potem workspace'y przykładów.
`jh ide vscode sync` zastępuje stare zadanie i aktualizuje odwołania do niego
w zależnościach zadań oraz w konfiguracjach uruchamiania, także odwołania
zapisane jako obiekty `{"type": ..., "task": ...}` i te w sekcjach
`windows`, `linux` oraz `osx`.

### `vscode/tools/create-vscode-example.py`

Generuje samodzielny projekt firmware obsługiwany przez wspólny mechanizm
kompilacji, wraz z manifestem,
aplikacją blink, konfiguracją projektu HAL, konfiguracją uruchamiania,
współdzielonymi poleceniami zadań dla Uniksa/Windows, rekomendacjami
rozszerzeń oraz opisem skrótów klawiszowych. Generowane ustawienia VS
Code obejmują `cmake.configureSettings` dla początkowego targetu i płytki,
co pozwala CMake Tools bezpośrednio skonfigurować ten mechanizm.
`--target` i `--board` wybierają początkowy profil. `--force`
zastępuje wyłącznie pliki zarządzane przez generator w żądanym
katalogu projektu; `--dry-run` wypisuje ścieżki bez ich zapisywania.

### `vscode/tools/manage_vscode_extensions.py`

Odczytuje współdzieloną listę rekomendacji rozszerzeń i sprawdza wybrany
profil VS Code przy pomocy `code --list-extensions`. Tryb domyślny jest
tylko do odczytu i kończy się niezerowym kodem, gdy brakuje rekomendacji.
`--install` wypisuje brakującą listę i prosi o potwierdzenie przed
wywołaniem `code --install-extension`. `--install --yes` zapisuje jawną,
nieinteraktywną zgodę. Polecenie weryfikuje kompletną listę po instalacji.
`--code` oraz `JH_VSCODE_CODE` wybierają konkretne polecenie VS Code.

### `vscode/tools/configure_cortex_debug.py`

Odczytuje zweryfikowany `host-environment.json` dla Windows, sprawdza, czy
istnieją pliki wykonywalne OpenOCD, GNU Arm GCC oraz sąsiadującego GDB, i
łączy ich ścieżki bezwzględne ze standardowym profilem użytkownika VS Code jako
ustawienia Cortex-Debug właściwe dla Windows. Podczas aktualizacji zachowywane są
niepowiązane ustawienia JSONC, komentarze, zagnieżdżenie oraz przecinki
końcowe. Tworzy `settings.json.jaszczurhal.bak` przed zmianą istniejącego
profilu i zastępuje plik ustawień atomowo. `--check` jest tylko do odczytu,
`--yes` potwierdza nieinteraktywną aktualizację, a `--settings` obsługuje
jawnie wybrany profil VS Code lub fixture testowy. `runmefirst.ps1` wywołuje
tego skrypt automatycznie poza trybem `-FirmwareOnly`.

### `scripts/configure_ota_firewall.py`

Wywołuje `jh ota firewall`, które sprawdza i konfiguruje trwały dostęp
przychodzący dla
połączenia zwrotnego OTA i odpowiedzi na wyszukiwanie urządzeń po stronie
hosta. Współdzielony punkt wejścia wybiera backend Linux lub Windows, znajduje
sieć RFC1918 na domyślnym interfejsie IPv4, zawęża reguły do tego interfejsu i
podsieci, i domyślnie wybiera port 8266. W Linuksie dopuszcza TCP dla
połączenia zwrotnego oraz UDP na tym samym porcie, na którym host odbiera
odpowiedzi na zapytanie broadcast. Urządzenie odpowiada ze swojego adresu,
więc zapora śledząca połączenia nie wiąże tej odpowiedzi z zapytaniem i
odrzuca ją, jeśli ten port UDP nie jest dopuszczony. Ponowne uruchomienie
skryptu dodaje regułę UDP na hoście skonfigurowanym wcześniej tylko dla
połączenia zwrotnego.
Aktywne instalacje UFW i firewalld używają swojej natywnej, trwałej
konfiguracji. Jeśli nie są dostępne, Linux używa `iptables-nft`/`iptables` z
`iptables-save` oraz loadera rozruchowego `netfilter-persistent`,
włączanego przez systemd, gdy jest dostępny.
Niefiltrowana polityka `INPUT` już zezwala na oba rodzaje ruchu i nie wymaga
dodatkowego pakietu ani reguły.

W Windows backend akceptuje wyłącznie aktywną sieć, której profil
połączenia to `Private`. Zarządza jedną nazwaną, przychodzącą regułą
Windows Defender Firewall ograniczoną do tego profilu, aliasu interfejsu,
podsieci źródłowej RFC1918, TCP oraz wybranego portu lokalnego. Windows
Defender Firewall domyślnie przepuszcza unicastową odpowiedź na zapytanie
broadcast, więc backend Windows nie dodaje reguły UDP. Inspekcja i
planowanie działają bez podniesionych uprawnień; zastosowanie reguły wymaga,
by wywołujący ponownie uruchomił polecenie w już podniesionym PowerShell.
Bez podniesionych uprawnień polecenie kończy się kodem 2, zanim zapyta o zgodę.
Skrypt nigdy nie uruchamia procesu z podniesionymi uprawnieniami ani nie
zmienia profilu sieciowego.

Tryb interaktywny pokazuje zakres reguły i ewentualną instalację pakietu,
zapis reguł IPv4 oraz włączenie usługi przed prośbą o zgodę. Na Linuksie
polecenie sprawdza dostępność uprawnień sudo przed pytaniem o zgodę. Jeśli
zwróci kod 2 i podpowie `sudo -v`, uruchom `sudo -v` i ponów polecenie
zapory. Instalacja pakietów w `runmefirst.sh` może trwać dłużej niż ważność
zapamiętanych uprawnień sudo, dlatego skrypt uruchamia `sudo -v` tuż przed
tym krokiem. Jeśli konfiguracja zapory i tak zostaje odłożona, skrypt
wypisuje polecenie do uruchomienia później (`scripts/jh ota firewall`)
i przechodzi do instalacji hooków Git.
`--check` jest tylko do odczytu, `--dry-run` wypisuje kompletny
plan, `--interface` oraz `--network` nadpisują automatyczne wykrywanie
trasy, `--port` wybiera inny, stały port OTA hosta, a `--yes` obsługuje
świadome, nieinteraktywne wprowadzenie zmian. Akceptowane są wyłącznie sieci
IPv4 RFC1918, a konfiguracja odmawia wystawienia portu już używanego przez
inny proces.

### `jh artifact`

CMake wywołuje `jh artifact package-ota`, żeby dodać nagłówek OTA
JaszczurHAL do pliku BIN aplikacji. Nagłówek zawiera identyfikator platformy,
przesunięcie we flash, generację, wersję i skrót SHA-256 danych. Polecenie
`jh ota upload` podpisuje gotowy kontener hasłem projektu. Pakowanie
przyjmuje pliki BIN aplikacji o rozmiarze do 32 MiB.

`jh artifact check-uf2-range` sprawdza, czy obraz zaczyna się na początku
swojego obszaru flash i mieści się w jego granicach. `jh artifact merge-uf2`
łączy bootloader i aplikację, odrzuca sprzeczne strony i numeruje bloki
według adresów. Każdy plik UF2 może mieć do 128 MiB. Wyniki kompilacji
trafiają pod skonfigurowany katalog `.build/`.
Zobacz [Natywny proces OTA](../../pl/OTAWorkflow.md).

### `scripts/vscode_library_workspace.py`

Obsługuje bibliotekę statyczną z poziomu głównego katalogu repozytorium w VS
Code. Akcja `select` sprawdza pary target/płytka
względem `boards/` i zapisuje aktywny profil w lokalnym stanie ignorowanym
przez git. `select --config-dir <katalog> [--assembly <klucz>]
[--variant <id>]` zapisuje zamiast tego profil z device tree, a `--interactive`
razem z `--config-dir` wypisuje montaże i warianty katalogu. `build`,
`refresh-intellisense`, `install`, `clean` oraz `config-dump` używają
następnie tych samych ścieżek kompilacji i instalacji z tego profilu; te same
trzy opcje podane tym poleceniom zastępują zapisany profil w jednym wywołaniu.

Profile sprzętowe wywołują `build_link_library.sh --library-only`, który
wybiera runner rodziny z rejestru, a kompilacje mock wybierają główny target
CMake `hal_mock`. Profil ESP-IDF buduje i odświeża IntelliSense, ale nie ma
akcji instalacji. Każda kompilacja eksportuje
`compile_commands.json`; akcje IntelliSense zapisują lokalny
`.vscode/c_cpp_properties.json` bez zmiany wersjonowanych ustawień. Clean usuwa
wyłącznie zarządzane drzewa kompilacji/instalacji aktywnego profilu.

`sync-vscode` deterministycznie zapisuje wersjonowane zadania, ustawienia,
rekomendacje rozszerzeń oraz opis skrótów klawiszowych katalogu
głównego z rejestru płytek. Użyj `sync-vscode --check`, aby wykryć nieaktualne pliki bez
ich zmieniania.

Projekty firmware są obsługiwane osobno przez
`jh-vscode <action> --project <dir>`.

### `scripts/vscode_refresh_intellisense.sh`

Adapter zgodności dla wcześniejszego punktu wejścia IntelliSense
repozytorium. Przypisuje `mock`, `rp2040`, `rp2350-arm`, `rp2350-riscv`, `stm32`
lub `stm32g474` do domyślnej płytki, wybiera odpowiedni profil biblioteki i przekazuje obsługę
do `vscode_library_workspace.py refresh-intellisense`.

### `scripts/vscode_clear_build_artifacts.sh`

Usuwa cały katalog `.build/` repozytorium i nic poza nim. Nie przyjmuje opcji. Usunięcie obejmuje wyniki kompilacji dla wszystkich platform, przykłady, testy, dane IntelliSense oraz skompilowane picotool i cppcheck; źródła komponentów w `third_party/` pozostają bez zmian. Zadanie VS Code `Project: Clean` celowo korzysta z węższego zakresu czyszczenia, właściwego dla aktywnego profilu biblioteki.

<a id="skrypty-analizy-statycznej-i-bezpieczeństwa"></a>

## Analiza statyczna, dokumentacja i bezpieczeństwo

### `scripts/cppcheck.sh`

Uruchamia przypięty cppcheck z podanymi argumentami. Gdy builda brakuje albo
nie pasuje do pinu, zatrzymuje się i podaje polecenie `ensure_cppcheck.sh`,
które go naprawi. Projekty korzystające z JaszczurHAL wywołują go zamiast
`cppcheck`, na przykład we własnych bramkach cppcheck i MISRA:

```bash
<JaszczurHAL>/scripts/cppcheck.sh --version
```

`python3 scripts/component_manager.py tool-path cppcheck` po tym samym
sprawdzeniu wypisuje ścieżkę gotowego pliku wykonywalnego.

### `scripts/run_cppcheck.sh`

Etap cppcheck skryptu `runalltests.sh` dla własnego kodu JaszczurHAL. Skanuje `src/` przypiętym cppcheck z wyciszeniami z
`tests/cppcheck-suppressions.txt` i modelem atomics z
`config/tooling/cppcheck-atomics.cfg`; kod zewnętrzny jest pominięty. Każde
zgłoszenie zatrzymuje bramkę.

### `scripts/run_cpd.py`

Uruchamia zarządzany PMD Copy/Paste Detector poza bramką. Zakres bierze
z `config/tooling/cpd.json`, którego używa też `jh cpd gate`. Obejmuje
źródła C/C++ utrzymywane w repozytorium i pliki Pythona w `scripts/`. Skan produkcyjny obejmuje `src/` i CLI hosta `jh` w `tools/jh/`,
a skan testów `tests/`, `examples/` i `tools/jh/tests/`. Każda grupa duplikatów C/C++ produkcyjnych, testowych lub
przykładowych od 100 tokenów oraz każda grupa skryptów Python od 50 tokenów
powoduje niepowodzenie kontroli; nie ma listy bazowej ani akceptowanego długu. Implementacje
generowane i dostarczone przez firmy trzecie są wykluczone. Raport podaje również udział
zduplikowanych tokenów łącznie oraz dla zakresów mock, RP2040, STM32G474,
wspólnego kodu, pozostałego kodu przenośnego, narzędzi hosta oraz skryptów
Pythona. Nakładające
się zakresy tokenów są liczone tylko raz. Deterministyczne listy źródeł oraz
raporty XML są zapisywane do żądanego katalogu wyjściowego poniżej
`.build/`.

### `scripts/clang_tidy_files.py`

Odczytuje plik CMake `compile_commands.json`, wybiera źródła JaszczurHAL, usuwa
powtórzone wpisy kompilacji i
wypisuje zakotwiczone wyrażenia regularne plików dla `run-clang-tidy`.

Wymagane opcje to `--build-dir` oraz `--profile host|stm32`.
`--repo-root` kontroluje klasyfikację ścieżek. `--output-compile-db` zapisuje
przefiltrowaną, deterministyczną bazę danych. Dla wpisów STM32 skrypt ustawia
w Clangu target `arm-none-eabi` oraz dodaje zgłaszane przez kompilator systemowe
ścieżki nagłówków systemowych.

Skrypt jest wewnętrznym narzędziem kontroli jakości wywoływanym przez `runalltests.sh`; nie służy do formatowania kodu.

### `scripts/check_documentation_links.py`

Sprawdza, czy odsyłacze Markdown w dokumentacji prowadzą do istniejących plików i kotwic w repozytorium. CTest rejestruje tę kontrolę jako `test_documentation_links`. Niepoprawny odsyłacz powoduje niepowodzenie lokalnej kontroli jakości i CI.

Uruchom go bezpośrednio przy pomocy:

```bash
python3 scripts/check_documentation_links.py .
```

Opcjonalny argument pozycyjny wybiera inny katalog główny repozytorium.
W repozytorium Git skrypt sprawdza objęte zakresem dokumentacji pliki Markdown,
zarówno zapisane w Git, jak i nowe, ale pomija pliki ignorowane, np. lokalne
notatki. Bez metadanych Git przegląda te same katalogi w systemie plików.

### `scripts/check_documentation_i18n_parity.py`

Sprawdza układ dwujęzycznej dokumentacji oraz każdą parę angielską/polską
w `doc/en/`, `doc/pl/`, `doc/api/en/` i `doc/api/pl/`, a także główne pliki
README i spisy dokumentacji. Odrzuca brakujące lub osierocone pliki,
placeholdery tłumaczeń, niewiarygodne różnice rozmiaru oraz rozbieżną strukturę
nagłówków, bloków kodu i symboli HAL/JH. `doc/HAL_FLAGS.txt` jest celowo
używany wspólnie przez obie wersje językowe i nie jest tłumaczony. Zestaw testów CTest hosta
rejestruje ten test jako
`test_documentation_i18n_parity`. Nagłówek angielskiego głównego README
dotyczący wymowy nazwy jest specyficzny dla tego języka i nie wymaga pustego
odpowiednika w polskiej wersji.

Uruchom go bezpośrednio przy pomocy:

```bash
python3 scripts/check_documentation_i18n_parity.py .
```

Opcjonalny argument pozycyjny wybiera inny katalog główny repozytorium.

### `scripts/generate_sbom.py`

Wywołuje `jh sbom`, które generuje deterministyczny SBOM CycloneDX 1.5.
Natywny generator odczytuje `security/third_party.json`, rozwiązuje wersję JaszczurHAL z pliku
`VERSION` i zapisuje `security/sbom.cdx.json`. Wpis inwentarza z polem `pin`
bierze wersję, commit i końcówkę purl ze wskazanego
`third_party/*_version.conf` (albo, przez menedżer komponentów, z pinu
dostarczanego przez checkout jhbase): te pola są szablonami `{KLUCZ}` nad
kluczami pinu, dosłowna kopia jest odrzucana, a SBOM zapisuje plik pinu jako
`jaszczurhal:pin`.

`--inventory` oraz `--output` zastępują domyślne ścieżki wejścia i wyjścia.
`--check` generuje tymczasowy plik wynikowy, porównuje go z wybranym wyjściem
i kończy się niepowodzeniem bez modyfikowania wersjonowanego pliku, gdy brakuje
go lub jest nieaktualny. Względną ścieżkę `JH_JHBASE_DIR` generator liczy
od katalogu checkoutu HAL.

### `scripts/check_sbom.sh`

Adapter zgodności, który uruchamia `scripts/jh sbom --root <repo> --check`
dla checkoutu zawierającego skrypt.
Wspólny skrypt `scripts/sync_generated.py --check` sprawdza aktualność tych
danych lokalnie i w CI.

### `scripts/cve_bin_tool_triage.py`

Zapisuje plik OpenVEX, który `scripts/check_vulnerabilities.sh` przekazuje do
`cve-bin-tool`. Odczytuje decyzje z `security/cve-bin-tool-triage.toml` oraz
SBOM (`--triage`, `--sbom`) i zapisuje plik wskazany przez `--output`; skaner
wymaga nazwy z rozszerzeniem `.json`. Decyzja zostaje pominięta z ostrzeżeniem,
gdy komponent jest już przypięty do innego commita albo nadeszła data
`reviewUntil` (datę ustawia `--today`). Błędny wpis albo komponent, którego nie
ma w SBOM, kończy skrypt błędem.

### `scripts/check_vulnerabilities.sh`

Regeneruje wersjonowany SBOM, a następnie uruchamia skanery, które są już
zainstalowane:

- `osv-scanner` skanuje własne pliki repozytorium, a potem, z katalogu
  głównego repozytorium i z pominięciem `.build`, komponenty w dokładnie
  określonych rewizjach, rozpoznane po commitach, a na końcu wydania, od
  których pochodzą komponenty ustawione na późniejszy commit (ich `pedigree`
  w SBOM);
- gdy `JH_SECURITY_SCAN_SOURCE=1`, `cve-bin-tool` skanuje generowany SBOM
  CycloneDX i pomija znaleziska rozstrzygnięte w
  `security/cve-bin-tool-triage.toml`, przekazane jako OpenVEX z
  `--filter-triage`.

`cve-bin-tool` zwraca ten sam kod zarówno po wykryciu CVE, jak i po nieudanym
pobraniu danych. Dlatego skrypt najpierw odświeża bazę na pustym katalogu, a
potem skanuje SBOM bez dostępu do sieci. Nieudane odświeżenie jest ponawiane
(`JH_CVE_REFRESH_ATTEMPTS`, domyślnie 3). Jeśli źródło danych pozostaje
niedostępne, skan korzysta z bazy zapisanej w `~/.cache/cve-bin-tool` i
zgłasza ostrzeżenie; bez takiej bazy skrypt kończy się błędem.
`XDG_CACHE_HOME` zmienia katalog główny cache zarówno dla skanera, jak i tego fallbacku.

Skrypt uruchamia skanery tam, gdzie instaluje je
`scripts/install_host_tools.sh`: `/usr/local/bin/osv-scanner` (katalog zmienia
`JH_OSV_SCANNER_DIR`) i `~/.local/bin/cve-bin-tool`, niezależnie od tego, co
jeszcze jest w `PATH`. Nie instaluje skanerów i ostrzega zamiast kończyć się
niepowodzeniem wyłącznie z powodu braku dostępnego skanera. Wykryte podatności i błędy działania skanerów nadal
powodują niepowodzenie polecenia. `osv-scanner` lub `cve-bin-tool` w wersji
innej niż przypięta w `third_party/osv_scanner_version.conf` lub
`third_party/cve_bin_tool_version.conf` kończy skrypt błędem przed skanem.
Dla `cve-bin-tool` dotyczy to także zgodnej wersji z innego archiwum źródeł
albo bez metadanych pochodzenia zapisanych przez pip.

Wykaz komponentów, tworzenie SBOM, kontrole w CI oraz zasady oceny podatności
i aktualizowania zależności opisano w rozdziale
[Bezpieczeństwo zależności i narzędzi](../../pl/security_supply_chain.md).

<a id="skrypt-zasobów"></a>

## Przygotowanie zasobów graficznych

### `scripts/image_to_base64.py`

Odczytuje dowolny plik obrazu, koduje go w Base64 i generuje prawidłową
deklarację C `static const char[]`. Argument pozycyjny to obraz wejściowy.
Przydatne opcje to:

- `--output` / `-o` do zapisu do pliku zamiast standardowego wyjścia;
- `--name` / `-n` do wyboru prawidłowego identyfikatora C;
- `--line-width` do kontroli zawijania generowanego literału tekstowego.

Błędnie napisana opcja `--otput` pozostaje aliasem zgodności; nowe
polecenia powinny używać `--output`.

Użycie PNG jest udokumentowane w
[API LodePNG](18_LodePNG.md#skrypt-zasobów-png-do-base64).
Użycie JPEG jest udokumentowane w
[API JPEG](19_JPEG.md#skrypt-zasobów-jpeg-do-base64).

<a id="powiązana-dokumentacja"></a>

## Powiązane instrukcje

- [Kompilacja biblioteki JaszczurHAL](../../pl/lib_compilation.md) opisuje
  wymagania, opcje, wyjścia oraz ręczne odpowiedniki CMake dla biblioteki
  statycznej oraz natywnej kompilacji RP.
- [Proces obsługi projektu firmware](../../pl/FwProjectWorkflow.md) opisuje
  manifesty firmware obsługiwane przez wspólny mechanizm kompilacji, wykrywanie źródeł, wybór
  targetu i płytki, zasady przechowywania cache, wgrywanie oraz pliki generowane.
- [Integracja JaszczurHAL z VS Code](../../../vscode/README.pl.md) opisuje
  interfejs wiersza poleceń `jh-vscode` oraz zadania VS Code.
- [Profile targetów i płytek](../../pl/boards_profiles_howto.md) opisują
  pola deskryptora oraz sposób łączenia domyślnych wartości rejestru z
  manifestami projektu.
- [Środowisko wykonawcze Windows](../../../vscode/windows/runtime/README.pl.md)
  opisuje obecny zakres natywnego runtime Windows oraz
  pozostałą pracę nad adapterem urządzenia.
- [Natywny neutralny firmware RP](../../../vscode/neutral_fw/rp_pico/README.pl.md)
  wyjaśnia obraz domyślnej tożsamości używany przez
  `jh-vscode clear-identity`.
- [Przykłady JaszczurHAL](../../../examples/README.pl.md) dokumentują katalog
  przykładów, pokrycie targetów, interfejs wejścia aplikacji, warianty oraz
  polecenia kompilacji.
- [Zarządzane komponenty zewnętrzne](../../../third_party/README.pl.md)
  opisują wersje zapisane w repozytorium, ignorowane instalacje, działanie
  mechanizmu aktualizacji oraz zasady korzystania z zewnętrznego checkoutu.
- [Bezpieczeństwo zależności i narzędzi](../../pl/security_supply_chain.md)
  opisuje tworzenie SBOM, skanowanie podatności, kontrole w CI oraz zasady
  oceny wykrytych problemów i aktualizowania komponentów.
