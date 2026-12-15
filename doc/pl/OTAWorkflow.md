<a id="natywna-aktualizacja-ota"></a>

# Aktualizacja firmware przez OTA

*Dostępne również [po angielsku](../en/OTAWorkflow.md).*

Ten rozdział prowadzi przez konfigurację i użycie natywnego OTA w JaszczurHAL: od przygotowania firmware i pierwszej instalacji, przez wgrywanie z VS Code i ustawienie zapory, po potwierdzenie próbnego rozruchu, przywrócenie poprzedniej wersji i odzyskanie urządzenia. Osobno opisuje wymagania RP i ESP32-S3 oraz ograniczenia zabezpieczeń.

Konfigurację projektu, wybór platformy i obsługę poleceń opisuje [Praca z projektem firmware](FwProjectWorkflow.md). Opis publicznych funkcji znajduje się w sekcji [`hal_ota`](../api/pl/15_connectivity.md), a przykładową integrację RP zawiera [`examples/25_ota`](../../examples/25_ota/README.pl.md).

<a id="macierz-wsparcia"></a>

## Obsługiwane platformy i zakres weryfikacji

| Platforma | Wgrywany obraz | Sposób aktywacji | Stan weryfikacji |
|---|---|---|---|
| `rp2040`, `rp2350-arm` | Podpisany kontener `.ota` JaszczurHAL | HAL zamienia zawartość slotu programu i slotu przejściowego; uruchamia nowy obraz próbnie i w razie potrzeby przywraca poprzedni | Zweryfikowane sprzętowo na Pico W, Pico 2 W oraz Pico+PIM730/RM2 |
| `esp32s3` | Obraz BIN aplikacji ESP-IDF wskazany w zweryfikowanym manifeście kompilacji | Partycje `two-ota-large` ESP-IDF; próbny rozruch obrazu oczekującego na weryfikację, potwierdzenie albo powrót do poprzedniego obrazu | Zweryfikowane sprzętowo na Waveshare ESP32-S3-Zero: odkrywanie, odrzucenia AUTH2, odrzucanie obrazów, przerwany transfer, próbny rozruch, rollback i potwierdzenie |

Zanik zasilania podczas aktualizacji ESP32-S3 lub tuż po zmianie partycji
rozruchowej pozostaje niezweryfikowany. Zakres i ograniczenia opisuje
[procedura testu sprzętowego](../../tests/hardware/esp32s3_ota/README.pl.md).

Obie platformy korzystają z tego samego protokołu transportowego i publicznych funkcji zwrotnych. Używają jednak różnych obrazów: kontener RP i plik BIN aplikacji ESP-IDF nie są zamienne ani wzajemnie konwertowane.

<a id="shared-auth2-transport-authentication"></a>
<a id="współdzielone-uwierzytelnianie-transportowe-auth2"></a>

<a id="uwierzytelnianie-transportu-auth2-wspólne-dla-obu-platform"></a>

## Uwierzytelnianie transportu przez AUTH2

Przy niepustym haśle urządzenie i host przeprowadzają wymianę `AUTH2`. Każdy błąd przerywa uwierzytelnianie, zamiast dopuścić połączenie:

1. Host wysyła `0 <tcp-port> <image-size> <image-md5>` z jednego połączonego
   gniazda UDP. Urządzenie zapisuje adres IPv4 i port źródłowy tego gniazda.
2. Urządzenie generuje losową wartość nonce o długości 16 bajtów i odpowiada
   `AUTH2 <device-nonce>` na ten zapisany punkt końcowy.
3. Host generuje własną losową wartość nonce o długości 16 bajtów. Obie strony
   tworzą
   dokładny transkrypt ASCII
   `JHOTA-AUTH-2:<command>:<tcp-port>:<image-size>:<image-md5>:<device-nonce>:<client-nonce>`.
   Pola szesnastkowe są normalizowane do małych liter.
4. Obie strony obliczają `MD5(password UTF-8 bytes)`. Wynik zapisują jako
   32-bajtowy ciąg małych znaków szesnastkowych ASCII i używają go jako klucza
   do obliczenia HMAC-SHA256 z przygotowanego transkryptu. Host wysyła
   `201 <client-nonce> <64-hex-character-tag>`.
5. Urządzenie akceptuje tę odpowiedź tylko wtedy, gdy nadeszła z pierwotnego
   adresu IPv4 i portu źródłowego UDP. Odpowiada `OK`, a następnie łączy się z
   tym samym adresem IPv4 na porcie TCP zapisanym w uwierzytelnionym
   transkrypcie. Host przesyła dane tylko wtedy, gdy adres drugiej strony
   połączenia TCP odpowiada adresowi wybranemu przez połączone gniazdo UDP
   hosta.

W datagramach zaproszenia i AUTH2 pola są oddzielone jedną spacją ASCII; nie
wolno dodawać białych znaków na początku ani na końcu. Wiadomość może kończyć się
bezpośrednio po ostatnim polu, jednym LF lub jednym CRLF. Pola liczbowe
używają najkrótszej postaci dziesiętnej. Pola szesnastkowe mogą zawierać
wielkie lub małe litery, lecz przed obliczeniem transkryptu są normalizowane
do małych liter. Osadzone NUL-e, dodatkowe linie, tabulatory,
powtórzone separatory, alternatywne zapisy liczb z wiodącymi zerami,
nieprawidłowe znaczniki i wartości spoza zakresu są odrzucane.

Gdy host ma niepuste hasło, wymaga pełnej wymiany `AUTH2`. Bezpośrednie `OK`,
starsze wyzwanie `AUTH` ani starsza odpowiedź `200` nie powodują przejścia do
słabszego wariantu protokołu. Mechanizm wiązania punktu końcowego odrzuca
również odpowiedź na wyzwanie wysłaną z innego adresu UDP lub portu źródłowego
oraz połączenie zwrotne TCP z innego adresu. Nonce urządzenia pochodzi z
kryptograficznie bezpiecznego generatora liczb losowych dostępnego na danej
platformie; nonce klienta generuje CSPRNG systemu operacyjnego hosta. AUTH2
uwierzytelnia zaproszenie oraz dowód znajomości hasła, lecz nie szyfruje
pakietów służących do wykrywania urządzeń, metadanych ani firmware'u. Wartość MD5 zawarta w
zaproszeniu wiąże je z obrazem dla zachowania zgodności protokołu
transportowego, dlatego nadal jest potrzebna niezależna walidacja obrazu
odpowiednia dla platformy.

Pominięcie `hal_ota_set_password()` lub przekazanie pustego łańcucha sprawia,
że urządzenie akceptuje zaproszenia bez AUTH2. Host zezwala na ten tryb
tylko wtedy, gdy `ota.allowEmptyPassword` jest jawnie ustawione na `true`;
jest to świadome potwierdzenie decyzji operatora, a nie ustawienie urządzenia.
Dowolny uczestnik sieci, który może dotrzeć do usługi UDP OTA, może wówczas
rozpocząć transfer i dostarczyć obraz spełniający pozostałe warunki walidacji
danej platformy. Używaj tego trybu wyłącznie w odizolowanych sieciach deweloperskich.

## Procedura aktualizacji ESP32-S3

Projekt ESP32-S3 włącza `HAL_ENABLE_OTA` w `hal_project_config.h`.
Wygenerowane domyślne ustawienia ESP-IDF wybierają tabelę partycji
`two-ota-large` i zezwalają na automatyczny powrót do poprzedniej aplikacji.
Pierwszą instalację wykonuje się standardową, sprawdzoną metodą programowania
pamięci flash przez interfejs szeregowy. Przed pierwszą aktualizacją sieciową
urządzenie musi już mieć zgodny bootloader, tabelę partycji i początkową
aplikację.

Użyj standardowego manifestu projektu ESP-IDF wraz ze wspólnymi
ustawieniami punktu końcowego OTA:

```json
{
  "project": "my-device",
  "module": "my_device",
  "toolchain": "esp-idf",
  "target": "esp32s3",
  "board": "waveshare-esp32-s3-zero",
  "buildDir": "${project}/.build/esp32s3",
  "ota": {
    "hostname": "my-device",
    "port": 8266,
    "listenPort": 8266,
    "passwordEnv": "MY_DEVICE_OTA_PASSWORD"
  }
}
```

Gdy połączenie WiFi jest już dostępne, kod urządzenia konfiguruje wspólną
usługę OTA i regularnie wywołuje `hal_ota_handle()`. Próbny rozruch potwierdza
dopiero po pomyślnym zakończeniu wszystkich testów gotowości produktu:

```c
#include <hal/network/ota/hal_ota.h>

hal_ota_set_hostname("my-device");
hal_ota_set_port(8266u);
hal_ota_set_password(APP_OTA_PASSWORD);
if (!hal_ota_begin()) {
    /* Report partition or network setup failure. */
}

/* Repeated service path. */
hal_ota_handle();

/* Run only after the new image passes product startup checks. */
hal_status_t confirm_status = hal_ota_confirm_boot_ex();
```

Polecenia `Project: Upload (OTA)` i `jh-vscode upload-ota` wykonują kompilację produkcyjną. W wynikowym zestawie funkcji, po uwzględnieniu zależności, musi znajdować się `HAL_ENABLE_OTA`. Narzędzie sprawdza przenośny manifest artefaktów ESP-IDF oraz porównuje rozmiar i SHA-256 pliku BIN aplikacji z wpisem obrazu flash. Wysyła wyłącznie bajty aplikacji - nie podpisuje ich i nie tworzy kontenera `.ota` używanego na RP. Wykrywanie urządzeń, stały adres `ota.host`, ustawienia `listenPort` i `passwordEnv` oraz konfiguracja zapory działają według wspólnych zasad opisanych poniżej.

Urządzenie zapisuje nieaktywną partycję aplikacji OTA za pomocą `esp_ota_*`,
sprawdza sumę MD5 przesłanego obrazu i jego poprawność za pomocą mechanizmów
ESP-IDF,
wybiera nową partycję rozruchową, po czym uruchamia się ponownie.
`hal_ota_get_boot_info_ex()` przekłada stan partycji i obrazu ESP-IDF na stany
udostępniane przez publiczne API: stabilny, oczekujący, próbny,
przywracanie poprzedniej wersji oraz odzyskiwanie. Gdy uruchomiona próbnie
aplikacja działa prawidłowo,
`hal_ota_confirm_boot_ex()` wywołuje
`esp_ota_mark_app_valid_cancel_rollback()`. Jeśli aplikacja nie zostanie
potwierdzona, bootloader ESP-IDF przywraca poprzednią wersję zgodnie ze
skonfigurowaną polityką.

Używaj unikalnego hasła AUTH2 o dużej entropii we wdrożonych systemach.
AUTH2 i MD5 transferu nie zapewniają współczesnego mechanizmu
kryptograficznego podpisywania obrazów ani poufności. Secure Boot V2,
szyfrowanie flash, zabezpieczenie przed instalacją starszej wersji, chronione
klucze oraz procedury odzyskiwania to osobne zabezpieczenia wymagane w
produkcie. Podczas standardowego wgrywania i testów nie wolno programować
nieodwracalnych bitów eFuse.

Gdy WiFi, nowa aplikacja lub metadane OTA nie pozwalają uruchomić aktualizacji, urządzenie można odzyskać przez interfejs szeregowy albo JTAG, korzystając z kompletnego, zweryfikowanego manifestu. Sprawdzone scenariusze ESP32-S3 i pozostałe ograniczenia opisuje [zakres weryfikacji](#macierz-wsparcia).

## Procedura aktualizacji RP

Natywne OTA jest dostępne dla platform Pico SDK `rp2040` i `rp2350-arm`. Pełną aktualizację przez WiFi sprawdzono na Pico W, Pico 2 W i Pico z modułem PIM730/RM2 - zarówno bez systemu operacyjnego (bare-metal), jak i z FreeRTOS.

Procedura obejmuje cztery odrębne etapy:

1. Skompiluj aplikację z `HAL_ENABLE_OTA`. CMake przygotuje dwa sloty firmware, obszar kontrolny OTA, niepodpisany kontener `.ota` i scalony plik UF2 z programem instalującym aktualizację oraz aplikacją.
2. Zainstaluj scalony UF2 przez BOOTSEL. Jest to wymagane przy pierwszej instalacji; niezaprogramowana płytka nie przyjmie aktualizacji sieciowej.
3. Wykryj uruchomioną płytkę przez UDP lub podaj jej adres. Bezpośrednio przed wgraniem host podpisze kontener skonfigurowanym hasłem.
4. Prześlij podpisany kontener do slotu przejściowego. Płytka uruchomi nowy obraz próbnie. Aplikacja powinna potwierdzić rozruch dopiero po zakończeniu wszystkich testów startowych produktu.

W scalonym pliku UF2 każdy niekońcowy sektor flash, w którym znajduje się choć
część obrazu, zawiera również brakujące strony wypełnione zerami. Rozwiązanie
jest zgodne z obejściem zastosowanym w Pico SDK dla erraty
[RP2040-E14](https://datasheets.raspberrypi.com/rp2040/rp2040-datasheet.pdf).
Bez takiego dopełnienia nieciągłość danych na granicy między
programem rozruchowym instalującym aktualizację a aplikacją może spowodować,
że BOOTSEL zaprogramuje niepełny obraz.

## Manifest projektu dla RP

Włącz OTA w pliku `hal_project_config.h` projektu:

```c
#define HAL_ENABLE_OTA
```

`HAL_ENABLE_OTA` automatycznie włącza wymagane moduły WiFi, UDP, TCP,
kryptografii i CRC. W `.vscode/jaszczurhal.project.json` podaj ścieżki do
plików wynikowych oraz ustawienia wykrywania urządzeń i uwierzytelniania
używane przez hosta:

```json
{
  "toolchain": "cmake",
  "target": "rp2040",
  "board": "picow",
  "buildDir": "${project}/.build",
  "cmakeBuildDir": "${buildDir}/cmake",
  "cmake": {
    "sourceDir": "${jhRoot}/cmake/jh_firmware_project",
    "cache": {
      "JH_PROJECT_DIR": "${project}",
      "JH_MODULE_NAME": "tracker",
      "JH_OTA_GENERATION": 7,
      "JH_OTA_VERSION": "1.4.0"
    }
  },
  "artifacts": {
    "elf": "${buildDir}/firmware.elf",
    "uf2": "${buildDir}/firmware.uf2",
    "ota": "${buildDir}/firmware.ota",
    "compileCommands": "${buildDir}/compile_commands.json"
  },
  "ota": {
    "hostname": "tracker-office",
    "port": 8266,
    "listenPort": 8266,
    "passwordEnv": "TRACKER_OTA_PASSWORD"
  }
}
```

Metadane obrazu i ścieżki do plików wynikowych:

| Ustawienie | Znaczenie |
|---|---|
| `JH_OTA_GENERATION` | 32-bitowa liczba bez znaku określająca generację obrazu i przechowywana w kontenerze. Zwiększaj ją zgodnie z polityką wydań projektu. To metadane, a nie wymuszany mechanizm zapobiegający instalacji starszej wersji. Wartość domyślna to `1`. |
| `JH_OTA_VERSION` | Wersja obrazu zapisana w czytelnej postaci. Musi być krótsza niż 32 bajty UTF-8. Wartość domyślna to `dev`. |
| `artifacts.ota` | Ścieżka do niepodpisanego kontenera. Bez niej build przeszukuje drzewo artefaktów, pomijając katalogi kompilacji innych wariantów i neutralnego firmware. Wybiera jedyny znaleziony niepodpisany plik `.ota`. Przy kilku plikach pierwszeństwo ma jedyny pasujący plik bezpośrednio w katalogu artefaktów. |
| `artifacts.uf2` | Scalony obraz programu rozruchowego instalującego aktualizację i aplikacji, używany do pierwszej instalacji i odzyskiwania przez USB. |

Ustawienia w obiekcie `ota` sterują działaniem narzędzia po stronie hosta:

| Ustawienie | Znaczenie |
|---|---|
| `hostname` | Nazwa urządzenia używana do filtrowania listy wykrytych urządzeń. Gdy korzystasz z wykrywania, musi odpowiadać wartości przekazanej w firmwarze do `hal_ota_set_hostname()`. |
| `port` | Port UDP urządzenia używany do wykrywania, zaproszeń i uwierzytelniania. Musi odpowiadać wartości przekazanej do `hal_ota_set_port()`. Wartość domyślna to `8266`. Nie jest to port transferu danych TCP. |
| `listenPort` | Ogłaszany urządzeniu port hosta dla połączenia zwrotnego TCP; na tym samym porcie UDP host odbiera odpowiedzi na wyszukiwanie urządzeń. Wartość domyślna to `8266`, zgodnie z trwałymi regułami przygotowanymi przez `runmefirst.sh`. Ustaw `0` tylko wtedy, gdy świadomie wybierasz porty przydzielane dynamicznie i odpowiednio skonfigurowaną zaporę. |
| `passwordEnv` | Nazwa zmiennej środowiskowej hosta zawierającej hasło OTA. Ma pierwszeństwo przed `ota.password`. |
| `password` | Hasło wpisane bezpośrednio w manifeście, przeznaczone wyłącznie do prac deweloperskich. Nie używaj go w manifeście produktu przechowywanym w repozytorium. |
| `allowEmptyPassword` | Jawna wartość `true` zezwala na puste hasło. Domyślnie host takie hasła odrzuca. Nie włączaj tej opcji na wdrożonych urządzeniach. |
| `broadcast` | Adres docelowy pakietów służących do wykrywania urządzeń. Domyślnie host wysyła zapytanie na adres rozgłoszeniowy każdego aktywnego interfejsu IPv4 z obsługą rozgłaszania: adres podany dla interfejsu przez system albo, gdy go brak, adres rozgłoszeniowy podsieci (adres OR odwrócona maska). Na `255.255.255.255` wysyła je tylko wtedy, gdy nie udało się wysłać żadnego takiego zapytania. Pomija interfejsy pętli zwrotnej i punkt-punkt oraz prefiksy /31 i /32. Aby ograniczyć wykrywanie do jednej sieci, podaj adres rozgłoszeniowy podsieci, na przykład `192.168.2.255`, albo bezpośredni adres urządzenia. |
| `host` | Stały adres IPv4 urządzenia lub nazwa hosta, którą można rozwiązać. Podczas wgrywania pozwala pominąć wykrywanie rozgłoszeniowe, a polecenie wykrywania kieruje zapytanie bezpośrednio do urządzenia. Ustawienie nadaje się do automatyzacji i sieci z routingiem. Opcja `--host` w wierszu poleceń zastępuje tę wartość przy pojedynczym wywołaniu. |

Nadaj unikalne nazwy hosta urządzeniom, które mogą działać jednocześnie. Wykrywanie uwzględnia również platformę wybraną w konfiguracji projektu. Gdy pasuje kilka urządzeń, wybierz właściwe interaktywnie albo ustaw jego adres w `ota.host`. Automatyczne wgrywanie wymaga jednoznacznego wyboru.

<a id="sekret-i-konfiguracja-po-stronie-urządzenia-rp"></a>

## Hasło i konfiguracja urządzenia RP

To samo hasło musi być dostępne po obu stronach procedury:

- firmware przekazuje je do `hal_ota_set_password()`;
- host odczytuje identyczny łańcuch z `ota.passwordEnv` i używa go do
  uwierzytelniania transportowego i podpisywania kontenera.

Nie umieszczaj hasła produktu w `app.c`, manifeście ani zadaniu przechowywanym
w repozytorium, ani w ustawieniach VS Code. W prostym środowisku deweloperskim
użyj szablonu śledzonego w repozytorium oraz lokalnego nagłówka wykluczonego z
kontroli wersji:

```text
tracker/
  app.c
  hal_project_config.h
  ota_secrets.example.h
  ota_secrets.h
  .gitignore
```

```c
/* ota_secrets.example.h - tracked template */
#pragma once
#define APP_WIFI_SSID "replace-with-wifi-ssid"
#define APP_WIFI_PASSWORD "replace-with-wifi-password"
#define APP_OTA_PASSWORD "replace-with-a-unique-high-entropy-secret"
```

```gitignore
# .gitignore
/ota_secrets.h
```

Skopiuj szablon do `ota_secrets.h`, lokalnie zastąp przykładowe wartości i
dołącz ten plik do firmware'u. W produktach, które otrzymują konfigurację
podczas wdrażania, hasło może zamiast tego pochodzić z bezpiecznego magazynu
właściwego dla produktu. Musi zostać odczytane przed wywołaniem
`hal_ota_begin()`. JaszczurHAL nie zapewnia chronionego magazynu kluczy na
RP2040/RP2350; napastnik z dostatecznym dostępem fizycznym może odczytać sekret
zapisany w firmware.

Wyeksportuj to samo hasło w powłoce, z której uruchamiasz `jh-vscode`:

```bash
export TRACKER_OTA_PASSWORD='the-same-value-used-by-firmware'
```

Zadania VS Code dziedziczą środowisko procesu VS Code. Nie widzą zmiennych
wyeksportowanych później w osobno uruchomionym terminalu zintegrowanym. Po
zmianie zmiennej na Linuksie zamknij wszystkie procesy VS Code, a następnie
uruchom projekt z odpowiednio skonfigurowanej powłoki:

```bash
export TRACKER_OTA_PASSWORD='the-same-value-used-by-firmware'
code .
```

Wartość `passwordEnv` to tylko nazwa zmiennej; nie wpisuj
`"${TRACKER_OTA_PASSWORD}"` w manifeście.

<a id="integracja-firmwareu-rp"></a>

## Dodanie OTA do firmware RP

Skonfiguruj nazwę hosta, port UDP, hasło i opcjonalne funkcje zwrotne przed uruchomieniem OTA. Uruchom usługę po uzyskaniu połączenia sieciowego, a następnie regularnie wywołuj `hal_ota_handle()`. Potwierdź próbny rozruch dopiero po zakończeniu wszystkich testów gotowości wymaganych przez produkt.

Poniższy przykład pokazuje inicjalizację, bieżącą obsługę i potwierdzenie rozruchu:

```c
#include <hal/core/hal_app.h>
#include <hal/network/ota/hal_ota.h>
#include <hal/core/hal_status.h>
#include <hal/system/hal_system.h>
#include <hal/network/hal_wifi.h>

#include "ota_secrets.h"

static const char *OTA_HOSTNAME = "tracker-office";
static const uint16_t OTA_PORT = 8266u;

static bool ota_configured;
static bool ota_started;
static bool boot_confirmed;
static uint32_t last_wifi_attempt_ms;

static bool application_startup_checks_passed(void) {
  /* Replace with real checks for required sensors, storage, and services. */
  return true;
}

static void ota_error(hal_ota_error_t error, void *user) {
  (void)error;
  (void)user;
}

static void connect_wifi(void) {
  if (hal_wifi_is_connected()) {
    return;
  }
  const uint32_t now = hal_millis();
  if (now - last_wifi_attempt_ms < 5000u) {
    return;
  }
  last_wifi_attempt_ms = now;
  (void)hal_wifi_set_mode(HAL_WIFI_MODE_STA);
  (void)hal_wifi_set_hostname(OTA_HOSTNAME);
  (void)hal_wifi_begin_station(APP_WIFI_SSID, APP_WIFI_PASSWORD, true);
}

void app_start(void) {
  ota_configured =
      hal_ota_set_hostname(OTA_HOSTNAME) &&
      hal_ota_set_port(OTA_PORT) &&
      hal_ota_set_password(APP_OTA_PASSWORD) &&
      hal_ota_on_error(ota_error, NULL);
}

void app_task0(void) {
  connect_wifi();

  if (ota_configured && hal_wifi_is_connected() && !ota_started) {
    ota_started = hal_ota_begin();
  }

  if (ota_started) {
    hal_ota_handle();
    if (!boot_confirmed && application_startup_checks_passed()) {
      boot_confirmed = hal_ota_confirm_boot_ex() == HAL_OK;
    }
  }

  hal_delay_ms(1u);
}
```

Stała wartość `true` zwracana przez `application_startup_checks_passed()` jest wyłącznie uproszczeniem przykładu. W produkcie sprawdź wszystkie wymagane warunki: zgodność konfiguracji, zamontowanie potrzebnej pamięci masowej, obecność sprzętu, gotowość usług sieciowych i wyniki autotestów aplikacji. Przedwczesne potwierdzenie rozruchu uniemożliwi automatyczne przywrócenie poprzedniego obrazu po późniejszym błędzie uruchamiania.

Dodatkowe reguły API:

- `hal_ota_set_port()` odrzuca port zero i nie może zmienić portu po
  uruchomieniu usługi.
- Nazwa hosta musi być niepusta. Jeśli jej nie podano, domyślnie używana jest
  nazwa targetu HAL.
- Pominięcie hasła urządzenia lub ustawienie go na pusty łańcuch pomija
  AUTH2. Host odrzuca ten tryb, chyba że `allowEmptyPassword` jest jawnie
  ustawione. Zawsze ustawiaj niepusty sekret produktu.
- `hal_ota_handle()` obsługuje sieć, wykrywanie urządzeń, uwierzytelnianie i
  transfer oraz wywołuje zarejestrowane funkcje zwrotne. Nie przestawaj go
  wywoływać, dopóki OTA jest włączone.
- Jeśli nie uda się przydzielić muteksu wymaganego przez implementację, usługa
  pozostaje zatrzymana:
  funkcje zwracające wartość logiczną zwracają `false`, funkcje zwracające
  status - `HAL_ENOMEM`, a `hal_ota_handle()` niczego nie robi.
- Urządzenie restartuje się automatycznie po przyjęciu kompletnego obrazu i
  sprawdzeniu jego poprawności.
- `hal_ota_get_boot_info_ex()` zwraca stan stabilny, próbny, przywracania
  poprzedniej wersji lub odzyskiwania wraz z generacją, wersją, liczbą prób i
  ich limitem.
- `HAL_RP_OTA_MAX_BOOT_ATTEMPTS` domyślnie wynosi `3` i akceptuje wartości
  od 1 do 255. Nadpisuj go w `hal_project_config.h` tylko wtedy, gdy produkt ma jawnie
  określoną politykę rozruchu.

W aplikacji FreeRTOS uruchamiaj usługę z jednego zadania. Przydziel mu stos
wystarczający do inicjalizacji CYW43 i obsługi OTA. Stanowisko do sprzętowych
testów regresyjnych używa 2048 słów stosu FreeRTOS, czyli 8 KiB na RP:

```c
/* hal_project_config.h */
#pragma once

#if defined(HAL_ENABLE_FREERTOS) && !defined(HAL_FREERTOS_TASK0_STACK)
#define HAL_FREERTOS_TASK0_STACK 2048u
#endif
```

Zmierz rzeczywiste maksymalne wykorzystanie stosu w gotowym produkcie zamiast
zakładać, że ta wartość wystarczy w każdym zastosowaniu.

<a id="artefakty-buildu-rp-i-pierwsza-instalacja"></a>

## Pliki wynikowe RP i pierwsza instalacja

Przed pierwszą kompilacją sprawdź wybraną platformę, płytkę, ścieżki i ustawienia OTA po uwzględnieniu całej konfiguracji:

```bash
../JaszczurHAL/vscode/entry/jh-vscode \
  config-dump --project "$PWD"
```

Uruchom kompilację z katalogu projektu firmware:

```bash
../JaszczurHAL/vscode/entry/jh-vscode \
  build --project "$PWD"
```

Kompilacja RP z włączonym OTA tworzy następujące pliki:

| Artefakt | Przeznaczenie |
|---|---|
| `firmware.elf` | Symbole do debugowania i analizy mapy pamięci. |
| `firmware.bin` | Binarny obraz aplikacji zlinkowany pod adres slotu programu. |
| `firmware.ota` | Niepodpisany i nieszyfrowany kontener OTA. Zawiera identyfikator targetu, przesunięcie ładowania, generację, wersję, SHA-256 danych obrazu oraz CRC nagłówka, ale nie hasło. |
| `firmware.uf2` | Scalony obraz programu rozruchowego instalującego aktualizację i aplikacji, przeznaczony do pierwszej instalacji lub odzyskiwania przez USB. |
| `firmware.signed.ota` | Artefakt zapisywany podczas wgrywania przez `upload-ota` poniżej `buildDir`; nadal nie jest szyfrowany. Bezpośrednie wywołanie `jh ota upload` zapisuje go tylko z opcją `--output`. |

Kontener v1 zaczyna się od 160-bajtowego nagłówka zapisanego w porządku
little-endian:

| Zakres bajtów | Pole |
|---|---|
| `0..7` | Sygnatura `JHOTA1\r\n` |
| `8..9` | Wersja nagłówka, obecnie `1` |
| `10..11` | Rozmiar nagłówka, obecnie `160` |
| `12..13` | ID targetu: `1` RP2040, `2` RP2350 Arm, `3` RP2350 RISC-V |
| `14..15` | Zarezerwowane |
| `16..19` | Przesunięcie slotu programu w pamięci flash |
| `20..23` | Rozmiar danych obrazu |
| `24..27` | Monotoniczna generacja obrazu |
| `28..31` | Flagi |
| `32..63` | SHA-256 danych obrazu |
| `64..95` | Wersja UTF-8, wypełniona NUL-ami; zakodowana wartość musi być krótsza niż 32 bajty |
| `96..127` | HMAC-SHA256 |
| `128..155` | Zarezerwowane |
| `156..159` | CRC32 bajtów nagłówka `0..155` |

Po utworzeniu kontenera pole HMAC pozostaje wyzerowane. Podczas wgrywania
narzędzie sprawdza skrót danych obrazu, oblicza MD5 bajtów hasła w UTF-8 i
zapisuje wynik szesnastkowo małymi literami ASCII. Tych 32 bajtów ASCII używa
jako klucza HMAC-SHA256 dla bajtów nagłówka `0..95`. Wynik HMAC zapisuje w
bajtach `96..127`, po czym ponownie oblicza CRC32.
Ten sposób wyprowadzania klucza zachowuje zgodność z protokołem transportowym
OTA, ale nie utrudnia odgadywania hasła. Przed oznaczeniem slotu przejściowego
jako oczekującego urządzenie sprawdza zgodność targetu i układu pamięci,
dozwolone zakresy, CRC nagłówka, HMAC oraz skrót danych obrazu.

OTA rezerwuje 16 KiB na program rozruchowy, dwa równe sloty - programu i przejściowy - oraz cztery sektory kontrolne po 4 KiB. Dopiero za nimi może znajdować się końcowy obszar LittleFS/EEPROM. Aplikacja ma więc mniej miejsca niż w konfiguracji bez OTA. CMake oblicza układ dla wybranego rozmiaru flash i zgłasza błąd, gdy obszary się nakładają lub aplikacja nie mieści się w slocie.

Dla niezaprogramowanej płytki:

1. Przytrzymaj BOOTSEL podczas podłączania lub resetowania płytki.
2. Upewnij się, że w systemie widoczny jest tylko właściwy dysk BOOTSEL RP.
3. Uruchom:

   ```bash
   ../JaszczurHAL/vscode/entry/jh-vscode \
     upload-uf2 --project "$PWD"
   ```

Standardowa akcja `upload` również zapisuje UF2 przez USB, lecz reset
firmware'u sygnałem CDC 1200 bps może zadziałać dopiero po jego pierwszej
instalacji. `upload` nie jest poleceniem OTA. Ręczne użycie BOOTSEL pozostaje
metodą odzyskiwania, gdy nie można uruchomić aplikacji, WiFi lub usługi OTA.

## Wykrywanie urządzeń i wgrywanie OTA na RP

Poczekaj, aż firmware połączy się z WiFi, a `hal_ota_begin()` zakończy się
powodzeniem. Następnie wyświetl listę urządzeń:

```bash
../JaszczurHAL/vscode/entry/jh-vscode \
  ota-discover --project "$PWD"
```

Opcja `--json` zwraca wynik wykrywania w formacie przeznaczonym do
automatycznego przetwarzania. Odpowiedź zawiera nazwę hosta i adres urządzenia,
target, port UDP, rozmiar slotu, aktywną generację oraz tryb rozruchu.
Aby wykryć urządzenia bez projektu firmware, uruchom `scripts/jh ota discover --json`
z katalogu HAL. CLI zwraca te same pola w tablicy `devices`. `--host` kieruje
zapytanie na wskazany adres.

Wgraj interaktywnie:

```bash
../JaszczurHAL/vscode/entry/jh-vscode \
  upload-ota --project "$PWD" --interactive
```

Jeśli znasz adres urządzenia, możesz pominąć wykrywanie:

```bash
../JaszczurHAL/vscode/entry/jh-vscode \
  upload-ota --project "$PWD" --host 192.168.2.200
```

`upload-ota` kompiluje projekt i wysyła prywatną kopię kontenera RP lub pliku
BIN aplikacji ESP-IDF. `jh compile` wybiera i kopiuje obraz pod blokadą
buildu. Dla ESP-IDF porównuje BIN z wpisem obrazu flash w manifeście i zwraca
SHA-256 używaną przy wysyłce. Przed wykrywaniem urządzeń lub transmisją
adapter ponownie sprawdza projekt, wybrany obraz i ustawienia OTA, w tym host
i port. Przy rozbieżności kończy akcję kodem 4. Wywołuje
`jh ota discover` i automatycznie wybiera urządzenie tylko wtedy, gdy dokładnie
jeden wynik pasuje do aktywnego targetu i skonfigurowanej nazwy hosta. Adapter
przekazuje obraz i urządzenie do `jh ota upload`. To polecenie podpisuje
kontener RP, wykonuje AUTH2, jeśli urządzenie go wymaga, i czeka na
zaakceptowanie obrazu. Dla RP adapter przekazuje też `--output` i zapisuje
podpisany kontener w `buildDir`, zachowując nazwę bazową obrazu i dodając
końcówkę `.signed.ota` (np. z `release.ota` powstaje `release.signed.ota`).

Aby wysłać gotowy obraz bezpośrednio, uruchom polecenie z JaszczurHAL.
Wcześniej ustaw hasło w zmiennej `OTA_PASSWORD`.

```bash
scripts/jh ota upload --file firmware.ota --target rp2040 \
  --host 192.168.2.200 --password-env OTA_PASSWORD
```

Bez `--output <signed.ota>` podpisany kontener RP zostaje wysłany, ale nie
jest zapisywany. Dla ESP-IDF podaj plik BIN aplikacji i jej target. Jeśli urządzenie zostało
wykryte, przekaż jego `slotSize` jako `--slot-size`, aby sprawdzić pojemność
przed otwarciem połączenia. Dodaj `--json`, aby odczytać wynik wgrania.

W projekcie z kilkoma platformami lub płytkami najpierw wybierz właściwy profil. Możesz też jawnie nadpisać wybór w poleceniu:

```bash
../JaszczurHAL/vscode/entry/jh-vscode \
  upload-ota --project "$PWD" \
  --target rp2350-arm --board pico2w --host 192.168.2.200
```

`--variant` ma zastosowanie tylko wtedy, gdy `hal_project_config.h` deklaruje
dany wariant w `JH_PROJECT_VARIANTS`. Na przykład wariant `FREERTOS` wybiera
się za pomocą `--variant FREERTOS`.

## Zadania VS Code i skróty klawiszowe dla RP

Wygenerowane projekty zawierają następujące zadania:

| Zadanie | Przeznaczenie |
|---|---|
| `Project: Build` | Zbuduj wszystkie artefakty wybranego targetu, w tym `.ota` i scalony UF2. |
| `Project: Upload (UF2 / BOOTSEL)` | Pierwsza instalacja lub odzyskiwanie przez USB. |
| `Project: Discover OTA devices` | Wykryj i wyświetl pasujące urządzenia OTA. |
| `Project: Upload (OTA)` | Zbuduj, wybierz urządzenie interaktywnie, podpisz i wgraj przez sieć. |
| `Project: Config Dump` | Sprawdź manifest po uwzględnieniu całej konfiguracji oraz lokalny wybór targetu i płytki. |

W projektach przeniesionych na bieżącą wersję należy skopiować aktualne
definicje zadań z
[`vscode/examples/tasks.json`](../../vscode/examples/tasks.json). Zadania
wywołują `${config:jaszczurhal.vscodeEntry}`, dlatego ustawienie to w
`.vscode/settings.json` musi wskazywać lokalny katalog źródłowy JaszczurHAL
używany przez projekt.

Proponowane przypisania klawiszy:

| Skrót | Zadanie |
|---|---|
| `Ctrl+Shift+1` | `Project: Build` |
| `Ctrl+Shift+4` | `Project: Upload (UF2 / BOOTSEL)` |
| `Ctrl+Shift+8` | `Project: Upload (OTA)` |
| `Ctrl+Shift+9` | `Project: Config Dump` |
| `Ctrl+Shift+Alt+3` | `Project: Discover OTA devices` |

Pliki `.vscode/keybindings.reference.json` w projekcie pełnią wyłącznie funkcję
dokumentacyjną. VS Code nie wczytuje skrótów klawiszowych zapisanych lokalnie
w repozytorium. Dodaj odpowiednie wpisy do właściwego pliku skrótów
użytkownika za pomocą polecenia **Preferences: Open Keyboard Shortcuts
(JSON)**:

```json
[
  {
    "key": "ctrl+shift+8",
    "command": "workbench.action.tasks.runTask",
    "args": "Project: Upload (OTA)"
  },
  {
    "key": "ctrl+shift+alt+3",
    "command": "workbench.action.tasks.runTask",
    "args": "Project: Discover OTA devices"
  }
]
```

Na Linuksie plik użytkownika znajduje się zwykle w
`~/.config/Code/User/keybindings.json`. Po zmianie przypisań przeładuj okno.
Nie myl skrótów z katalogu głównego repozytorium, które działają na samej
bibliotece JaszczurHAL, ze skrótami projektu firmware'u.

## Komunikacja sieciowa i zapora hosta dla RP

W OTA połączenie do transferu danych inicjuje urządzenie, nie host:

1. Host wysyła przez UDP pakiety służące do wykrywania urządzeń, zaproszenia i
   uwierzytelniania do skonfigurowanego portu OTA urządzenia, zwykle `8266`.
   Zapytanie broadcast o urządzenia wychodzi z portu UDP `ota.listenPort`, a
   urządzenie odpowiada na ten port ze swojego adresu.
2. Host otwiera gniazdo nasłuchujące TCP. `ota.listenPort` wybiera jego port;
   wartość domyślna to `8266`, natomiast jawna wartość `0` zleca systemowi
   operacyjnemu dynamiczne przydzielenie portu.
3. Zaproszenie informuje urządzenie o tym porcie TCP.
4. Urządzenie inicjuje nowe połączenie TCP do hosta i odbiera obraz we
   fragmentach z potwierdzeniem odbioru.

Przy `"listenPort": 8266` pakiet SYN z urządzenia jest kierowany na port TCP
8266 hosta, a odpowiedzi na wyszukiwanie urządzeń na port UDP 8266. Zapora
śledząca połączenia nie wiąże odpowiedzi z adresu urządzenia z zapytaniem
broadcast, więc potrzebuje reguły dla tego portu UDP oraz dla portu TCP
połączenia zwrotnego. Przy `"listenPort": 0` Linux zwykle wybiera porty z
zakresu `/proc/sys/net/ipv4/ip_local_port_range`; reguły zapory muszą obejmować
wybrane w ten sposób porty. Punkt dostępowy lub sieć z routingiem również muszą
zezwalać na ruch z urządzenia do hosta. W sieci OTA wyłącz izolację klientów
bezprzewodowych.

`runmefirst.sh` wykrywa sieć RFC1918 połączoną z domyślnym interfejsem IPv4 i
sprawdza obecność trwałych reguł dla połączenia zwrotnego TCP/8266 i odpowiedzi
na wyszukiwanie urządzeń przez UDP/8266. W systemie Windows uruchom ten sam
skrypt pomocniczy w Pythonie, korzystając z zarządzanego środowiska; backend
Windows zarządza tylko regułą TCP, bo Windows Defender Firewall domyślnie
przepuszcza unicastową odpowiedź na zapytanie broadcast. Jeśli reguły brakuje,
przed prośbą o potwierdzenie skrypt podaje dokładny interfejs, podsieć
źródłową, porty i mechanizm utrwalania reguł. Podaje
również, czy będzie potrzebna instalacja pakietu lub podniesienie uprawnień.
Odmowa pozostawia zaporę bez zmian i nie blokuje dalszej konfiguracji.

Jeśli w Linuksie skrypt kończy się kodem 2 i podpowiada `sudo -v`, uruchom
`sudo -v` w tym samym terminalu i ponów polecenie. Dotyczy to również
`--check` i `--yes`. Plan możesz wyświetlić poleceniem z `--dry-run` przed
uwierzytelnieniem.

Host z pustym łańcuchem `INPUT` i polityką `ACCEPT` już zezwala na oba rodzaje ruchu,
dlatego konfiguracja kończy się powodzeniem bez instalowania narzędzi do
utrwalania reguł.

Po uzyskaniu potwierdzenia skrypt korzysta z aktywnego menedżera zapory:

- w aktywnym UFW dodaje trwałe reguły TCP i UDP ograniczone do interfejsu i
  podsieci;
- w aktywnym firewalld dodaje pasujące reguły typu rich rule dla obu
  protokołów w konfiguracji bieżącej i trwałej;
- na hoście `iptables-nft`/`iptables` dodaje wczesne reguły `INPUT` dla obu
  protokołów i utrwala je za pomocą `netfilter-persistent`; gdy dostępny jest systemd, włącza przy
  starcie systemu usługę odtwarzającą reguły;
- instaluje `iptables-persistent` przez `apt` tylko wtedy, gdy wariant oparty
  na iptables wymaga trwałości, a żadne obsługiwane narzędzie do utrwalania
  reguł nie jest dostępne;
- w Zaporze Windows Defender tworzy nazwaną regułę ruchu przychodzącego,
  ograniczoną do profilu `Private`, wybranego aliasu interfejsu, podsieci
  źródłowej RFC1918, protokołu TCP i portu połączenia zwrotnego. Nie zmienia
  profilu sieci z `Public` na `Private`.

Skrypt konfiguracyjny nigdy nie uruchamia wcześniej nieaktywnego UFW ani
firewalld.
W wariancie opartym na iptables zapisuje cały aktywny zestaw reguł IPv4 do
`/etc/iptables/rules.v4`, bez reguł IPv6; informuje o tym w prośbie o
potwierdzenie. Uruchom skrypt ponownie po zmianie sieci LAN, interfejsu lub
portu połączenia zwrotnego:

```bash
python3 scripts/configure_ota_firewall.py
python3 scripts/configure_ota_firewall.py --check
python3 scripts/configure_ota_firewall.py --dry-run
python3 scripts/configure_ota_firewall.py \
  --interface enp7s0 --network 192.168.2.0/24
```

W systemie Windows użyj interpretera Pythona z zarządzanego środowiska oraz
aliasu interfejsu wyświetlanego przez `Get-NetConnectionProfile`:

```powershell
.\.build\windows\venv\Scripts\python.exe `
  .\scripts\configure_ota_firewall.py --dry-run `
  --interface 'Wi-Fi' --network '192.168.2.0/24'
.\.build\windows\venv\Scripts\python.exe `
  .\scripts\configure_ota_firewall.py --check `
  --interface 'Wi-Fi' --network '192.168.2.0/24'
```

Jeśli sprawdzane połączenie ma profil `Public`, wybierz zaufaną sieć LAN i
przed dodaniem reguły świadomie zmień profil połączenia w ustawieniach Windows.
Zmiany wprowadź dopiero po przejrzeniu wyniku `--dry-run`, z poziomu
PowerShella uruchomionego z uprawnieniami administratora. Skrypt informuje o
wymaganych uprawnieniach, lecz sam nie wywołuje UAC.

Skrypt akceptuje wyłącznie źródłowe podsieci IPv4 z zakresów RFC1918. Opcja
`--yes` pozwala dodać regułę bez interakcji, jeśli wcześniej jawnie wskazano
interfejs i sieć. Skrypt nie otworzy portu, gdy nasłuchuje na nim już inny
proces. Narzędzie do wgrywania tworzy gniazdo nasłuchujące TCP tylko na czas
transferu; trwała reguła zapory nie uruchamia żadnej usługi w tle.

Określ trasę, interfejs używany przez połączenie zwrotne oraz aktywną
implementację zapory:

```bash
jh_ota_device_ip=192.168.2.200
ip route get "$jh_ota_device_ip"
sudo nft list ruleset
sudo iptables-save
```

Jako interfejs wejściowy podaj wartość `dev` wyświetloną przez `ip route get`.
Adres hosta w wyniku tego polecenia jest adresem docelowym połączenia
zwrotnego. Przy stałym porcie sprawdź, czy proces wgrywania rzeczywiście
nasłuchuje, i przechwyć przebieg nawiązywania połączenia:

```bash
ss -ltn 'sport = :8266'
sudo tcpdump -ni enp7s0 \
  'host 192.168.2.200 and (udp port 8266 or tcp port 8266)'
```

Jeśli w przechwyconym ruchu widać powtarzające się pakiety SYN urządzenia bez
odpowiedzi SYN-ACK, próba połączenia zwrotnego dotarła do hosta. Przyczyny
należy wtedy szukać w zaporze hosta albo w procesie nasłuchującym. Jeśli po
pomyślnym uwierzytelnieniu UDP nie pojawia się żaden SYN, sprawdź adres
połączenia zwrotnego podany urządzeniu, trasę oraz izolację klientów w punkcie
dostępowym.

Na hoście nftables zarządzanym przez warstwę zgodności `iptables-nft` skrypt
instaluje równoważną trwałą regułę. Wyłącznie na potrzeby ręcznej diagnostyki
można wstawić tymczasową regułę ograniczoną do źródłowego adresu urządzenia.
Najpierw potwierdź aktywny łańcuch `INPUT` za pomocą `nft list ruleset` lub
`iptables-save`:

```bash
sudo /usr/sbin/iptables-nft -I INPUT 1 \
  -i enp7s0 \
  -s 192.168.2.200/32 \
  -d 192.168.2.180/32 \
  -p tcp --dport 8266 \
  -m conntrack --ctstate NEW \
  -m comment --comment 'JaszczurHAL OTA callback' \
  -j ACCEPT
```

Zastąp interfejs i oba adresy wartościami z wyniku `ip route get`. Sprawdź
licznik za pomocą:

```bash
sudo /usr/sbin/iptables-nft \
  -L INPUT -n -v --line-numbers
```

Usuń tymczasową regułę, podając to samo pełne dopasowanie oraz `-D` zamiast
`-I ... 1`. Bezpośrednie zmiany w łańcuchu warstwy zgodności mogą zniknąć po
przeładowaniu zapory lub ponownym uruchomieniu systemu. Do zwykłej, trwałej
konfiguracji używaj skryptu pomocniczego.

Gdy `listenPort` wynosi zero, za pomocą `ss -ltnp` sprawdź port wybranego
gniazda nasłuchującego, a zakres portów hosta odczytaj poleceniem:

```bash
cat /proc/sys/net/ipv4/ip_local_port_range
```

Standardowa zapora stanowa zezwala na odpowiedź UDP na wychodzący z hosta
pakiet wykrywania lub zaproszenia. Restrykcyjne reguły ruchu wychodzącego
muszą dodatkowo zezwalać na UDP z hosta do urządzenia przez skonfigurowany
port OTA oraz na ruch odpowiedzi. Samo `jh-vscode` nie wymaga `sudo`.

Jeśli wykrywanie rozgłoszeniowe jest zablokowane, ale znasz adres urządzenia,
użyj `ota.host`, `--host` albo wpisz bezpośredni adres urządzenia w
`ota.broadcast`. Pozwala to pominąć jedynie pakiety rozgłoszeniowe; zapora
nadal musi zezwalać na połączenie zwrotne TCP.

<a id="potwierdzanie-rozruchu-próbnego-przywracanie-obrazu-i-odzyskiwanie-na-rp"></a>

## Próbny rozruch, przywracanie wersji i odzyskiwanie RP

Po udanym transferze program instalujący aktualizację zamienia zawartość slotu przejściowego i slotu programu. Nowy obraz uruchamia się w stanie `HAL_OTA_BOOT_TRIAL`. Każdy rozruch bez potwierdzenia zwiększa licznik prób. Po osiągnięciu zapisanego limitu program ponownie zamienia sloty i przywraca poprzedni obraz jako stabilny.

Wywołuj `hal_ota_confirm_boot_ex()` dopiero wtedy, gdy nowy obraz spełni
wszystkie kryteria poprawnego uruchomienia. Wywołanie tej funkcji dla obrazu,
który jest już stabilny, jest bezpieczne. W diagnostyce korzystaj z
`hal_ota_get_boot_info_ex()`, aby w dziennikach można było odróżnić zwykły
stabilny rozruch od rozruchu próbnego, przywrócenia poprzedniej wersji i
odzyskiwania.

Zachowaj możliwość odzyskania urządzenia przez USB:

- BOOTSEL wraz ze scalonym `firmware.uf2` pozwala ponownie zainstalować
  program rozruchowy instalujący aktualizację i aplikację, gdy awaria
  uniemożliwia uruchomienie sieci.
- Zmiana rozmiaru flash, układu obszarów OTA lub pamięci masowej albo targetu może
  pozostawić sektory z niezgodnymi informacjami o stanie OTA. Ponownie
  przygotuj urządzenie lub wymaż jego pamięć dopiero po zabezpieczeniu
  wszystkich potrzebnych danych LittleFS/EEPROM.
- Polecenia kasowania sektorów kontrolnych właściwe dla poszczególnych
  targetów, podane w opisie
  [sprzętowego testu natywnego OTA na RP](../../tests/hardware/rp_ota/README.pl.md),
  odnoszą się do dokładnego układu pamięci tego stanowiska testowego. Nie są to
  uniwersalne zakresy kasowania dla produktu.
- Fizyczny dostęp do BOOTSEL pozostaje poza granicą zaufania OTA.

<a id="granica-bezpieczeństwa-rp"></a>

## Zabezpieczenia i ograniczenia OTA na RP

W podpisanym kontenerze nagłówek z numerem wersji jest uwierzytelniany za pomocą
HMAC-SHA256. Przed aktywacją sprawdzane są również SHA-256 danych obrazu i CRC
nagłówka. To samo hasło uwierzytelnia
[wspólny mechanizm AUTH2 warstwy transportowej](#współdzielone-uwierzytelnianie-transportowe-auth2).
Zapewnia to uwierzytelnianie i integralność, ale nie poufność. HMAC-SHA256
obrazu RP i SHA-256 danych obrazu są sprawdzane niezależnie przed
zaakceptowaniem slotu przejściowego; AUTH2 nie zastępuje żadnego z tych
mechanizmów.

- firmware i oba artefakty `.ota` nie są szyfrowane;
- każdy, kto zna hasło, może stworzyć obraz, który urządzenie zaakceptuje;
- sama generacja obrazu nie zapobiega instalacji starszej wersji, dlatego
  poprawnie podpisany starszy obraz można wgrać ponownie, chyba że produkt
  narzuca własną politykę;
- używaj unikalnego hasła o dużej entropii dla każdego produktu lub grupy
  urządzeń;
- wykonuj OTA wyłącznie w zaufanym segmencie sieci albo dodaj właściwą dla
  produktu warstwę szyfrowanego transportu lub VPN.

Aktualny opis właściwości bezpieczeństwa znajduje się w dokumencie
[Bezpieczeństwo zależności i narzędzi](security_supply_chain.md#native-ota-security-boundary).

<a id="lista-kontrolna-rozwiązywania-problemów-rp"></a>

## Rozwiązywanie problemów z OTA na RP

Jeśli wykrywanie urządzeń lub wgrywanie zawiedzie, sprawdź kolejno:

1. `config-dump` wskazuje wybrany natywny target RP, płytkę WiFi, nazwę
   hosta, port UDP, nazwę zmiennej środowiskowej z hasłem oraz ścieżki
   artefaktów.
2. Firmware zbudowano z `HAL_ENABLE_OTA`; `firmware.ota` i scalony
   `firmware.uf2` znajdują się poniżej wyznaczonego `buildDir`.
   Na RP2040 `jh artifact merge-uf2` uzupełnia brakujące strony sektorów
   zawierających dane przed ostatnią stroną UF2 przeznaczoną do zapisu.
3. Urządzenie połączyło się z WiFi, `hal_ota_begin()` zwróciło true, a
   `hal_ota_handle()` nadal działa.
4. Firmware i host używają tego samego portu, nazwy hosta i dokładnie
   tych samych bajtów hasła. Jeśli narzędzie zgłasza brak `passwordEnv`,
   uruchom ponownie VS Code z odpowiednio skonfigurowanego środowiska.
5. Aktywny target jest zgodny z wykrytym urządzeniem. Przy kilku pasujących
   urządzeniach użyj `--interactive`, a przy znanym adresie - `--host`.
6. Pakiety rozgłoszeniowe docierają do właściwego interfejsu. Na hostach z
   wieloma interfejsami oraz w sieciach z routingiem preferuj adres
   rozgłoszeniowy konkretnej podsieci albo bezpośredni adres urządzenia.
7. Punkt dostępowy zezwala na ruch z urządzenia do hosta, a licznik reguły
   zapory hosta rośnie, gdy płytka rozpoczyna połączenie zwrotne TCP. Jeśli
   interfejs lub LAN się zmieniły, uruchom ponownie
   `scripts/configure_ota_firewall.py`.
8. Powtarzające się błędy uwierzytelniania zwykle oznaczają niezgodność
   hasła. Przekroczenie limitu czasu oczekiwania na zaakceptowanie połączenia
   TCP po udanym uwierzytelnieniu UDP zwykle wskazuje błędną regułę zapory dla
   połączenia zwrotnego albo nieprawidłową trasę.
9. Natychmiastowe przywrócenie poprzedniej wersji oznacza, że aplikacja nie
   potwierdziła próbnego rozruchu przed osiągnięciem limitu albo jej testy
   gotowości nigdy nie zakończyły się powodzeniem.
10. Płytka przenoszona między niezgodnymi obrazami różniącymi się targetem,
    runtime'em lub układem pamięci może wymagać ponownego przygotowania przez
    USB zgodnie z kontrolowaną procedurą albo wyczyszczenia metadanych OTA.
