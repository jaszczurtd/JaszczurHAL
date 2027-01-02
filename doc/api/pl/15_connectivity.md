# Łączność sieciowa

*Dostępne również [po angielsku](../en/15_connectivity.md).*

> **Część [Dokumentacji API JaszczurHAL](../../pl/JaszczurHAL_API.md)**

Rozdział opisuje łączenie z siecią WiFi, komunikację TCP/UDP, klientów HTTP/HTTPS i MQTT, serwery HTTP i WebSocket, powiadomienia, konsolę diagnostyczną, aktualizacje OTA oraz tunel WireGuard. Wspólne typy sieciowe znajdują się w `hal_net.h`; zgodność z wybranymi funkcjami BSD/POSIX zapewnia opcjonalny adapter `HAL_ENABLE_BSD_SOCKETS`.

JaszczurHAL wspiera sieć IPv4. IPv6 może działać przez natywny stos ESP32
lub systemu hosta, w tym Windows, ale pozostaje poza zakresem wsparcia
biblioteki. Przenośne aplikacje powinny korzystać z IPv4.

## Sieciowe API zwracające status

W nowym kodzie wybieraj warianty `_ex`, aby otrzymać dokładny wynik `hal_status_t` dla WiFi, rozwiązywania nazw, TCP, UDP, MQTT i WireGuard. Dotychczasowe API pozostaje dostępne. Warianty statusowe przekazują właściwy wynik - liczbę bajtów, zaakceptowane gniazdo lub stan drugiej strony - przez jawny parametr wyjściowy. Zmiana jest rozszerzeniem API, nie wymusza migracji istniejącego kodu.

Implementacje testowe i implementacje dla rodziny RP wykonują operacje WiFi, rozwiązywania nazw, TCP oraz UDP w funkcjach zwracających status. Dotychczasowe funkcje `bool`, liczbowe i zwracające uchwyt wywołują odpowiedni wariant statusowy; nie zawierają osobnej obsługi wejścia/wyjścia.

Przykładowe funkcje to `hal_wifi_begin_station_ex()`,
`hal_wifi_ping_status_ex()`, `hal_net_resolve_ipv4_ex()`,
`hal_tcp_socket_{connect,send,recv}_ex()`,
`hal_tcp_listener_{bind,listen,accept}_ex()`,
`hal_udp_socket_{bind,sendto,recvfrom}_ex()`, funkcje pomocnicze UDP `_ex`
zgodne ze starszym API pakietowym, `hal_mqtt_{connect,publish,subscribe}_ex()`,
`hal_notify_{open,send,poll,close}()` oraz
`hal_wireguard_{begin,peer_up,kick_handshake}_ex()`.

Dostępne warianty zwracające status:

```c
// WiFi i resolver
hal_status_t hal_wifi_set_mode_ex(hal_wifi_mode_t mode);
hal_status_t hal_wifi_disconnect_ex(bool erase_credentials);
hal_status_t hal_wifi_set_hostname_ex(const char *hostname);
hal_status_t hal_wifi_begin_station_ex(const char *ssid, const char *password,
                                       bool non_blocking);
hal_status_t hal_wifi_set_timeout_ms_ex(uint32_t timeout_ms);
hal_status_t hal_wifi_get_local_ip_ex(char *out, size_t out_size);
hal_status_t hal_wifi_get_dns_ip_ex(char *out, size_t out_size);
hal_status_t hal_wifi_get_mac_ex(char *out, size_t out_size);
hal_status_t hal_wifi_ping_status_ex(const char *host_or_ip,
                                     uint32_t timeout_ms, int *out_result);
hal_status_t hal_wifi_scan_networks_ex(int *out_count);
hal_status_t hal_wifi_get_scan_result_ex(size_t index,
                                         hal_wifi_scan_result_t *out);
hal_status_t hal_net_resolve_ipv4_ex(
    const char *host_or_ip, uint8_t out_addr[HAL_NET_IPV4_ADDR_LEN]);

// TCP oparte na uchwytach
hal_status_t hal_tcp_socket_open_ex(hal_tcp_socket_t *out_socket);
hal_status_t hal_tcp_socket_connect_ex(hal_tcp_socket_t socket,
                                       const hal_net_endpoint_t *remote,
                                       uint32_t timeout_ms);
hal_status_t hal_tcp_socket_send_ex(hal_tcp_socket_t socket, const void *data,
                                    size_t len, size_t *out_sent);
hal_status_t hal_tcp_socket_recv_ex(hal_tcp_socket_t socket, void *buffer,
                                    size_t max_len, uint32_t timeout_ms,
                                    size_t *out_received);
hal_status_t hal_tcp_listener_bind_ex(hal_tcp_listener_t listener,
                                      const hal_net_endpoint_t *local);
hal_status_t hal_tcp_listener_listen_ex(hal_tcp_listener_t listener,
                                        uint8_t backlog);
hal_status_t hal_tcp_listener_accept_ex(hal_tcp_listener_t listener,
                                        hal_net_endpoint_t *remote,
                                        uint32_t timeout_ms,
                                        hal_tcp_socket_t *out_socket);
hal_status_t hal_tcp_listener_open_ex(hal_tcp_listener_t *out_listener);

// UDP oparte na uchwytach i zgodności
hal_status_t hal_udp_socket_open_ex(hal_udp_socket_t *out_socket);
hal_status_t hal_udp_socket_bind_ex(hal_udp_socket_t socket,
                                    const hal_net_endpoint_t *local);
hal_status_t hal_udp_socket_sendto_ex(hal_udp_socket_t socket, const void *data,
                                      size_t len,
                                      const hal_net_endpoint_t *remote,
                                      size_t *out_sent);
hal_status_t hal_udp_socket_recvfrom_ex(hal_udp_socket_t socket, void *buffer,
                                        size_t max_len,
                                        hal_net_endpoint_t *remote,
                                        uint32_t timeout_ms,
                                        size_t *out_received);
hal_status_t hal_udp_begin_ex(uint16_t local_port);
hal_status_t hal_udp_parse_packet_ex(int *out_size);
hal_status_t hal_udp_read_ex(uint8_t *buffer, uint16_t max_len,
                             uint16_t *out_read);
hal_status_t hal_udp_remote_ip_ex(char *out, size_t out_size);
hal_status_t hal_udp_remote_port_ex(uint16_t *out_port);
hal_status_t hal_udp_begin_packet_ex(const char *host_or_ip,
                                     uint16_t remote_port);
hal_status_t hal_udp_begin_packet_remote_ex(void);
hal_status_t hal_udp_write_ex(const uint8_t *data, uint16_t len,
                              uint16_t *out_written);
hal_status_t hal_udp_write_str_ex(const char *text, uint16_t *out_written);
hal_status_t hal_udp_end_packet_ex(void);

// MQTT
hal_status_t hal_mqtt_set_server_ex(const char *host, uint16_t port);
hal_status_t hal_mqtt_set_callback_ex(hal_mqtt_message_callback_t callback,
                                      void *user);
hal_status_t hal_mqtt_set_keepalive_ex(uint16_t keepalive_s);
hal_status_t hal_mqtt_set_socket_timeout_ex(uint16_t timeout_s);
hal_status_t hal_mqtt_set_buffer_size_ex(uint16_t size);
hal_status_t hal_mqtt_connect_ex(const char *client_id);
hal_status_t hal_mqtt_connect_auth_ex(const char *client_id, const char *user,
                                      const char *pass);
hal_status_t hal_mqtt_loop_ex(void);
hal_status_t hal_mqtt_publish_ex(const char *topic, const uint8_t *payload,
                                 uint16_t payload_len, bool retained);
hal_status_t hal_mqtt_publish_str_ex(const char *topic, const char *payload,
                                     bool retained);
hal_status_t hal_mqtt_subscribe_ex(const char *topic, uint8_t qos);
hal_status_t hal_mqtt_unsubscribe_ex(const char *topic);

// WireGuard
hal_status_t hal_wireguard_begin_ex(
    const uint8_t local_ip[HAL_WIREGUARD_IPV4_OCTETS],
    const char *private_key, const char *remote_peer_address,
    const char *remote_peer_public_key, uint16_t remote_peer_port);
hal_status_t hal_wireguard_begin_advanced_ex(
    const uint8_t local_ip[HAL_WIREGUARD_IPV4_OCTETS], const char *private_key,
    const char *remote_peer_address, const char *remote_peer_public_key,
    uint16_t remote_peer_port,
    const uint8_t allowed_ip[HAL_WIREGUARD_IPV4_OCTETS],
    const uint8_t allowed_mask[HAL_WIREGUARD_IPV4_OCTETS]);
hal_status_t hal_wireguard_peer_up_ex(char *endpoint_ip_out,
                                      size_t endpoint_ip_out_size,
                                      uint16_t *endpoint_port_out,
                                      bool *out_peer_up);
hal_status_t hal_wireguard_kick_handshake_ex(
    const uint8_t probe_ip[HAL_WIREGUARD_IPV4_OCTETS], uint16_t probe_port,
    uint32_t min_interval_ms);
```

Nieprawidłowe argumenty zwykle powodują zwrot `HAL_EINVAL`. Brak wyniku
resolvera lub wyszukiwania jest zgłaszany jako `HAL_ENOENT`, brak klienta
oczekującego na `accept()` jako `HAL_EAGAIN`, wyczerpanie puli jako
`HAL_ENOMEM`, a próba wykonania operacji w niewłaściwym stanie gniazda jako
`HAL_ESTATE`. Publiczne funkcje statusowe backendów RP CYW43 konsekwentnie
zgłaszają:

- `HAL_EUNSUPPORTED`, gdy wybrany profil płytki nie deklaruje całego
  wymaganego sprzętu radiowego;
- `HAL_EUNINIT`, gdy ten sprzęt jest zadeklarowany, ale nie zainicjalizował
  się pomyślnie;
- `HAL_EHW`, gdy podczas sondowania lub inicjalizacji sprzęt został uznany za
  uszkodzony.

Sama inicjalizacja zwraca pierwotny status sterownika. Późniejsze operacje
sieciowe zachowują i zwracają stan `HAL_EHW`. Zestaw Pico+PIM730 wymaga zarówno
obsługi CYW43, jak i zewnętrznego modułu radiowego. Jeśli wstępna kontrola
konfiguracji zakończy się niepowodzeniem, backend nie zostanie uruchomiony,
a piny radia pozostaną nietknięte.
Analiza numerycznych adresów IPv4 i adresów WireGuard oraz funkcje MQTT
zmieniające wyłącznie konfigurację pozostają dostępne bez połączenia z siecią. Błędy
transportu natywnego, które nie zmieniają stanu sprzętowego płytki, są
zgłaszane jako `HAL_EIO`. Pełne sygnatury znajdziesz w publicznych nagłówkach modułów.

## Wspólne typy sieciowe

`hal_net.h` zawiera proste typy wartościowe C, wspólne dla opartych na
uchwytach API UDP i TCP oraz warstw zgodności BSD/POSIX. Struktura punktu
końcowego przechowuje adres IPv4 lub IPv6 wraz z oznaczeniem jego rodziny.
Pola IPv6 i bity możliwości odzwierciedlają zachowanie natywnego backendu
i nie rozszerzają podanego wyżej zakresu wsparcia IPv4. Backend zwraca
`HAL_EUNSUPPORTED` dla rodzin adresów, których nie implementuje.

Dołącz wspólne typy przez publiczny nagłówek:

```c
#include <hal/network/hal_net.h>
```

Nagłówek definiuje `hal_net_family_t`, `hal_net_endpoint_t` oraz
`hal_net_capabilities_t`. Flagi możliwości to `HAL_NET_CAP_IPV4`,
`HAL_NET_CAP_IPV6` i `HAL_NET_CAP_DUAL_STACK`; `HAL_NET_TIMEOUT_FOREVER`
oznacza oczekiwanie bez ustalonego limitu czasu. [Pełne deklaracje](../../../src/hal/network/hal_net.h)
znajdują się w nagłówku.

Przy włączonym `HAL_ENABLE_WIFI` funkcja `hal_net_get_capabilities_ex(...)`
podaje rodziny adresów obsługiwane przez wybrany backend. `hal_net_service()`
pozwala mu wykonać ograniczoną porcję pracy; funkcje resolvera opisano poniżej.

Bajty adresu są przechowywane w kolejności sieciowej (network byte order).
`addr_len` wynosi cztery dla IPv4 i szesnaście dla IPv6; `scope_id` określa
zakres interfejsu IPv6. Pole `port` jest w kolejności hosta (host byte
order); adaptery POSIX wykonują własną konwersję `htons()` / `ntohs()` na
granicy API.

**Uwagi dotyczące resolvera:**

- `hal_net_resolve_ex(...)` przyjmuje adresy numeryczne lub nazwy hostów,
  preferowaną rodzinę adresów oraz tablicę wyników o rozmiarze określonym przez
  wywołującego. `HAL_EOVERFLOW` podaje wymaganą liczbę elementów i nie zapisuje
  niekompletnego wyniku. Nieznana nazwa oraz nazwa bez adresu z podanej rodziny
  dają `HAL_ENOENT`.
- `hal_net_resolve_ipv4(...)` przyjmuje dosłowny zapis IPv4 z kropkami lub
  nazwę hosta i zapisuje cztery oktety jej pierwszego adresu IPv4. Wywołujący
  przechowuje port transportowy osobno. Nazwa może mieć do 8 adresów IPv4,
  a na backendzie hostowym 16; większą liczbę `hal_net_resolve_ipv4_ex(...)`
  zgłasza statusem `HAL_EOVERFLOW`.
- Backend hostowy zwraca każdy adres raz, także gdy baza hostów wymienia go
  kilka razy albo biblioteka C powtarza go dla każdego typu gniazda.
- Implementacja testowa rozpoznaje dosłowne adresy IPv4, `localhost` oraz wpisy
  testowe dodane przez `hal_mock_net_set_dns_entry(...)`.
- Backendy CYW43 rozpoznają dosłowne adresy numeryczne lokalnie, natomiast
  nazwy hostów rozwiązują przez własny resolver lwIP. Rozwiązywanie nazw
  wymaga zainicjalizowanego sprzętu; analiza adresu dosłownego go nie wymaga.
- ESP32-S3 pyta klienta DNS z lwIP ESP-IDF, gdy WiFi/`esp_netif` osiągnie stan
  gotowości, i zwraca wszystkie adresy, które stos przechowuje dla nazwy
  (`CONFIG_LWIP_DNS_MAX_HOST_IP`). Własny resolver podpięty przez
  `LWIP_HOOK_DNS_EXTERNAL_RESOLVE` może od razu podać tyle samo adresów,
  a w późniejszym callbacku przekazuje jeden.
- Backend hostowy sam rozpoznaje dosłowne adresy IPv4 i IPv6, a nazwy hostów
  rozwiązuje przez `getaddrinfo()` systemu operacyjnego.

**Funkcje testowe rozwiązywania nazw:**
```c
void hal_mock_net_reset(void);
bool hal_mock_net_set_dns_entry(const char *host, const char *ip);
```

### Natywny backend ESP32-S3 i zakres objęty weryfikacją

Backend ESP32-S3 inicjalizuje NVS, `esp_netif`, domyślną pętlę zdarzeń ESP,
interfejs stacji oraz natywny sterownik WiFi używany przez istniejące publiczne
API HAL. Handlery zdarzeń odwzorowują w stanie HAL zdarzenia uruchomienia,
połączenia i rozłączenia stacji, przydzielenia adresu IPv4, skanowania,
uwierzytelniania, braku sieci, ponownego łączenia i zamknięcia. Uchwyty TCP i UDP są przydzielane
z pul o stałej pojemności, a liczniki generacji chronią przed użyciem
nieaktualnego uchwytu. Pod tą warstwą działają natywne gniazda lwIP oraz
`select()`; ten sam kod gniazd wykorzystuje backend hostowy. `HAL_ENABLE_BSD_SOCKETS` udostępnia natywne API BSD z ESP-IDF,
zamiast ponownie definiować wspólne symbole warstwy zgodności.

W ramach tego samego grafu zależności budowane są: wspólny klient TLS BearSSL,
klient HTTP/HTTPS, nieszyfrowane serwery HTTP i WebSocket, MQTT z opcjonalnym
TLS, obsługa NTP i czasu, OTA przyjmujące surowy obraz aplikacji ESP oraz
WireGuard korzystający z portu rozszerzenia lwIP dla tej platformy. Publiczne
API nie udostępnia serwera TLS, serwera HTTPS ani WSS, ani klienta WebSocket.
`tests/fixtures/esp32s3_phase3` sprawdza wyliczanie zestawu funkcji, dobór
plików źródłowych i zależności, kompilację, linkowanie, partycje oraz artefakty.
Nie weryfikuje działania na sprzęcie, cyklu życia, rollbacku ani zachowania
w negatywnych testach bezpieczeństwa.

Zweryfikowane sprzętowo na Waveshare ESP32-S3-Zero z fixture'em na komputerze:

- [`tests/hardware/esp32s3_network`](../../../tests/hardware/esp32s3_network/README.pl.md)
  (zestaw podstawowy): cykl życia WiFi, skanowanie, błędy uwierzytelnienia
  i braku sieci, DHCP, DNS, ping, UDP i TCP po IPv4,
  gniazda używane z obu tasków aplikacji, teardown kończący odbiór
  zablokowany w drugim tasku, natywne API BSD, trasy i pliki HTTP, polecenia
  sieciowe, WebSocket, konsola sieciowa, błędni i powolni klienci,
  wyczerpanie puli, restart oraz zatrzymanie przy połączonych klientach;
- wariant `SERVICES` tego samego fixture'u: NTP z nieosiągalnym
  i nierozwiązywalnym serwerem podstawowym, czas libc, klient TLS z
  odrzuceniami błędnego hosta, obcego CA, certyfikatu wygasłego i jeszcze
  nieważnego, braku czasu, błędu entropii, anulowania, zerwanego handshake'u
  i timeoutu, klienci HTTP i HTTPS, MQTT i MQTTS oraz tunele WireGuard split
  i pełny, cykle begin/end, endpoint jako nazwa hosta, zamknięcie tunelu przy
  otwartych połączeniach i utrata WiFi pod tunelem;
- [`tests/hardware/esp32s3_ota`](../../../tests/hardware/esp32s3_ota/README.pl.md):
  OTA surowej aplikacji z odkrywaniem, odrzuceniami AUTH2, błędnymi obrazami
  i przerwanym transferem, próbą, wycofaniem i potwierdzeniem;
- długotrwały ruch TCP, UDP i DNS z obu tasków oraz UDP i TCP przez tunel
  WireGuard z kolejnymi odnowieniami kluczy.

Fixture ESP32-S3 sprawdza też natywne UDP i TCP po IPv6 link-local. Są to
dodatkowe próby diagnostyczne backendu, poza zakresem wsparcia JaszczurHAL.

Jeszcze niezweryfikowane sprzętowo: utrata adresu z DHCP bez rozłączenia,
błąd entropii w WireGuard i zanik zasilania w trakcie OTA.

### Backend hostowy dla programów i narzędzi

`HAL_NETWORK_BACKEND_HOST` uruchamia moduły sieciowe HAL w programie na
komputerze deweloperskim. Uchwyty TCP i UDP, resolver, serwer HTTP,
udostępnianie plików i serwer WebSocket działają wtedy na gniazdach systemu
operacyjnego: POSIX w Linuksie i Winsock w Windows. Backend wymaga
`HAL_TARGET_MOCK`, który dostarcza resztę środowiska hosta. Narzędzie może więc
udostępnić stronę albo strumień danych na `127.0.0.1` tym samym API, którego
urządzenie używa w sieci WiFi.

CMake buduje bibliotekę jednym wywołaniem; testy hostowe HAL linkują tę samą
bibliotekę:

```cmake
include(${JASZCZURHAL_ROOT}/cmake/jh_jhbase.cmake)
include(${JASZCZURHAL_ROOT}/cmake/jh_host_network.cmake)
set(JHBASE_HOST ON)
jh_add_jhbase()
jh_add_host_network_library(my_tool_hal)
target_link_libraries(my_tool PRIVATE my_tool_hal)
```

Biblioteka włącza `HAL_ENABLE_TCP`, `HAL_ENABLE_UDP`,
`HAL_ENABLE_HTTP_SERVER`, `HAL_ENABLE_HTTP_FILES` i `HAL_ENABLE_WEBSOCKET`,
wybiera `HAL_HOST_REAL_TIME`, a w Windows linkuje `ws2_32`. `JHBASE_HOST` dodaje
`jb::host` z gniazdami i z wątkami dla rozwiązywania nazw, które nie może
czekać. Narzędzie podnosi statyczne limity na swoim targecie biblioteki,
na przykład
`target_compile_definitions(my_tool_hal PUBLIC HAL_WEBSOCKET_MAX_PAYLOAD_SIZE=8192u)`.

Host może ustawić `local.port = 0` przy przypisywaniu gniazda nasłuchującego
TCP, żeby system wybrał wolny port. Po udanym przypisaniu wywołaj
`hal_tcp_listener_port_ex(listener, &port)`, aby odczytać go w kolejności
bajtów hosta.

Aby wysłać rozgłoszenie IPv4, przypisz gniazdo UDP do lokalnego portu i
wywołaj `hal_udp_socket_set_broadcast_ex(socket, true)` przed wysłaniem.
`hal_net_host_visit_ipv4_broadcasts()` przekazuje do callbacku adresy
rozgłoszeniowe aktywnych interfejsów IPv4. Skopiuj endpoint w callbacku,
jeśli chcesz go użyć później, i ustaw port przed przekazaniem do
`hal_udp_socket_sendto_ex()`. Gdy żaden interfejs nie obsługuje
rozgłaszania, funkcja nie wywołuje callbacku.

`hal_net_host_visit_ipv4_interfaces()` przekazuje do callbacku każdy
przypisany adres IPv4 aktywnego interfejsu i jego maskę podsieci. Lista
obejmuje też pętlę zwrotną i łącza punkt-punkt. Adres i maska są liczbami
w kolejności bajtów hosta. Wyrażenie `address & netmask` daje adres podsieci.
Skopiuj rekord, jeśli chcesz go użyć po powrocie z callbacku. Pole `index`
to numer interfejsu, czyli `scope_id` adresów IPv6 link-local na nim, albo 0,
gdy system go nie podaje.

Różnice względem urządzenia:

- Łączem sieciowym zarządza system operacyjny. Funkcje `hal_wifi` zwracają
  `HAL_EUNSUPPORTED`, a `hal_wifi_is_connected()` zwraca `false`.
- Program korzysta z systemowego API gniazd BSD, dlatego kompilacja odrzuca
  `HAL_ENABLE_BSD_SOCKETS`. WireGuard nie jest dostępny.
- Winsock startuje przy pierwszej operacji na gnieździe i działa do końca
  procesu.
- Procesy potomne uruchamiane przez program nie dziedziczą gniazd HAL.
- Nasłuchiwacz może ponownie zająć swój port zaraz po zamknięciu poprzedniego.
  W Windows adres jest zajmowany na wyłączność, więc inny proces go nie
  przejmie.
- Z `HAL_HOST_REAL_TIME` funkcje `hal_millis()`, `hal_micros()`
  i `hal_micros64()` liczą czas od pierwszego wywołania według monotonicznego
  zegara hosta, a `hal_delay_ms()` i `hal_delay_us()` usypiają wątek, więc
  timeouty serwerów HTTP i WebSocket biegną w czasie rzeczywistym. Funkcji
  czasu mocka (`hal_mock_set_millis()` i podobnych) w tym buildzie nie ma.

<a id="hal_wifi---wifi--opcjonalny---hal_enable_wifi"></a>

## `hal_wifi` - łączenie z siecią WiFi  *(opcjonalny - `HAL_ENABLE_WIFI`)*

Dla WiFi na RP wybierz płytkę z wbudowanym radiem (`picow` lub `pico2w`)
albo dodaj węzeł `pimoroni,pim730` do montażu zwykłego Pico w `device_tree.json`.
ESP32-S3 korzysta z natywnego radia zadeklarowanego przez profil płytki.
`HAL_ENABLE_WIFI` włącza wspólne API; moduły zależne, takie jak MQTT
czy WireGuard, włączają tę flagę automatycznie. Moduły sieciowe można również
skompilować dla zwykłego Pico bez radia, lecz publiczne wywołania zwracają
wtedy `HAL_EUNSUPPORTED` bez dostępu do pinów CYW43.

Gdy radio jest obecne, inicjalizują je jawnie
`hal_wifi_set_mode_ex(HAL_WIFI_MODE_STA)` i `hal_wifi_begin_station_ex(...)`.
Zapytania o stan, skanowanie i otwieranie połączeń nie inicjalizują radia
niejawnie.

Profile CYW43 zachowują fabryczny adres MAC radia, gdy jest on obecny w
pamięci OTP modułu. Obejmuje to adresy przydzielone przez Raspberry Pi,
takie jak `28:CD:C1:xx:xx:xx`. Jeśli radio zgłasza, że jego MAC OTP jest
nieustawiony, JaszczurHAL stosuje fallback z Pico SDK: lokalnie
administrowany adres unicast wyliczony z sześciu najmniej znaczących bajtów
UID płytki. Adres ten jest stały dla danej płytki i nie korzysta ze wspólnego
prefiksu UID występującego na wielu płytkach RP.
Po inicjalizacji `hal_wifi_get_mac_ex()` oraz interfejs lwIP używają tego
samego adresu zapisanego w stanie kontrolera CYW43. Jeśli adres znajduje się
w OTP, aplikacja nie może zastępować go osobno wygenerowanym adresem opartym
na UID płytki.

Dla profili RP CYW43 wywołanie `hal_wifi_begin_station_ex(..., true)` rozpoczyna
łączenie i wraca, gdy tylko CYW43 przyjmie żądanie. Po powrocie z funkcji
wywołujący może zwolnić lub nadpisać bufory SSID i hasła. Postęp połączenia
należy obsługiwać przez regularne wywoływanie `hal_wifi_get_state_ex()` albo
`hal_wifi_is_connected()`. Każde takie wywołanie wykonuje kolejny krok
backendu i udostępnia jeden ze stanów: łączenie, brak sieci, uwierzytelnianie,
DHCP lub połączenie. Przekazanie `false` wybiera blokujący wariant z timeoutem,
który czeka na uzyskanie dzierżawy DHCP.

Eksperymentalna implementacja dla STM32G474 obsługuje zewnętrzny CYW43/PIM730
zadeklarowany w `device_tree.json`. Komunikuje się z nim przez jednoprzewodowy
gSPI i korzysta z tego samego stosu lwIP w wersji ustalonej w projekcie.
Na przykład `examples/08_mqtt` udostępnia montaż `nucleo-pim730`. Bazowa
płytka `nucleo-g474re` nie ma radia i odrzuca kompilację sieci CYW43
bez takiego węzła. Łączenie stacji na STM32G474
przyjmuje oba warianty: blokujący jest ograniczony ustawionym timeoutem, a
nieblokujący rozpoczyna asocjację i raportuje postęp przez
`hal_wifi_get_state_ex()`, podczas gdy pętla serwisowa ją posuwa.

```c
#include <hal/network/hal_wifi.h>

typedef enum {
    HAL_WIFI_MODE_OFF    = 0,
    HAL_WIFI_MODE_STA    = 1,
    HAL_WIFI_MODE_AP     = 2,
    HAL_WIFI_MODE_AP_STA = 3,
} hal_wifi_mode_t;

typedef enum {
    HAL_WIFI_ENC_UNKNOWN = 0,
    HAL_WIFI_ENC_NONE,
    HAL_WIFI_ENC_WPA,
    HAL_WIFI_ENC_WPA2,
    HAL_WIFI_ENC_AUTO,
} hal_wifi_encryption_t;

typedef struct {
    char                  ssid[HAL_WIFI_SSID_MAX_LEN];
    uint8_t               bssid[HAL_WIFI_BSSID_LEN];
    hal_wifi_encryption_t encryption;
    int32_t               rssi;
    int32_t               channel;
} hal_wifi_scan_result_t;

bool    hal_wifi_set_mode(hal_wifi_mode_t mode);
bool    hal_wifi_disconnect(bool erase_credentials);
bool    hal_wifi_set_hostname(const char *hostname);
const char *hal_wifi_state_to_string(hal_wifi_state_t state);
bool    hal_wifi_begin_station(const char *ssid, const char *password, bool non_blocking);
bool    hal_wifi_set_timeout_ms(uint32_t timeout_ms);
bool    hal_wifi_is_connected(void);
int     hal_wifi_status(void);
bool    hal_wifi_has_local_ip(void);
int32_t hal_wifi_rssi(void);                        // dBm
int     hal_wifi_get_strength(void);                // 0..5 kresek
bool    hal_wifi_get_local_ip(char *out, size_t out_size);
bool    hal_wifi_get_dns_ip(char *out, size_t out_size);
bool    hal_wifi_get_mac(char *out, size_t out_size);
hal_status_t hal_wifi_set_mode_ex(hal_wifi_mode_t mode);
hal_status_t hal_wifi_disconnect_ex(bool erase_credentials);
hal_status_t hal_wifi_set_hostname_ex(const char *hostname);
hal_status_t hal_wifi_begin_station_ex(const char *ssid, const char *password,
                                       bool non_blocking);
hal_status_t hal_wifi_set_timeout_ms_ex(uint32_t timeout_ms);
hal_status_t hal_wifi_get_local_ip_ex(char *out, size_t out_size);
hal_status_t hal_wifi_get_dns_ip_ex(char *out, size_t out_size);
hal_status_t hal_wifi_get_mac_ex(char *out, size_t out_size);
int     hal_wifi_ping(const char *host_or_ip);      // >=0 ok, <0 błąd (używa timeoutu ustawionego przez hal_wifi_set_timeout_ms)
int     hal_wifi_ping_ex(const char *host_or_ip, uint32_t timeout_ms); // >=0 ok, <0 błąd (timeout dla pojedynczego wywołania)
hal_status_t hal_wifi_ping_status_ex(const char *host_or_ip,
                                     uint32_t timeout_ms, int *out_result);
int     hal_wifi_scan_networks(void);               // >=0 liczba wyników, <0 błąd
bool    hal_wifi_get_scan_result(size_t index, hal_wifi_scan_result_t *out);
hal_status_t hal_wifi_scan_networks_ex(int *out_count);
hal_status_t hal_wifi_get_scan_result_ex(size_t index,
                                         hal_wifi_scan_result_t *out);
const char *hal_wifi_encryption_to_string(hal_wifi_encryption_t encryption);
```

- **impl/rp2040:** sterownik CYW43 opracowany w JaszczurHAL oraz stos lwIP nad
  PIO/gSPI.
- **impl/stm32g474:** ta sama implementacja CYW43/lwIP nad jednoprzewodowym
  transportem gSPI STM32G474.
- **impl/esp32:** natywna obsługa cyklu życia stacji ESP-IDF korzystająca z NVS,
  `esp_netif`, domyślnej pętli zdarzeń, `esp_wifi`, DHCP/DNS, skanowania, pingu
  i zdarzeń ponownego łączenia.
- **impl/.mock:** funkcje pomocnicze pozwalają ustawiać stan implementacji
  testowej.

**Złe hasło WPA2:** sterownik CYW43 nie zgłasza błędnego klucza jako
`HAL_WIFI_STATE_AUTH_FAILED`. Punkt dostępowy odpowiada na nieudany
czterodrożny handshake rozłączeniem, które sterownik traktuje jak stan
przejściowy, i dalej ponawia asocjację. Obserwowalny objaw na każdej płytce z
CYW43 to stacja, która zostaje w `HAL_WIFI_STATE_CONNECTING` (czasem na przemian
z `HAL_WIFI_STATE_CONNECTED_NO_IP`) i nigdy nie osiąga
`HAL_WIFI_STATE_CONNECTED`. Stację, która nie wychodzi z tych stanów, traktuj
jako problem z poświadczeniami albo z zasięgiem; `hal_wifi_state_to_string()`
nazywa stan na potrzeby logu. `HAL_WIFI_STATE_AUTH_FAILED`
nadal raportuje te awarie uwierzytelnienia, które firmware zgłasza wprost.

**Współbieżność:** Backendy sprzętowe RP, STM32G474 i ESP32-S3
serializują wywołania publicznego API HAL. Wewnętrzne muteksy chronią stan
backendu, postęp obsługi sieci oraz dostęp do stosu. Deterministyczna
implementacja testowa jest przeznaczona do testów jednowątkowych, a jej stan
można ustawiać za pomocą funkcji pomocniczych.

**Pomocnicy mock:**
```c
void        hal_mock_wifi_reset(void);
void        hal_mock_wifi_set_connected(bool connected);
void        hal_mock_wifi_set_status(int status);
void        hal_mock_wifi_set_rssi(int32_t rssi);
void        hal_mock_wifi_set_local_ip(const char *ip);
void        hal_mock_wifi_set_dns_ip(const char *ip);
void        hal_mock_wifi_set_mac(const char *mac);
void        hal_mock_wifi_set_ping_result(int result);
const char *hal_mock_wifi_get_hostname(void);
uint32_t    hal_mock_wifi_get_timeout_ms(void);
bool        hal_mock_wifi_set_scan_result(size_t index,
                                          const char *ssid,
                                          hal_wifi_encryption_t encryption,
                                          const uint8_t bssid[HAL_WIFI_BSSID_LEN],
                                          int32_t channel,
                                          int32_t rssi);
```

### Konfiguracja i cykl życia backendu CYW43

Konfiguracja sprzętowa CYW43 wybiera wspólną implementację API, jedną magistralę i powiązany stos lwIP:

```c
#define HAL_NETWORK_BACKEND_CYW43
#define HAL_CYW43_STACK_LWIP
```

Konfiguracja płytki RP lub device tree generuje
`HAL_CYW43_BUS_PICO_PIO` i pasujące piny.
Pico W, Pico 2 W i Pico+PIM730 korzystają z tego samego mechanizmu obsługi
cyklu życia backendu. Transport PIO wylicza swój dzielnik zegara 16.8 na
podstawie bieżącego `clk_sys` i `HAL_CYW43_GSPI_TARGET_HZ` (domyślnie
31,25 MHz). Następnie wybiera odpowiedni program próbkowania dla wysokiej
lub niskiej prędkości, nie przekraczając częstotliwości docelowej. Próba
zmiany `clk_sys` przy aktywnym backendzie jest odrzucana. Najpierw wyłącz
sieć, potem zmień zegar i ponownie ją zainicjalizuj.

Dla STM32G474 zadeklaruj węzeł `pimoroni,pim730` na `nucleo-g474re`
i wybierz jego montaż. Wygenerowane nagłówki dostarczają backend, magistralę,
stos i zakodowane piny; aplikacja nie może ręcznie powielać tych definicji.
Montaż `nucleo-pim730` w `examples/08_mqtt` używa następujących połączeń:

| PIM730 | STM32G474 | Złącze Nucleo |
|---|---|---|
| `CS` | `PB12` | CN10 pin 16 |
| `DAT` | `PB15` | CN10 pin 26 |
| `WL_ON` | `PB14` | CN10 pin 28 |
| `CLK` | `PB13` | CN10 pin 30 |
| `GND` | GND | CN10 pin 20 |
| `3V3` | 3.3 V | CN7 pin 16 |

PIM730 to urządzenie 3,0-3,3 V; nigdy nie podłączaj go do 5 V. `DAT` to
połączona linia wejścia/wyjścia danych oraz wybudzania hosta (host-wake).
Używaj krótkiego, bezpośredniego okablowania. Obsługiwany opis PIM730 zakłada, że
ścieżka `BT_ON`-`WL_ON` na PIM730, przeznaczona w razie potrzeby do przecięcia,
pozostaje nienaruszona. Pin `BT_ON`/`BL_ON` nie wymaga wtedy żadnego innego
połączenia. Sprawdź tę ścieżkę przed użyciem montażu. Jej przecięcie wymaga
osobnego sterowania zasilaniem Bluetooth, którego opis PIM730 obecnie
nie obsługuje.

Równoważna wygenerowana konfiguracja wygląda następująco:

```c
#define HAL_NETWORK_BACKEND_CYW43
#define HAL_CYW43_BUS_STM32_GSPI
#define HAL_CYW43_STACK_LWIP
#define HAL_CYW43_PIN_WL_ON       /* zakodowany GPIO STM32 */
#define HAL_CYW43_PIN_CHIP_SELECT /* zakodowany GPIO STM32 */
#define HAL_CYW43_PIN_DATA        /* współdzielony GPIO DAT/wybudzania hosta */
#define HAL_CYW43_PIN_CLOCK       /* zakodowany GPIO STM32 */
#define HAL_CYW43_MAX_TRANSACTION_BYTES 2048u
```

Cztery piny muszą być różnymi, prawidłowymi GPIO STM32G474. Maksymalny rozmiar
transakcji nie może być mniejszy niż osiem bajtów i musi być wielokrotnością
czterech. Obsługa danych gSPI działa w trybie odpytywania, a jej taktowanie
jest wyznaczane na podstawie licznika cykli DWT. Dzięki temu także po zmianie
zegara systemowego półokres jest wyznaczany z bezpiecznym zapasem. Linia DAT zmienia
kierunek zależnie od tego, czy dane są nadawane, czy odbierane. Zbocze sygnału
wybudzenia hosta obsługuje przerwanie EXTI o wysokim priorytecie, uzbrajane
na jedno wywołanie: ISR maskuje linię i zleca pracę, a kod obsługi uzbraja ją
ponownie po obsłużeniu wszystkich oczekujących prac CYW43/lwIP.

Oba backendy odpowiadają za zasilenie CYW43, wgranie firmware'u, interfejs
sieciowy lwIP, DHCP, DNS, odpowiedzi ICMP echo, bezpośrednią obsługę UDP/TCP,
skanowanie oraz zamknięcie całego podsystemu. `hal_net_service()` wykonuje
jedną iterację obsługi o ograniczonym zakresie. W konfiguracjach RP bez systemu RTOS oraz
na STM32G474 stosowany jest model oparty na odpytywaniu. Kod działający pod
kontrolą FreeRTOS korzysta jednak z tego samego, serializowanego kontekstu
stosu. Inicjalizacja, pule gniazd i nasłuchiwaczy oraz deinicjalizacja są
chronione oddzielnie. Dzięki temu deinicjalizacja zamyka wszystkie uchwyty
publicznego API przed zatrzymaniem lwIP, radia i magistrali.

Zużycie pamięci przez sieć ograniczają pule określane podczas kompilacji.
Głównymi ustawieniami są `HAL_TCP_SOCKET_MAX_INSTANCES` (domyślnie 4),
`HAL_TCP_LISTENER_MAX_INSTANCES` (domyślnie 2), `HAL_UDP_SOCKET_MAX_INSTANCES`
(domyślnie 4), `HAL_LWIP_TCP_RX_LIMIT` (domyślnie 16 KiB na silnik TCP),
`HAL_LWIP_TCP_ACCEPT_QUEUE_DEPTH` (domyślnie 5) oraz
`HAL_LWIP_UDP_RX_QUEUE_DEPTH` (domyślnie 4). Dobieraj te wartości razem z
`HAL_CYW43_MAX_TRANSACTION_BYTES` oraz wybraną konfiguracją lwIP, uwzględniając
ilość SRAM dostępną na platformie docelowej.

---

<a id="halhttpclient-httphttps-client-opt-in-halenablehttpclient"></a>

<a id="hal_http_client---klient-httphttps--opt-in---hal_enable_http_client"></a>

## `hal_http_client` - żądania HTTP i HTTPS  *(opt-in - `HAL_ENABLE_HTTP_CLIENT`)*

Wykonywanie pojedynczego żądania HTTP/1.1 z limitem czasu. Dla HTTP moduł korzysta z TCP HAL, a dla HTTPS z klienta TLS BearSSL weryfikującego certyfikat. `HAL_ENABLE_HTTP_CLIENT` włącza TCP i WiFi; HTTPS wymaga dodatkowo `HAL_ENABLE_TLS`.

```c
#include <hal/network/http/hal_http_client.h>

hal_http_client_request_t request;
hal_http_client_request_init(&request);
request.transport = HAL_HTTP_CLIENT_TRANSPORT_PLAINTEXT;
request.host = "example.com";
request.port = 80u;
request.method = "GET";
request.path = "/";
request.timeout_ms = 15000u;

uint8_t body[512];
hal_http_client_response_t response;
hal_status_t status =
    hal_http_client_perform_ex(&request, body, sizeof(body), &response);
```

Żądanie może odwoływać się do nagłówków przechowywanych przez wywołującego oraz
opcjonalnego ciała. Walidacja danych wejściowych odrzuca puste hosty,
nieprawidłowe metody, ścieżki, które nie są bezwzględne, wstrzyknięcia CR/LF, zerowe
porty/timeouty oraz niespójne pary wskaźnik/licznik.
`hal_http_client_request_init()` wybiera zwykłe GET `/`, port 80 oraz
15-sekundowy timeout.

Dla HTTPS ustaw `transport` na `HAL_HTTP_CLIENT_TRANSPORT_TLS`, zwykle użyj
portu 443 i wskaż w `tls_security` skonfigurowany magazyn zaufania, callback
czasu i callback entropii. Jednorazowe wywołanie tworzy klienta TLS w trybie
`bounded-worker`. Timeout żądania obowiązuje podczas łączenia, odczytu,
zapisu i zamykania. BearSSL weryfikuje nazwę hosta, a transport jest zamykany
przed powrotem z funkcji. Kotwica zaufania oraz dane używane przez callbacki
muszą pozostać ważne przez cały czas wykonywania wywołania.

Klient wysyła `Connection: close`, parsuje linie statusu HTTP/1.0 lub
HTTP/1.1, rozpoznaje `Content-Length` i odczytuje treść do zadeklarowanej
długości albo do zamknięcia połączenia. Treść odpowiedzi jest kopiowana bez
terminatora. Jeśli bufor wywołującego okaże się za mały, `HAL_EOVERFLOW`
zwraca wymaganą długość treści. Kodowanie transferu `chunked` powoduje zwrot
`HAL_EUNSUPPORTED`.

Odpowiedź na żądanie HEAD oraz każda odpowiedź 204 lub 304 nie ma treści
niezależnie od `Content-Length`: wywołanie kończy się po nagłówkach, a
`content_length` nadal podaje zadeklarowaną wartość. `Content-Length: 0`
również kończy odbiór na końcu nagłówków. Odpowiedzi pośrednie 1xx są
pomijane aż do nadejścia odpowiedzi właściwej; 101 kończy się statusem
`HAL_EPROTO`.

- **Implementacja:** `hal/network/http/hal_http_client.cpp`.
- **Testy:** `test_hal_http_client` obejmuje walidację, obsługę fragmentowanych
  nagłówków i metadanych odpowiedzi oraz kopiowanie treści do bufora o ograniczonym
  rozmiarze. `test_hal_http_client_plaintext_compile` sprawdza możliwość zbudowania
  konfiguracji bez TLS. Zweryfikowana ścieżka klienta HTTP/HTTPS jest częścią
  [`examples/18_freertos_suite`](../../../examples/18_freertos_suite/README.pl.md).

---

<a id="halnotify-notifications-opt-in-halenablenotify"></a>

<a id="hal_notify---powiadomienia--opt-in---hal_enable_notify"></a>

## `hal_notify` - wysyłanie powiadomień  *(opt-in - `HAL_ENABLE_NOTIFY`)*

Wysyłanie powiadomień przez skonfigurowane kanały. Każdy kanał ma własny format domyślny, limit czasu i synchronizację wysyłania. Uchwyty zawierają liczniki generacji, które pozwalają rozpoznawać nieaktualne odwołania. Wspólna implementacja zarządza otwieraniem i zamykaniem kanałów, a wybrany backend przechowuje konfigurację protokołu.

```c
#include <hal/network/notify/hal_notify.h>

hal_notify_telegram_config_t telegram;
hal_notify_telegram_config_init(&telegram);
telegram.bot_token = TELEGRAM_BOT_TOKEN;
telegram.default_chat_id = TELEGRAM_CHAT_ID;
telegram.tls_security = &telegram_tls_security;

hal_notify_config_t notify;
hal_notify_config_init(&notify);
notify.backend = hal_notify_telegram_backend();
notify.backend_config = &telegram;
notify.device_name = "garage";

hal_notify_channel_t channel;
hal_notify_open(&notify, &channel);

hal_notify_message_t message;
hal_notify_message_init(&message);
message.title = "ECU alert";
message.body = "Coolant temperature threshold exceeded.";
message.severity = HAL_NOTIFY_SEVERITY_ERROR;

hal_notify_receipt_t receipt;
hal_notify_send(channel, &message, &receipt);
```

Pierwszym dostępnym backendem jest Telegram. Włącza go
`HAL_ENABLE_NOTIFY_TELEGRAM`, które włącza też `HAL_ENABLE_NOTIFY`,
`HAL_ENABLE_HTTP_CLIENT`, `HAL_ENABLE_TLS` i `HAL_ENABLE_CJSON`. Backend wysyła
żądania `sendMessage` Telegram Bot API przez `hal_http_client_perform_ex()`.
Wysyłanie do publicznego hosta `api.telegram.org` wymaga HTTPS oraz wskaźnika
`hal_tls_security_config_t` różnego od `NULL`. Zwykły HTTP jest dozwolony
wyłącznie dla niestandardowego hosta podanego przez wywołującego, na przykład
lokalnego proxy lub lokalnego wdrożenia Bot API. Porównanie z publicznym hostem
nie rozróżnia wielkości liter ASCII i dopuszcza końcową kropkę w bezwzględnej
nazwie DNS. Różna pisownia nie pozwala więc ominąć tej reguły.

Konfiguracja backendu przechowuje jedynie odwołania do napisów i danych
konfiguracyjnych TLS przekazanych przez wywołującego. JaszczurHAL nie zapisuje
ani nie konfiguruje tokenu bota czy identyfikatora czatu. Aplikacja powinna
pobrać te dane z własnego magazynu poświadczeń, zapewnić ważność wskazywanych
buforów aż do wywołania `hal_notify_close()`, a następnie zwolnić je zgodnie
z zasadami tego magazynu. Wiadomość dziedziczy `device_name` ustawiony dla
kanału, jeśli sama nie podaje innej wartości.

Backend Telegram dodaje na początku wiadomości poziom ważności i opcjonalną
tożsamość urządzenia, na przykład `[ERROR] [garage] ECU alert`. Wiadomości
w postaci zwykłego tekstu, które przekraczają limit jednego żądania
`HAL_NOTIFY_TELEGRAM_TEXT_MAX` (domyślnie 3500 bajtów), są dzielone na
granicach znaków UTF-8, najlepiej w pobliżu białych znaków. Poszczególne
części otrzymują oznaczenia `(1/N)`, `(2/N)` itd. Limit uwzględnia wygenerowany
prefiks i pozostawia zapas względem limitu 4096 znaków funkcji `sendMessage`
Telegrama. Wiadomości sformatowane jako MarkdownV2 lub HTML nie są dzielone
automatycznie, ponieważ mogłoby to uszkodzić składnię przekazaną przez
wywołującego. Zbyt długa wiadomość sformatowana zwraca `HAL_EOVERFLOW`.

`HAL_NOTIFY_MESSAGE_SILENT` odwzorowuje się na `disable_notification`
Telegrama, natomiast `HAL_NOTIFY_MESSAGE_SUPPRESS_LINK_PREVIEW` używa opcji
podglądu linku Telegrama. Błędy HTTP/API Telegrama są zgłaszane przez
`hal_status_t` oraz opcjonalne pola `hal_notify_receipt_t`: status HTTP/API,
błąd zwrócony przez providera, wartość `retry-after` oraz identyfikator
wiadomości nadany przez providera. Pola `parts_sent` i `parts_total` informują
o postępie wysyłania wiadomości wieloczęściowej;
`HAL_NOTIFY_RECEIPT_PARTIAL_DELIVERY` oznacza, że co najmniej jedna część
została zaakceptowana, zanim kolejna część zawiodła. Dostarczanie
wieloczęściowe nie jest więc atomowe.

`hal_notify_send()` jest synchronicznym wywołaniem z timeoutem. W przypadku
podzielonej wiadomości może wykonać kilka żądań HTTP. Jeżeli główna pętla
sterująca musi pozostać responsywna, należy wywoływać tę funkcję z osobnego
zadania aplikacji lub RTOS. `hal_notify_poll()` obsługuje tylko backendy
działające w modelu odpytywania; nie zmienia backendu
synchronicznego w asynchroniczny. Gdy backend można zamknąć natychmiast,
`hal_notify_close()` zwraca jego status. Jeśli kanał jest już używany przez
inną operację, zamknięcie zostaje odroczone. Wynik zamknięcia zwróci ostatnia
operacja, o ile sama nie zakończy się błędem.

- **Implementacja:** `hal/network/notify/hal_notify.cpp` oraz
  `hal/network/notify/hal_notify_telegram.cpp`.
- **Testy:** `test_hal_notify` obejmuje walidację wspólnego API, wywołanie
  testowego backendu, cykl życia uchwytu i błędy zamknięcia, JSON/prefiksy żądań
  Telegrama, ujednolicone odrzucanie HTTP dla publicznego hosta, dostarczanie
  wieloczęściowe oraz mapowanie ograniczeń liczby żądań (`rate limit`).
  `test_hal_notify_c_compile` obejmuje interfejs nagłówka C.

---

<a id="hal_http_server---serwer-http11--opt-in---hal_enable_http_server"></a>

## `hal_http_server` - obsługa żądań HTTP  *(opt-in - `HAL_ENABLE_HTTP_SERVER`)*

Obsługa żądań HTTP/1.1 przez zarejestrowane trasy, bez osobnego wątku serwera. Aplikacja regularnie wywołuje funkcję obsługi. Serwer korzysta z gniazd `hal_tcp`; `HAL_ENABLE_HTTP_SERVER` włącza `HAL_ENABLE_TCP`, a w obecnych konfiguracjach sieciowych także `HAL_ENABLE_WIFI`.

Zakres obsługi:

- dokładne dopasowywanie tras na podstawie metody i ścieżki,
- jedno żądanie na połączenie TCP,
- parsowanie metod `GET`, `HEAD`, `POST`, `PUT`, `DELETE` i `OPTIONS`,
- przekazywanie handlerowi ciągu zapytania, nagłówków i treści żądania,
- buforowanie treści odpowiedzi z automatycznym nagłówkiem `Content-Length`,
- rejestracja tras dokładnych i prefiksowych,
- jawne funkcje pomocnicze do ustawiania statusu, typu zawartości i nagłówków
  odpowiedzi,
- kooperacyjna pętla obsługi `hal_http_server_poll()`.

```c
#include <hal/network/http/hal_http_server.h>

typedef enum {
  HAL_HTTP_METHOD_UNKNOWN = 0,
  HAL_HTTP_METHOD_GET,
  HAL_HTTP_METHOD_HEAD,
  HAL_HTTP_METHOD_POST,
  HAL_HTTP_METHOD_PUT,
  HAL_HTTP_METHOD_DELETE,
  HAL_HTTP_METHOD_OPTIONS
} hal_http_method_t;

typedef struct {
  const char *name;
  const char *value;
} hal_http_header_t;

typedef struct {
  hal_http_method_t method;
  const char *path;
  const char *query;
  const char *body;
  size_t body_len;
  const hal_http_header_t *headers;
  size_t header_count;
  hal_net_endpoint_t remote;
} hal_http_request_t;

typedef hal_status_t (*hal_http_handler_t)(const hal_http_request_t *request,
                                           hal_http_response_t *response,
                                           void *user);

hal_status_t hal_http_server_route(hal_http_method_t method, const char *path,
                                   hal_http_handler_t handler, void *user);
hal_status_t hal_http_server_route_prefix(hal_http_method_t method,
                                          const char *path_prefix,
                                          hal_http_handler_t handler,
                                          void *user);
void hal_http_server_clear_routes(void);
hal_status_t hal_http_server_start(uint16_t port);
hal_status_t hal_http_server_start_ex(const hal_net_endpoint_t *local);
void hal_http_server_stop(void);
bool hal_http_server_is_running(void);
void hal_http_server_poll(void);

hal_status_t hal_http_response_set_status(hal_http_response_t *response,
                                          uint16_t status_code,
                                          const char *reason);
hal_status_t hal_http_response_set_content_type(
    hal_http_response_t *response,
    const char *content_type);
hal_status_t hal_http_response_set_header(hal_http_response_t *response,
                                          const char *name,
                                          const char *value);
hal_status_t hal_http_response_write(hal_http_response_t *response,
                                     const void *data,
                                     size_t len);
hal_status_t hal_http_response_write_str(hal_http_response_t *response,
                                         const char *text);
const char *hal_http_request_get_header(const hal_http_request_t *request,
                                        const char *name);
const char *hal_http_method_to_string(hal_http_method_t method);
```

Przykładowy handler:

```c
static hal_status_t status_route(const hal_http_request_t *request,
                                 hal_http_response_t *response,
                                 void *user) {
  (void)user;
  const char *content_type =
      hal_http_request_get_header(request, "Content-Type");
  (void)content_type;
  hal_status_t status =
      hal_http_response_set_content_type(response, "application/json");
  if (status != HAL_OK) {
    return status;
  }
  return hal_http_response_write_str(response, "{\"ok\":true}");
}
```

Uruchamianie i obsługa z pętli aplikacji:

```c
hal_http_server_route(HAL_HTTP_METHOD_GET, "/api/status", status_route, NULL);
hal_http_server_start(80);

for (;;) {
  hal_http_server_poll();
}
```

`hal_http_server_start(port)` nasłuchuje na wszystkich interfejsach IPv4.
`hal_http_server_start_ex()` przyjmuje jeden adres lokalny. Adres loopback
sprawia, że serwer jest osiągalny tylko z tego samego komputera, co pasuje do
narzędzi hostowych:

```c
hal_net_endpoint_t local = {0};
local.family = HAL_NET_AF_INET;
local.addr_len = HAL_NET_IPV4_ADDR_LEN;
local.addr[0] = 127u;
local.addr[3] = 1u;
local.port = 8080u;
hal_status_t status = hal_http_server_start_ex(&local);
```

Obie funkcje zwracają `HAL_EINVAL` dla portu 0 albo błędnego adresu,
`HAL_EUNSUPPORTED`, gdy backend nie obsługuje rodziny adresów, oraz
`HAL_EBUSY`, gdy adres jest już zajęty. Gdy serwer działa, kolejne
uruchomienie zwraca `HAL_OK` i zachowuje dotychczasowy nasłuchiwacz.

Domyślne limity statyczne można nadpisać przed dołączeniem nagłówków HAL:

```c
#define HAL_HTTP_SERVER_MAX_ROUTES 8u
#define HAL_HTTP_SERVER_MAX_CLIENTS 2u
#define HAL_HTTP_SERVER_REQUEST_BUFFER_SIZE 512u
#define HAL_HTTP_SERVER_RESPONSE_BUFFER_SIZE 1024u
#define HAL_HTTP_SERVER_MAX_REQUEST_HEADERS 12u
#define HAL_HTTP_SERVER_MAX_RESPONSE_HEADERS 8u
#define HAL_HTTP_SERVER_RESPONSE_HEADER_SIZE 512u
#define HAL_HTTP_SERVER_DEFAULT_BACKLOG 2u
#define HAL_HTTP_SERVER_FIRST_BYTE_TIMEOUT_MS 5000u
#define HAL_HTTP_SERVER_REQUEST_TIMEOUT_MS 15000u
#define HAL_HTTP_SERVER_RESPONSE_TIMEOUT_MS 15000u
#define HAL_HTTP_SERVER_IDLE_TIMEOUT_MS 5000u
```

Klient musi wysłać pierwszy bajt i całe żądanie w ich limitach, liczonych od
przyjęcia połączenia, a przerwa między bajtami nie może przekroczyć limitu
bezczynności. Serwer sprawdza te limity przed odczytem, więc żądanie, którego
ostatnie bajty zastanie za późno, dostaje odpowiedź 408 i nie trafia do handlera.
Wywołuj `hal_http_server_poll()` częściej niż wynosi najkrótszy limit i pamiętaj,
że powolny handler zużywa czas pozostałych klientów. Odpowiedź na HEAD nie ma
treści także wtedy, gdy zgłasza błąd.

Jedno wywołanie przyjmuje najwyżej `HAL_HTTP_SERVER_MAX_CLIENTS` + 1 nowych
połączeń. Połączenie, które klient zakończył wcześniej, serwer zamyka, więc
klienci, którzy zrezygnowali, nie wypierają następnego. Klienta, dla którego nie
ma wolnego miejsca, rozłącza. Klient, który zamknął tylko swoją stronę wysyłania,
nadal dostaje całą odpowiedź.

Połączenie przenosi jedno żądanie, a bajty za nim serwer pomija. Całe żądanie
może mieć `HAL_HTTP_SERVER_REQUEST_BUFFER_SIZE` - 2 bajty. Większe dostaje
odpowiedź 413, a gdy za długa jest treść, to od razu po nagłówkach, które ją
zapowiadają.

Każdy klient ma bufor odpowiedzi o rozmiarze `HAL_HTTP_SERVER_RESPONSE_HEADER_SIZE`
plus `HAL_HTTP_SERVER_RESPONSE_BUFFER_SIZE` (domyślnie 1536 bajtów). Handler
wykonuje się raz; `hal_http_server_poll()` podejmuje jedną próbę zapisu na klienta
i w kolejnych wywołaniach wznawia częściowe zapisy lub operacje zakończone
`HAL_EAGAIN`. Oczekiwanie na miejsce w TCP nie zatrzymuje obsługi pozostałych
klientów. Połączenie zamyka się po przyjęciu całej odpowiedzi przez TCP, przy
błędzie transportu albo po upływie timeoutu odpowiedzi lub bezczynności. Oba
timeouty są liczone od przygotowania odpowiedzi; postęp wysyłania zeruje tylko
czas bezczynności. Wartość zero wyłącza dany limit.

`hal_http_response_write()` rezerwuje jeden bajt na końcowe NUL i odrzuca zbyt
duże długości, w tym wartości bliskie `SIZE_MAX`, zwracając `HAL_EOVERFLOW`.
Odrzucony zapis pozostawia dotychczasową treść i jej długość bez zmian.

`hal_http_response_set_header()` kopiuje nazwę i wartość i od razu je sprawdza.
Zwraca `HAL_EINVAL` dla CR lub LF, dla nazwy ze spacją, dwukropkiem albo znakiem
spoza drukowalnego ASCII oraz dla `Content-Type`, `Content-Length`,
`Transfer-Encoding` i `Connection`, które serwer zapisuje sam. Nagłówki, które nie
mieszczą się w `HAL_HTTP_SERVER_RESPONSE_HEADER_SIZE`, dają `HAL_EOVERFLOW`; ten
bufor musi mieć co najmniej 129 bajtów. Wiersz statusu i wszystkie nagłówki mogą
zająć o bajt mniej, niż wynosi rozmiar bufora. `Content-Length` zawsze liczy się
z tyloma cyframi, ilu wymaga najdłuższa treść (czterema przy domyślnych
rozmiarach), także przy krótkiej albo pustej treści, dzięki czemu treść zapisana
później nie wydłuży nagłówków ponad limit.

- **Implementacja:** `hal/network/http/hal_http_server.c` nad serwerem HTTP z jhbase
  (`jb/http_server.h`).
- **impl/.mock:** `test_hal_http_server` korzysta z testowego backendu
  nasłuchiwacza i gniazda TCP; `test_hal_host_network` obsługuje żądanie przez
  backend hostowy na `127.0.0.1`.

---

<a id="hal_http_files---serwowanie-i-przesyłanie-plików--opt-in---hal_enable_http_files"></a>

## `hal_http_files` - udostępnianie i przesyłanie plików przez HTTP  *(opt-in - `HAL_ENABLE_HTTP_FILES`)*

Udostępnianie i przyjmowanie plików przez `hal_http_server`. Moduł korzysta z operacji plikowych dostarczonych przez aplikację, więc nie narzuca systemu plików. `HAL_ENABLE_HTTP_FILES` włącza także `HAL_ENABLE_HTTP_SERVER`, `HAL_ENABLE_TCP` i `HAL_ENABLE_WIFI`.

Adapter nie zależy od konkretnego systemu plików. Odwzorowuje adresy URL HTTP
na zamontowany katalog główny i wywołuje callbacki aplikacji lub backendu dla
operacji `stat`, `read` oraz opcjonalnie `write`. Dzięki temu ta sama warstwa
HTTP może obsługiwać zasoby w RAM-ie, LittleFS, FatFs/SD, pamięci flash oraz
implementacje testowe.

Obsługiwane operacje i mechanizmy:

- serwowanie plików `GET` / `HEAD` przez trasy prefiksowe,
- wybór typu MIME na podstawie rozszerzenia,
- generowanie słabych ETagów na podstawie ścieżki, rozmiaru i `mtime`,
- `If-None-Match` -> `304 Not Modified`,
- przesyłanie surowej treści metodą `PUT` na ścieżkę pod zamontowanym prefiksem,
- przesyłanie metodą `POST` danych `multipart/form-data` z polami `path` i `file`,
- odrzucanie prób wyjścia poza katalog za pomocą `..` lub ukośników odwrotnych.

Krótki tekst, na przykład `Uploaded`, jest pomijany, gdy nie mieści się
w buforze odpowiedzi. Status pozostaje wtedy bez zmian.

Callback `read` wypełnia w jednym wywołaniu najwyżej
`HAL_HTTP_FILES_IO_BUFFER_SIZE` bajtów, a mniej, gdy w odpowiedzi zostało mniej
miejsca, dlatego musi przestrzegać `max_len`. Gdy zgłosi więcej bajtów, klient
dostaje odpowiedź 500. `hal_http_files_clear()` zapomina zamontowane katalogi
i usuwa ich trasy z serwera.

```c
#include <hal/network/http/hal_http_files.h>

typedef struct {
  bool exists;
  bool is_dir;
  size_t size;
  uint32_t mtime;
  const char *content_type;
  const char *etag;
} hal_http_file_info_t;

typedef hal_status_t (*hal_http_file_stat_cb_t)(
    const char *path,
    hal_http_file_info_t *out_info,
    void *user);

typedef hal_status_t (*hal_http_file_read_cb_t)(
    const char *path,
    size_t offset,
    void *buffer,
    size_t max_len,
    size_t *out_len,
    void *user);

typedef hal_status_t (*hal_http_file_write_cb_t)(
    const char *path,
    size_t offset,
    const void *data,
    size_t len,
    bool final,
    void *user);

typedef enum {
  HAL_HTTP_FILE_UPLOAD_RAW = 0,
  HAL_HTTP_FILE_UPLOAD_MULTIPART
} hal_http_file_upload_t;

typedef hal_status_t (*hal_http_file_authorize_cb_t)(
    const hal_http_request_t *request,
    hal_http_file_upload_t upload,
    void *user);

typedef struct {
  const char *url_prefix;
  const char *fs_root;
  const char *index_name;
  const char *upload_path;
  bool enable_upload;
  hal_http_file_stat_cb_t stat;
  hal_http_file_read_cb_t read;
  hal_http_file_write_cb_t write;
  hal_http_file_authorize_cb_t authorize_upload;
  void *user;
} hal_http_files_config_t;

hal_status_t hal_http_files_mount(const hal_http_files_config_t *config);
void hal_http_files_clear(void);
const char *hal_http_files_content_type_for_path(const char *path);
hal_status_t hal_http_files_make_etag(const char *path,
                                      const hal_http_file_info_t *info,
                                      char *out,
                                      size_t out_size);
```

Podstawowy sposób użycia:

```c
hal_http_files_config_t cfg = {0};
cfg.url_prefix = "/files";
cfg.fs_root = "/www";
cfg.upload_path = "/upload";
cfg.enable_upload = true;
cfg.stat = my_stat;
cfg.read = my_read;
cfg.write = my_write;
cfg.authorize_upload = my_authorize_upload;

hal_http_files_mount(&cfg);
hal_http_server_start(80);

for (;;) {
  hal_http_server_poll();
}
```

Przesyłanie plików działa zgodnie z zasadą fail-closed: ustawienie
`enable_upload = true` wymaga zarówno callbacku `write`, jak i
`authorize_upload`. Callback autoryzacji jest wywoływany przed analizą danych
multipart i przed zapisem w systemie plików. Musi zwrócić `HAL_OK`; każdy inny
status powoduje odpowiedź HTTP 403. Jeśli poświadczenia są przesyłane przez
niezaufaną sieć, używaj TLS.

Przykład przesyłania danych multipart:

```http
POST /upload HTTP/1.1
Content-Type: multipart/form-data; boundary=AaB03x

--AaB03x
Content-Disposition: form-data; name="path"

logs
--AaB03x
Content-Disposition: form-data; name="file"; filename="boot.txt"
Content-Type: text/plain

hello
--AaB03x--
```

Przy powyższej konfiguracji callback obsługi pliku otrzymuje ścieżkę
`/www/logs/boot.txt`.

Część formularza kończy się na pełnym znaczniku `boundary`, więc plik może
zawierać linie zaczynające się od `--`. Nazwa pola i nazwa pliku mogą być podane
bez cudzysłowów. Formularz z uszkodzonymi nagłówkami części dostaje odpowiedź 400,
a znak NUL w katalogu albo w nazwie pliku daje 500. Usługa zapisuje pliki po
kolei, więc te sprzed uszkodzonej części są już zapisane.

Obecny `hal_http_server` przechowuje każde żądanie i każdą odpowiedź
w statycznych buforach o stałym rozmiarze. Adapter nadaje się więc do małych
plików wbudowanych, przesyłania konfiguracji i diagnostyki, ale nie do dużych
transferów strumieniowych.

Domyślne limity statyczne można nadpisać przed dołączeniem nagłówków HAL:

```c
#define HAL_HTTP_FILES_MAX_MOUNTS 2u
#define HAL_HTTP_FILES_PATH_MAX 128u
#define HAL_HTTP_FILES_ETAG_MAX 48u
#define HAL_HTTP_FILES_IO_BUFFER_SIZE 128u
```

- **Implementacja:** `hal/network/http/hal_http_files.c` nad usługą plików z jhbase
  (`jb/http_files.h`).
- **impl/.mock:** `test_hal_http_files` korzysta z testowych implementacji
  HTTP i TCP.

---

<a id="hal_websocket---serwer-websocket--opt-in---hal_enable_websocket"></a>

## `hal_websocket` - serwer WebSocket  *(opt-in - `HAL_ENABLE_WEBSOCKET`)*

Serwer WebSocket przyjmuje połączenia i wymienia wiadomości z klientami.
HAL uruchamia jedną instancję serwera z jhbase przez `hal_tcp`. Wywołuj
`hal_websocket_server_poll()` regularnie z tego samego zadania, które wysyła
wiadomości. `HAL_ENABLE_WEBSOCKET` włącza `HAL_ENABLE_TCP`, a w obecnych
konfiguracjach sieciowych także `HAL_ENABLE_WIFI`.

Po przyjęciu połączenia TCP serwer wykonuje uzgodnienie HTTP Upgrade dla jednej skonfigurowanej ścieżki. Następnie odczytuje ramki WebSocket z tego samego gniazda. Obsługiwany zakres obejmuje:

- handshake `Sec-WebSocket-Accept` zgodny z RFC 6455,
- maskowane ramki klienta i niemaskowane ramki serwera,
- wiadomości tekstowe i binarne mieszczące się w jednej ramce,
- automatyczną odpowiedź pong na ping (serwer pomija ją bez ponowienia, jeśli w buforze TCP nie ma miejsca na pierwszy bajt),
- obsługę ramki zamknięcia z callbackiem rozłączenia,
- funkcje pomocnicze do wysyłania danych do jednego klienta lub do wszystkich
  klientów (`broadcast`),
- kooperacyjna pętla obsługi `hal_websocket_server_poll()`.

Nie implementuje fragmentowanych wiadomości, permessage-deflate, TLS,
ciasteczek ani negocjacji subprotokołu. Uwierzytelnianie lub zasady sesji
należy zaimplementować w protokole aplikacji albo na stronie HTTP otwierającej
gniazdo.

```c
#include <hal/network/websocket/hal_websocket.h>

typedef jb_websocket_client_t hal_websocket_client_t;
typedef jb_websocket_message_type_t hal_websocket_message_type_t;
typedef jb_websocket_callbacks_t hal_websocket_callbacks_t;
#define HAL_WEBSOCKET_MESSAGE_TEXT JB_WEBSOCKET_MESSAGE_TEXT
#define HAL_WEBSOCKET_MESSAGE_BINARY JB_WEBSOCKET_MESSAGE_BINARY

hal_status_t hal_websocket_server_set_callbacks(
    const hal_websocket_callbacks_t *callbacks,
    void *user);
hal_status_t hal_websocket_server_start(uint16_t port, const char *path);
hal_status_t hal_websocket_server_start_ex(const hal_net_endpoint_t *local,
                                          const char *path);
void hal_websocket_server_stop(void);
bool hal_websocket_server_is_running(void);
void hal_websocket_server_poll(void);

size_t hal_websocket_client_count(void);
bool hal_websocket_client_is_connected(hal_websocket_client_t client);

hal_status_t hal_websocket_send(hal_websocket_client_t client,
                                hal_websocket_message_type_t type,
                                const void *data,
                                size_t len);
hal_status_t hal_websocket_send_text(hal_websocket_client_t client,
                                     const char *text);
hal_status_t hal_websocket_broadcast(hal_websocket_message_type_t type,
                                     const void *data,
                                     size_t len,
                                     size_t *sent_count);
hal_status_t hal_websocket_broadcast_text(const char *text,
                                          size_t *sent_count);
hal_status_t hal_websocket_close(hal_websocket_client_t client,
                                 uint16_t close_code);
```

Minimalna konfiguracja callbacków:

```c
static void ws_message(hal_websocket_client_t client,
                       hal_websocket_message_type_t type,
                       const uint8_t *data,
                       size_t len,
                       void *user) {
  (void)type;
  (void)user;
  hal_websocket_send(client, HAL_WEBSOCKET_MESSAGE_TEXT, data, len);
}

hal_websocket_callbacks_t cb = {0};
cb.on_message = ws_message;
hal_websocket_server_set_callbacks(&cb, NULL);
hal_websocket_server_start(81, "/ws");

for (;;) {
  hal_websocket_server_poll();
}
```

`hal_websocket_server_start(port, path)` nasłuchuje na wszystkich interfejsach
IPv4, a `hal_websocket_server_start_ex(&local, path)` na jednym adresie
lokalnym, na przykład `127.0.0.1`, z takimi samymi wynikami jak
`hal_http_server_start_ex()`. Serwer kopiuje adres i ścieżkę.

`hal_websocket_send()` i funkcje rozgłaszania wysyłają ramkę w całości albo
wcale. `HAL_EAGAIN` znaczy, że TCP nie miał miejsca i nie przyjął ani bajtu:
klient zostaje połączony, a tę samą wiadomość można wysłać później. Gdy TCP
przyjmie tylko część ramki, reszty nie da się już dosłać bez zepsucia
strumienia, więc serwer zamyka klienta, wywołuje `on_disconnect` z kodem 1006
i zwraca `HAL_EIO`. Tak samo kończy się błąd gniazda. Serwer korzysta z jednego
statycznego bufora nadawczego i osobnego bufora odbiorczego dla każdego klienta.

Serwer kopiuje tablicę callbacków i przekazuje im wskaźnik `user`. Zachowaj
wskazany obiekt do czasu zmiany lub wyrejestrowania callbacków. Zatrzymanie
serwera pozostawia je zarejestrowane. W callbacku możesz wysłać odpowiedź,
zamknąć połączenie lub zatrzymać serwer. Jeśli potrzebujesz treści wiadomości
po powrocie z `on_message`, skopiuj ją. Po rozłączeniu serwer może przydzielić
ten sam numer innemu klientowi.

Rozgłaszanie telemetrii:

```c
char msg[64];
size_t sent_count = 0u;
snprintf(msg, sizeof(msg), "uptime=%lu", (unsigned long)hal_millis());
hal_websocket_broadcast_text(msg, &sent_count);
```

Ustaw limity przy kompilacji HAL i użyj tych samych definicji w aplikacji.
Domyślnie serwer obsługuje dwóch klientów. Ścieżka może mieć do 127 bajtów,
a żądanie Upgrade do 510 bajtów. W buforze żądania jeden bajt służy do
wykrycia przekroczenia limitu, a drugi mieści znak końca napisu. W buforze
ramki musi się zmieścić ładunek i osiem dodatkowych bajtów.
Limit ładunku obejmuje także ramki sterujące. Na kod zamknięcia potrzeba
co najmniej dwóch bajtów. Przy limicie jednego bajtu serwer zamyka gniazdo
bez wysyłania ramki zamknięcia.

```c
#define HAL_WEBSOCKET_MAX_CLIENTS 2u
#define HAL_WEBSOCKET_REQUEST_BUFFER_SIZE 512u
#define HAL_WEBSOCKET_MAX_PAYLOAD_SIZE 256u
#define HAL_WEBSOCKET_FRAME_BUFFER_SIZE (HAL_WEBSOCKET_MAX_PAYLOAD_SIZE + 8u)
#define HAL_WEBSOCKET_PATH_MAX 128u
#define HAL_WEBSOCKET_DEFAULT_BACKLOG 2u
#define HAL_WEBSOCKET_FIRST_BYTE_TIMEOUT_MS 5000u
#define HAL_WEBSOCKET_HANDSHAKE_TIMEOUT_MS 15000u
#define HAL_WEBSOCKET_HANDSHAKE_IDLE_TIMEOUT_MS 5000u
```

Timeouty ograniczają handshake tak samo jak żądanie w `hal_http_server`.
Handshake, który serwer zastanie w całości dopiero po limicie, dostaje odpowiedź
408. Wartość zero wyłącza dany limit. Tak jak w `hal_http_server` połączenie, które
klient zakończył przed przyjęciem go przez serwer, nie zajmuje miejsca.

- `hal/network/websocket/hal_websocket.c` udostępnia serwerowi gniazdo
  nasłuchujące i bufory. HTTP i WebSocket korzystają z tych samych operacji
  TCP w `hal/network/jh_tcp_transport.c`.
- **impl/.mock:** `test_hal_websocket` korzysta z testowego backendu
  nasłuchiwacza i gniazda TCP; `test_hal_host_network` wykonuje handshake
  i rozgłoszenie przez backend hostowy na `127.0.0.1`.

---

<a id="hal_net_console---konsola-debugowania-tcp--opt-in---hal_enable_net_console"></a>

## `hal_net_console` - konsola diagnostyczna przez TCP  *(opt-in - `HAL_ENABLE_NET_CONSOLE`)*

Zdalny odczyt logów i przesyłanie poleceń przez konsolę TCP chronioną hasłem. Moduł korzysta z gniazd `hal_tcp`. `HAL_ENABLE_NET_CONSOLE` włącza `HAL_ENABLE_TCP`, a w konfiguracjach sieciowych także `HAL_ENABLE_WIFI`.

Konsola uzupełnia zwykły port diagnostyczny, a nie zastępuje go. `hal_serial`, `deb` i `derr` nadal wysyłają dane przez UART/USB; uwierzytelnieni klienci TCP otrzymują ich kopię. Aplikacja odbiera dane sieciowe przez callback wywoływany dla każdego wiersza albo przez odpytywany bufor RX. Może w ten sposób udostępnić własną powłokę poleceń lub interfejs diagnostyczny.

**Bezpieczeństwo:** API wymaga niepustego hasła, ale połączenie jest zwykłym, nieszyfrowanym TCP. Hasło nie zapewnia poufności transmisji. Używaj konsoli w zaufanej sieci albo przez bezpieczny tunel lub VPN.

```c
#include <hal/network/net_console/hal_net_console.h>

#define HAL_NET_CONSOLE_DEFAULT_PORT 2323u

typedef uint8_t hal_net_console_client_t;

typedef enum {
  HAL_NET_CONSOLE_EVENT_CONNECT = 0,
  HAL_NET_CONSOLE_EVENT_AUTHENTICATED,
  HAL_NET_CONSOLE_EVENT_DISCONNECT
} hal_net_console_event_t;

typedef void (*hal_net_console_event_cb_t)(hal_net_console_client_t client,
                                           hal_net_console_event_t event,
                                           void *user);
typedef hal_status_t (*hal_net_console_line_cb_t)(
    hal_net_console_client_t client,
    const char *line,
    void *user);

hal_status_t hal_net_console_set_callbacks(hal_net_console_event_cb_t event_cb,
                                           hal_net_console_line_cb_t line_cb,
                                           void *user);
hal_status_t hal_net_console_start(uint16_t port, const char *password);
void hal_net_console_stop(void);
bool hal_net_console_is_running(void);
void hal_net_console_poll(void);

size_t hal_net_console_client_count(void);
size_t hal_net_console_authenticated_count(void);
bool hal_net_console_client_is_authenticated(hal_net_console_client_t client);

hal_status_t hal_net_console_write(const void *data, size_t len);
hal_status_t hal_net_console_write_text(const char *text);
hal_status_t hal_net_console_write_to(hal_net_console_client_t client,
                                      const void *data,
                                      size_t len);
hal_status_t hal_net_console_write_text_to(hal_net_console_client_t client,
                                           const char *text);

int hal_net_console_available(void);
int hal_net_console_read(void *buffer, size_t max_len);
void hal_net_console_close(hal_net_console_client_t client);
```

Minimalny callback poleceń:

```c
static hal_status_t console_line(hal_net_console_client_t client,
                                 const char *line,
                                 void *user) {
  (void)user;
  if (strcmp(line, "status") == 0) {
    return hal_net_console_write_text_to(client, "ok\r\n");
  }
  return hal_net_console_write_text_to(client, "unknown\r\n");
}

hal_net_console_set_callbacks(NULL, console_line, NULL);
hal_net_console_start(HAL_NET_CONSOLE_DEFAULT_PORT, "change-me");

for (;;) {
  hal_net_console_poll();
}
```

Domyślne limity statyczne można nadpisać przed dołączeniem nagłówków HAL:

```c
#define HAL_NET_CONSOLE_MAX_CLIENTS 2u
#define HAL_NET_CONSOLE_RX_BUFFER_SIZE 256u
#define HAL_NET_CONSOLE_TX_BUFFER_SIZE 1024u
#define HAL_NET_CONSOLE_LINE_BUFFER_SIZE 128u
#define HAL_NET_CONSOLE_PASSWORD_MAX 64u
#define HAL_NET_CONSOLE_DEFAULT_BACKLOG 2u
#define HAL_NET_CONSOLE_AUTH_FIRST_BYTE_TIMEOUT_MS 5000u
#define HAL_NET_CONSOLE_AUTH_TIMEOUT_MS 15000u
#define HAL_NET_CONSOLE_AUTH_IDLE_TIMEOUT_MS 5000u
```

Timeouty ograniczają logowanie. Konsola zamyka klienta, który nie podał całego
hasła na czas, nawet jeśli jego reszta czeka już na odczyt. Wartość zero wyłącza
dany limit. Połączenie, które klient zakończył przed przyjęciem go przez konsolę,
nie zajmuje miejsca.

- **Wspólna implementacja modułu:** `hal/network/net_console/hal_net_console.cpp`.
- **impl/.mock:** `test_hal_net_console` korzysta z testowego backendu
  nasłuchiwacza i gniazda TCP.

---

<a id="hal_net_commands---warstwa-komend-httpwebsocket--opt-in---hal_enable_net_commands"></a>

## `hal_net_commands` - polecenia przez HTTP i WebSocket  *(opt-in - `HAL_ENABLE_NET_COMMANDS`)*

Udostępnianie poleceń aplikacji przez HTTP i WebSocket, w postaci tekstowej lub JSON. Moduł odczytuje żądanie, przekazuje polecenie do współdzielonego domyślnego [`hal_command_router`](23_commands.md) i zapisuje odpowiedź w buforze o ograniczonym rozmiarze. `HAL_ENABLE_NET_COMMANDS` włącza również `HAL_ENABLE_COMMAND_ROUTER`, `HAL_ENABLE_HTTP_SERVER`, `HAL_ENABLE_WEBSOCKET`, `HAL_ENABLE_CJSON`, `HAL_ENABLE_TCP` i `HAL_ENABLE_WIFI`.

Żądania mogą być zwykłym tekstem:

```text
status
echo hello
```

lub JSON-em parsowanym przez cJSON:

```json
{"cmd":"status","args":{"verbose":true}}
```

Pola `cmd` i `command` mogą zawierać nazwę polecenia. Pola `args` i `params`
są przekazywane handlerom jako `json_args`, a argumenty tekstowe są dostępne
również przez `args_text`.

Handler ogólnego przeznaczenia `hal_command_handler_t` otrzymuje argumenty tekstowe jako
ciąg bajtów po nazwie polecenia, bez założeń o ich zawartości (binary-safe).
Dla JSON otrzymuje zwartą serializację wyłącznie wartości `args` lub
`params`; brak wartości oznacza pusty widok argumentów. Żądania sieciowe
używają zerowych identyfikatorów żądania, peera i sesji. Obecnie nie ustawiają
też żadnych flag bezpieczeństwa poleceń.

```c
#include <hal/network/net_commands/hal_net_commands.h>

typedef enum {
  HAL_NET_COMMANDS_FORMAT_TEXT = 0,
  HAL_NET_COMMANDS_FORMAT_JSON,
  HAL_NET_COMMANDS_FORMAT_AUTO
} hal_net_commands_format_t;

typedef hal_command_source_t hal_net_commands_source_t;

#define HAL_NET_COMMANDS_SOURCE_DIRECT HAL_COMMAND_SOURCE_DIRECT
#define HAL_NET_COMMANDS_SOURCE_HTTP HAL_COMMAND_SOURCE_HTTP
#define HAL_NET_COMMANDS_SOURCE_WEBSOCKET HAL_COMMAND_SOURCE_WEBSOCKET

typedef struct {
  hal_net_commands_source_t source;
  const char *command;
  const char *args_text;
  const cJSON *json_root;
  const cJSON *json_args;
  const hal_http_request_t *http_request;
  hal_websocket_client_t websocket_client;
} hal_net_command_request_t;

typedef hal_command_response_t hal_net_command_response_t;

typedef hal_status_t (*hal_net_command_handler_t)(
    const hal_net_command_request_t *request,
    hal_net_command_response_t *response,
    void *user);

hal_status_t hal_net_commands_register(const char *name,
                                       hal_net_command_handler_t handler,
                                       void *user);
hal_status_t hal_net_commands_unregister(const char *name);
hal_status_t hal_net_commands_clear(void);
size_t hal_net_commands_count(void);

hal_status_t hal_net_commands_execute_text(
    const char *text,
    hal_net_command_response_t *response);
hal_status_t hal_net_commands_execute_json(
    const char *json,
    size_t len,
    hal_net_command_response_t *response);
hal_status_t hal_net_commands_execute(
    const void *data,
    size_t len,
    hal_net_commands_format_t format,
    hal_net_command_response_t *response);

hal_status_t hal_net_commands_register_http_route(
    const char *path,
    hal_net_commands_format_t format);
hal_status_t hal_net_commands_handle_http_request(
    const hal_http_request_t *request,
    hal_http_response_t *response,
    hal_net_commands_format_t format);
hal_status_t hal_net_commands_handle_websocket_message(
    hal_websocket_client_t client,
    hal_websocket_message_type_t type,
    const uint8_t *data,
    size_t len,
    hal_net_commands_format_t format);
```

Funkcje rejestracji zachowujące zgodność zapisują handlery w domyślnym
routerze, ale ograniczają je do źródeł bezpośrednich, HTTP i WebSocket. Ich
widok żądania zawiera bowiem pola dostępne wyłącznie po analizie danych
sieciowych. Jeśli jeden handler bezpiecznie obsługujący dane binarne ma również
obsługiwać LoRa lub inny adapter, zarejestruj `hal_command_definition_t`
bezpośrednio w domyślnym routerze. Ścieżki sieciowe nie ustawiają obecnie flag
bezpieczeństwa poleceń, dlatego polityki routera wymagające takich flag
odrzucają te żądania. `hal_net_commands_count()`, wyrejestrowywanie
i czyszczenie korzystają z tego samego, współdzielonego zestawu
handlerów. Gdy żaden handler nie jest aktywny, `hal_net_commands_clear()`
usuwa również rejestracje ogólne i zwraca `hal_status_t`. Jeśli w domyślnym
routerze trwa obsługa polecenia, funkcja zwraca `HAL_EBUSY` i nie zmienia
zestawu handlerów.

Pomocnicy odpowiedzi dopisują do bufora odpowiedzi o stałym rozmiarze i
używają `hal_status_t`:

```c
void hal_net_command_response_reset(hal_net_command_response_t *response);
hal_status_t hal_net_command_response_set_status(
    hal_net_command_response_t *response,
    hal_status_t status,
    const char *message);
hal_status_t hal_net_command_response_set_content_type(
    hal_net_command_response_t *response,
    const char *content_type);
hal_status_t hal_net_command_response_write(
    hal_net_command_response_t *response,
    const void *data,
    size_t len);
hal_status_t hal_net_command_response_write_str(
    hal_net_command_response_t *response,
    const char *text);
hal_status_t hal_net_command_response_write_json(
    hal_net_command_response_t *response,
    const cJSON *json);

const char *hal_net_commands_format_to_string(
    hal_net_commands_format_t format);
```

Wspólna struktura odpowiedzi zachowuje ustaloną kolejność pól sieciowych,
a na końcu dodaje `encoding`. Napisy wskazywane przez `message` i
`content_type` nie są kopiowane. Handler musi więc zapewnić ich ważność do
chwili sformatowania i wysłania odpowiedzi.

Podstawowy sposób użycia:

```c
static hal_status_t status_command(const hal_net_command_request_t *request,
                                   hal_net_command_response_t *response,
                                   void *user) {
  (void)request;
  (void)user;
  cJSON *root = cJSON_CreateObject();
  if (!root) {
    return HAL_ENOMEM;
  }
  cJSON_AddStringToObject(root, "status", "ok");
  hal_status_t status = hal_net_command_response_write_json(response, root);
  cJSON_Delete(root);
  return status;
}

hal_net_commands_register("status", status_command, NULL);
hal_net_commands_register_http_route(HAL_NET_COMMANDS_DEFAULT_HTTP_PATH,
                                     HAL_NET_COMMANDS_FORMAT_AUTO);
```

Dla WebSocket wywołaj funkcję pomocniczą ze zwykłej funkcji zwrotnej odbierającej wiadomości:

```c
static void ws_message(hal_websocket_client_t client,
                       hal_websocket_message_type_t type,
                       const uint8_t *data,
                       size_t len,
                       void *user) {
  (void)user;
  hal_net_commands_handle_websocket_message(
      client, type, data, len, HAL_NET_COMMANDS_FORMAT_AUTO);
}
```

Jeśli handler nie zapisze treści, kod obsługi tworzy małą odpowiedź domyślną
w formacie żądania. Nieznane polecenia zwracają `HAL_ENOENT`; błędy
parsowania JSON zwracają `HAL_EPROTO`. Integracja HTTP mapuje typowe błędy
HAL na kody statusu HTTP (`400`, `403`, `404`, `413`, `500`) i nadal zwraca
`HAL_OK` do serwera HTTP, gdy tylko odpowiedź została zapisana.

Domyślne limity statyczne można nadpisać przed dołączeniem nagłówków HAL:

```c
#define HAL_COMMAND_ROUTER_MAX_COMMANDS 8u
#define HAL_COMMAND_ROUTER_NAME_MAX 32u
#define HAL_NET_COMMANDS_TEXT_BUFFER_SIZE 256u
#define HAL_COMMAND_RESPONSE_BUFFER_SIZE 512u
```

Poprzednie nazwy `HAL_NET_COMMANDS_MAX_COMMANDS`, `HAL_NET_COMMANDS_NAME_MAX`
i `HAL_NET_COMMANDS_RESPONSE_BUFFER_SIZE` pozostają aliasami wspólnych limitów
routera. Jeśli zdefiniowano obie formy, ich wartości muszą być takie same.

- **Wspólna implementacja modułu:** `hal/network/net_commands/hal_net_commands.cpp`.
- **impl/.mock:** `test_hal_net_commands` korzysta z testowych backendów TCP,
  HTTP i WebSocket.

---


<a id="hal_ota---aktualizacja-firmwareu-z-opcjonalnym-auth2--opt-in---hal_enable_ota"></a>

## `hal_ota` - aktualizacja oprogramowania przez sieć  *(opt-in - `HAL_ENABLE_OTA`)*

Odbiór aktualizacji oprogramowania przez UDP/TCP HAL, z opcjonalnym uwierzytelnianiem AUTH2. Implementacje RP i ESP32-S3 współdzielą wykrywanie urządzeń, przesyłanie danych, callbacki i publiczny opis stanu rozruchu. AUTH2 korzysta z HMAC-SHA256 i klucza wyprowadzonego z hasła. Format obrazu i sposób aktywacji nowej wersji zależą od platformy. API synchronizuje wywołania z wielu zadań.

```c
#include <hal/network/ota/hal_ota.h>

typedef enum {
  HAL_OTA_COMMAND_SKETCH = 0,
  HAL_OTA_COMMAND_FILESYSTEM = 1,
  HAL_OTA_COMMAND_UNKNOWN = 255
} hal_ota_command_t;

typedef enum {
  HAL_OTA_ERROR_AUTH = 1,
  HAL_OTA_ERROR_BEGIN = 2,
  HAL_OTA_ERROR_CONNECT = 3,
  HAL_OTA_ERROR_RECEIVE = 4,
  HAL_OTA_ERROR_END = 5,
  HAL_OTA_ERROR_UNKNOWN = 255
} hal_ota_error_t;

typedef void (*hal_ota_on_start_callback_t)(hal_ota_command_t command, void *user);
typedef void (*hal_ota_on_end_callback_t)(void *user);
typedef void (*hal_ota_on_progress_callback_t)(uint32_t progress, uint32_t total, void *user);
typedef void (*hal_ota_on_error_callback_t)(hal_ota_error_t error, void *user);

bool hal_ota_set_port(uint16_t port);
bool hal_ota_set_hostname(const char *hostname);
bool hal_ota_set_password(const char *password);

bool hal_ota_on_start(hal_ota_on_start_callback_t callback, void *user);
bool hal_ota_on_end(hal_ota_on_end_callback_t callback, void *user);
bool hal_ota_on_progress(hal_ota_on_progress_callback_t callback, void *user);
bool hal_ota_on_error(hal_ota_on_error_callback_t callback, void *user);

bool hal_ota_begin(void);
void hal_ota_handle(void);
bool hal_ota_is_started(void);

hal_status_t hal_ota_confirm_boot_ex(void);
hal_status_t hal_ota_get_boot_info_ex(hal_ota_boot_info_t *out_info);
```

**Uwagi dotyczące zachowania:**
- Moduł jest dostępny wyłącznie, gdy zdefiniowano `HAL_ENABLE_OTA`.
- Włącza również `WIFI`, `UDP`, `TCP`, `CRYPTO` i `CRC`.
- `hal_ota_begin()` inicjalizuje usługę OTA i rejestruje wewnętrzne mechanizmy
  obsługi zdarzeń.
- `hal_ota_handle()` odpytuje transport OTA i przekazuje zakolejkowane
  zdarzenia do callbacków użytkownika.
- Callback można zastąpić albo wyrejestrować, przekazując `NULL`.
- Ponowne wywołanie `hal_ota_begin()` przed pierwszym wywołaniem obsługi czyści
  zdarzenia zakolejkowane przez implementację testową lub sterownik.
- Gdy skonfigurowano niepuste hasło, AUTH2 wiąże polecenie, port połączenia
  zwrotnego, rozmiar obrazu, jego MD5 oraz niezależne wartości nonce
  urządzenia i klienta. Uwierzytelnienie jest przyjmowane wyłącznie z adresu IP
  i portu źródłowego, z których nadeszło zaproszenie UDP. Połączenie zwrotne TCP
  musi pochodzić z tego samego adresu IP. Starsze wiadomości AUTH/200 są
  odrzucane, a niepuste hasło hosta nie może zaakceptować bezpośredniego `OK`.
- AUTH2 wymaga ściśle określonego formatu pól ASCII oraz liczb dziesiętnych
  zapisanych w najkrótszej postaci. Odrzuca niejednoznaczne białe znaki,
  osadzone znaki NUL, dodatkowe pola lub linie, nieprawidłowo zapisane długości
  oraz alternatywne postacie liczb z zerami wiodącymi. Wartości nonce
  urządzenia i klienta pochodzą
  odpowiednio z bezpiecznego generatora losowego platformy docelowej oraz
  z CSPRNG systemu operacyjnego hosta.
- Pominięcie `hal_ota_set_password()` lub przekazanie pustego łańcucha
  pomija AUTH2. Ten tryb jest nieuwierzytelniony i nadaje się wyłącznie do
  izolowanych sieci deweloperskich.
- Natywne obrazy RP zawierają identyfikator platformy docelowej, offset
  programu, generację,
  wersję, SHA-256 ładunku, HMAC-SHA256 oraz CRC nagłówka. Klucz HMAC jest
  wyprowadzany z tego samego hasła aplikacji, które jest używane przez
  uwierzytelnianie transportu.
- Wbudowana pamięć flash RP jest podzielona na niezmienny region rozruchowy
  o rozmiarze 16 KiB, równe sloty `program` i `staging`, dziennik faz
  (`phase journal`), sektor roboczy (`scratch`), dwa nadmiarowe sektory stanu
  oraz istniejący obszar końcowy LittleFS/EEPROM.
- Kod aktualizujący przy rozruchu RP zamienia miejscami `program` i `staging`,
  sektor po sektorze. Monotoniczny dziennik faz pozwala wznowić działanie po
  utracie zasilania. Skrót obszaru `staging` jest sprawdzany tylko przed
  rozpoczęciem zamiany; zamiana przerwana błędem po zmianie slotu `program`
  jest ponawiana przy następnym rozruchu, zamiast uruchamiać obraz złożony
  z dwóch wersji. Niepotwierdzona wersja próbna jest wycofywana po
  `HAL_RP_OTA_MAX_BOOT_ATTEMPTS` rozruchach.
- RP przyjmuje nowy obraz tylko w stanie stabilnym. W trakcie próby obszar
  `staging` przechowuje kopię do wycofania, więc najpierw potwierdź wersję
  próbną; w pozostałych stanach przesyłanie kończy się odpowiedzią
  `ERR: Update Begin`.
- ESP32-S3 przyjmuje surowy plik BIN aplikacji ESP, sprawdza MD5 transferu
  oraz poprawność obrazu przez ESP-IDF, po czym zapisuje nieaktywną partycję
  aplikacji OTA za pomocą `esp_ota_*`, wybiera ją do rozruchu i restartuje
  urządzenie. Wygenerowane ustawienia domyślne wybierają `two-ota-large`
  z włączonym rollbackiem aplikacji ESP-IDF. Status rozruchu odwzorowuje
  bieżącą partycję, partycję rozruchową i stany obrazu ESP OTA na publiczne
  tryby: stabilny, oczekujący, próbny, rollback oraz odzyskiwanie.
- Wywołuj `hal_ota_confirm_boot_ex()` dopiero po przejściu testów
  samokontrolnych aplikacji. Na ESP32-S3 wywołuje to
  `esp_ota_mark_app_valid_cancel_rollback()`. Wywołanie tej funkcji w stanie
  stabilnym jest nieszkodliwe.

- **impl/rp2040:** implementacja obszaru `staging` i kodu aktualizującego przy
  rozruchu dla RP2040 i RP2350.
- **impl/esp32:** natywne partycje OTA ESP-IDF i surowe obrazy aplikacji. Hasło
  AUTH2 jest opcjonalne na poziomie API urządzenia; wdrożone systemy muszą
  skonfigurować niepusty sekret oraz zastosować zasady bezpiecznego rozruchu
  i szyfrowania pamięci flash ESP-IDF odpowiednie do swojego modelu zagrożeń.
- **impl/.mock:** deterministyczna implementacja testowa z możliwością
  wstrzykiwania zdarzeń.

**Współbieżność:** Backendy rodziny RP i ESP32-S3 umożliwiają
bezpieczne korzystanie z publicznego API z wielu wątków i rdzeni. Jeden
`hal_mutex_t` serializuje wszystkie wywołania warstwy wspólnej, a callbacki
są wywoływane poza tą blokadą. Muteks jest przydzielany przy pierwszym użyciu,
a błąd przydziału jest obsługiwany zgodnie z zasadą fail-closed:
funkcje zwracające `bool` zwracają `false`, funkcje statusowe zwracają
`HAL_ENOMEM`, a funkcja obsługi kończy działanie bez zmieniania stanu.

**Pomocnicy mock:**
```c
void        hal_mock_ota_reset(void);
void        hal_mock_ota_set_begin_result(bool result);
void        hal_mock_ota_inject_start(hal_ota_command_t command);
void        hal_mock_ota_inject_end(void);
void        hal_mock_ota_inject_progress(uint32_t progress, uint32_t total);
void        hal_mock_ota_inject_error(hal_ota_error_t error);
uint16_t    hal_mock_ota_get_port(void);
const char *hal_mock_ota_get_hostname(void);
const char *hal_mock_ota_get_password(void);
uint32_t    hal_mock_ota_get_handle_count(void);
```

Wymagania właściwe dla danej platformy, dotyczące projektu, firmware'u,
VS Code, zapory sieciowej, potwierdzania aktualizacji, rollbacku, odzyskiwania
i bezpieczeństwa, opisano w [procedurze natywnej aktualizacji OTA](../../pl/OTAWorkflow.md).
Przykładowa aplikacja RP jest dostępna w
[`examples/25_ota`](../../../examples/25_ota/).

---

<a id="hal_udp---datagramy-udp--opt-in---hal_enable_udp"></a>

## `hal_udp` - wysyłanie i odbiór datagramów  *(opt-in - `HAL_ENABLE_UDP`)*

Wysyłanie i odbiór datagramów przez niezależne gniazda UDP, identyfikowane uchwytami. Dotychczasowe API `hal_udp_*` dla jednego gniazda nadal działa i korzysta z domyślnego uchwytu.

```c
#include <hal/network/hal_udp.h>

#define HAL_UDP_IP_STR_LEN 16u

typedef struct hal_udp_socket_impl_t *hal_udp_socket_t;

hal_udp_socket_t hal_udp_socket_open(void);
bool hal_udp_socket_bind(hal_udp_socket_t socket,
                         const hal_net_endpoint_t *local);
int  hal_udp_socket_sendto(hal_udp_socket_t socket,
                           const void *data,
                           size_t len,
                           const hal_net_endpoint_t *remote);
int  hal_udp_socket_recvfrom(hal_udp_socket_t socket,
                             void *buffer,
                             size_t max_len,
                             hal_net_endpoint_t *remote,
                             uint32_t timeout_ms);
bool hal_udp_socket_can_recv(hal_udp_socket_t socket);
bool hal_udp_socket_can_send(hal_udp_socket_t socket);
void hal_udp_socket_close(hal_udp_socket_t socket);

bool hal_udp_begin(uint16_t local_port);
void hal_udp_stop(void);

int  hal_udp_parse_packet(void);
int  hal_udp_read(uint8_t *buffer, uint16_t max_len);

bool     hal_udp_remote_ip(char *out, size_t out_size);
uint16_t hal_udp_remote_port(void);

bool     hal_udp_begin_packet(const char *host_or_ip, uint16_t remote_port);
bool     hal_udp_begin_packet_remote(void);
uint16_t hal_udp_write(const uint8_t *data, uint16_t len);
uint16_t hal_udp_write_str(const char *text);
bool     hal_udp_end_packet(void);
```

**Uwagi dotyczące zachowania:**
- Moduł jest dostępny wyłącznie, gdy zdefiniowano `HAL_ENABLE_UDP`.
- `hal_udp_socket_open()` alokuje gniazdo z puli mieszczącej
  `HAL_UDP_SOCKET_MAX_INSTANCES` instancji; zamykaj nieużywane gniazda przez
  `hal_udp_socket_close()`.
- `hal_udp_socket_bind(...)` wiąże lokalny punkt końcowy IPv4. W backendzie
  hostowym port zero pozwala systemowi przydzielić port tymczasowy. Backend
  embedded wymaga stałego portu. `hal_udp_socket_bind_ex()` zwraca `HAL_EPERM`,
  gdy system odmawia dostępu do wskazanego portu.
- `hal_udp_socket_sendto(...)` wysyła jeden datagram do punktu końcowego
  IPv4 i zwraca liczbę zaakceptowanych bajtów lub `<0` w przypadku błędu.
- `hal_udp_socket_recvfrom(...)` odbiera datagram z gniazda związanego
  z lokalnym punktem końcowym.
  `timeout_ms == 0` oznacza natychmiastową próbę odbioru, a
  `HAL_NET_TIMEOUT_FOREVER` wybiera oczekiwanie blokujące. Przy każdym innym
  czasie datagram znaleziony po jego upływie zostaje dla następnego wywołania.
- `hal_udp_socket_can_recv(...)` i `hal_udp_socket_can_send(...)` sprawdzają
  gotowość bez pobierania danych. Są przeznaczone między innymi dla warstw
  zgodności takich jak BSD `select()`.
- `hal_udp_begin(...)` otwiera i wiąże domyślne gniazdo UDP starszego API.
- `hal_udp_parse_packet()` zwraca rozmiar pakietu, `0` gdy żaden pakiet nie
  jest dostępny.
- `hal_udp_remote_ip(...)` i `hal_udp_remote_port()` zwracają punkt końcowy
  nadawcy zapamiętany podczas ostatniego udanego `hal_udp_parse_packet()`.
- `hal_udp_begin_packet_remote()` wysyła datagram odpowiedzi do tego
  zapamiętanego nadawcy.
- `hal_udp_write(...)` / `hal_udp_write_str(...)` dopisują bajty ładunku do
  datagramu otwartego przez `hal_udp_begin_packet*()`.
- `hal_udp_stop()` usuwa zapamiętany zdalny punkt końcowy oraz aktywny kontekst
  wysyłania pakietu.
- Gdy `hal_wireguard` jest aktywny, datagramy do celów objętych
  trasą/AllowedIPs WireGuard są przenoszone przez zaszyfrowany tunel.

- **impl/rp2040:** opracowany w JaszczurHAL silnik UDP korzystający z surowego
  API lwIP i statycznej puli gniazd.
- **impl/esp32:** ograniczona pula uchwytów HAL nad natywnymi gniazdami UDP
  lwIP z ESP-IDF oraz obsługa gotowości i timeoutów przez `select()`.
- **impl/.mock:** deterministyczna implementacja testowa obsługująca wiele
  gniazd, wstrzykiwane pakiety przychodzące oraz rejestrowanie metadanych
  i zawartości pakietów wychodzących.
- **backend hostowy:** pula gniazd wspólna z backendem ESP32, działająca nad
  gniazdami UDP systemu operacyjnego (`poll()` w POSIX albo `select()` w
  Winsock). Starsze API jednego gniazda nie jest dostępne. Datagram dłuższy
  niż bufor zostaje obcięty do rozmiaru bufora i usunięty z kolejki, tak samo
  w Linuksie i Windows.

**Współbieżność:** Backendy rodziny RP i ESP32-S3 pozwalają
bezpiecznie korzystać z publicznego API z wielu wątków i rdzeni. Muteksy
poszczególnych backendów chronią ich statyczne pule UDP oraz operacje stosu.
Backend hostowy korzysta z tych samych muteksów fasady i puli gniazd.

**Pomocnicy mock:**
```c
void        hal_mock_udp_reset(void);
void        hal_mock_udp_inject_packet(const char *remote_ip,
                                       uint16_t remote_port,
                                       const uint8_t *payload,
                                       uint16_t len);
void        hal_mock_udp_inject_packet_to(hal_udp_socket_t socket,
                                          const char *remote_ip,
                                          uint16_t remote_port,
                                          const uint8_t *payload,
                                          uint16_t len);
void        hal_mock_udp_set_end_packet_result(bool result);
void        hal_mock_udp_set_end_packet_result_for(hal_udp_socket_t socket,
                                                   bool result);
uint16_t    hal_mock_udp_get_local_port(void);
uint16_t    hal_mock_udp_get_local_port_for(hal_udp_socket_t socket);
const char *hal_mock_udp_get_last_begin_packet_host(void);
uint16_t    hal_mock_udp_get_last_begin_packet_port(void);
const uint8_t *hal_mock_udp_get_last_tx_payload(void);
const uint8_t *hal_mock_udp_get_last_tx_payload_for(hal_udp_socket_t socket);
uint16_t    hal_mock_udp_get_last_tx_len(void);
uint16_t    hal_mock_udp_get_last_tx_len_for(hal_udp_socket_t socket);
bool        hal_mock_udp_get_last_tx_remote_for(hal_udp_socket_t socket,
                                                hal_net_endpoint_t *out);
bool        hal_mock_udp_was_end_packet_called(void);
```

---

<a id="hal_tcp---gniazda-i-nasłuchiwacze-tcp--opt-in---hal_enable_tcp"></a>

## `hal_tcp` - połączenia klienckie i serwerowe  *(opt-in - `HAL_ENABLE_TCP`)*

Nawiązywanie połączeń TCP, przesyłanie danych i przyjmowanie połączeń przychodzących. API rozróżnia uchwyty połączonych gniazd i gniazd nasłuchujących; zaakceptowane połączenia mają własne uchwyty.

```c
#include <hal/network/hal_tcp.h>

typedef struct hal_tcp_socket_impl_t *hal_tcp_socket_t;
typedef struct hal_tcp_listener_impl_t *hal_tcp_listener_t;

hal_tcp_socket_t hal_tcp_socket_open(void);
bool hal_tcp_socket_connect(hal_tcp_socket_t socket,
                            const hal_net_endpoint_t *remote,
                            uint32_t timeout_ms);
int  hal_tcp_socket_send(hal_tcp_socket_t socket,
                         const void *data,
                         size_t len);
int  hal_tcp_socket_recv(hal_tcp_socket_t socket,
                         void *buffer,
                         size_t max_len,
                         uint32_t timeout_ms);
bool hal_tcp_socket_can_recv(hal_tcp_socket_t socket);
bool hal_tcp_socket_can_send(hal_tcp_socket_t socket);
bool hal_tcp_socket_is_connected(hal_tcp_socket_t socket);
void hal_tcp_socket_shutdown(hal_tcp_socket_t socket);
void hal_tcp_socket_close(hal_tcp_socket_t socket);

hal_tcp_listener_t hal_tcp_listener_open(void);
bool hal_tcp_listener_bind(hal_tcp_listener_t listener,
                           const hal_net_endpoint_t *local);
bool hal_tcp_listener_listen(hal_tcp_listener_t listener, uint8_t backlog);
hal_tcp_socket_t hal_tcp_listener_accept(hal_tcp_listener_t listener,
                                         hal_net_endpoint_t *remote,
                                         uint32_t timeout_ms);
bool hal_tcp_listener_can_accept(hal_tcp_listener_t listener);
void hal_tcp_listener_close(hal_tcp_listener_t listener);
```

**Uwagi dotyczące zachowania:**
- Moduł jest dostępny wyłącznie, gdy zdefiniowano `HAL_ENABLE_TCP`.
- `hal_tcp_socket_open()` alokuje gniazdo klienckie z puli mieszczącej
  `HAL_TCP_SOCKET_MAX_INSTANCES` instancji; zamykaj nieużywane gniazda przez
  `hal_tcp_socket_close()`.
- `hal_tcp_socket_connect(...)` łączy się z punktem końcowym IPv4. Rodzina
  adresów musi być `HAL_NET_AF_INET`, a port musi być niezerowy. Timeout
  obejmuje całe wywołanie, więc połączenie zestawione po nim też daje
  `HAL_ETIMEOUT`.
- Aby połączyć się z innym punktem końcowym, zamknij gniazdo i otwórz nowe. Na
  PC i na ESP32 takie wywołanie w trakcie próby, na połączonym gnieździe albo
  gdy inne wywołanie czeka jeszcze na wynik zwraca `HAL_ESTATE` i niczego nie
  zmienia. Timeout kończy tam tylko czekanie: ponów wywołanie z tym samym
  punktem końcowym, aby kontynuować próbę albo skorzystać z połączenia
  zestawionego w międzyczasie. Po `hal_tcp_socket_shutdown()` wywołanie zestawia
  nowe połączenie. Robi to także wtedy, gdy druga strona zakończyła stare, a jego
  ostatnie bajty zostały już odczytane.
- RP2040, RP2350 i STM32G474 kończą próbę po timeoucie, a przy każdym wywołaniu
  porzucają poprzednią próbę lub połączenie. Połączenie, które czeka jeszcze na
  porzuconą próbę, oraz odbiór, który czeka na dane porzuconego połączenia,
  zwracają `HAL_ECANCELED`, także gdy nowa próba się nie powiedzie.
- `timeout_ms == 0` oznacza natychmiastową, nieblokującą próbę odbioru.
  `HAL_NET_TIMEOUT_FOREVER` wybiera odbiór blokujący bez ustalonego limitu czasu.
  Przy każdym innym czasie odbiór i przyjmowanie klienta po jego upływie niczego
  nie zabierają: bajty i klienci, których wywołanie znajdzie za późno, na przykład
  gdy działało zadanie o wyższym priorytecie, zostają dla następnego.
- `hal_tcp_socket_send(...)` zwraca liczbę zaakceptowanych bajtów lub `<0`
  w przypadku błędu. Druga strona, która zakończyła tylko swoją stronę
  połączenia, nadal dostaje bajty.
- `hal_tcp_socket_send_ex(...)` pozwala odróżnić chwilowo pełny bufor nadawczy
  (`HAL_EAGAIN`) od błędów połączenia. Zapisy mogą być częściowe; wznawiaj je
  po `out_sent` zaakceptowanych bajtach. Wspólny backend lwIP zwraca też
  `HAL_EAGAIN`, gdy `tcp_write()` chwilowo nie ma pamięci na kolejkę.
- `hal_tcp_socket_recv(...)` zwraca liczbę odczytanych bajtów, `0` po upływie
  timeoutu, przy braku danych lub po zamknięciu połączenia przez peera, albo
  wartość `<0` dla nieprawidłowego uchwytu lub argumentu. Po utracie połączenia
  oddaje najpierw bajty, które dotarły przed nią, a potem zwraca błąd, także
  wtedy, gdy utratę wykryło wcześniej wysyłanie.
- `hal_tcp_socket_is_connected(...)` zwraca `false`, gdy peer zamknął swoją
  stronę połączenia, a wszystkie odebrane bajty zostały już odczytane. Bajty,
  które dotarły przed zamknięciem, nadal można odczytać. Po wyniku `0`
  z `hal_tcp_socket_recv(...)` ta funkcja pozwala więc na każdym backendzie
  odróżnić koniec strumienia od połączenia, na którym chwilowo nic się nie dzieje.
- `hal_tcp_socket_can_recv(...)` i `hal_tcp_socket_can_send(...)` sprawdzają
  gotowość bez pobierania danych. Są przeznaczone między innymi dla warstw
  zgodności takich jak BSD `select()`.
- `hal_tcp_socket_shutdown(...)` zatrzymuje we/wy, ale pozostawia uchwyt
  zaalokowany. Kończy też trwającą próbę połączenia; wywołanie, które na nią
  czeka, zwraca `HAL_ECANCELED`, a odbiór, który czeka na dane, zwraca `HAL_OK`
  bez bajtów.
- `hal_tcp_socket_close(...)` zatrzymuje klienta backendu i zwraca uchwyt do
  puli statycznej. Nieodczytane dane powodują, że system resetuje połączenie,
  a druga strona może wtedy stracić koniec tego, co do niej wysłano. PC i ESP32
  odczytują najpierw do 8 KiB takich danych.
- `hal_tcp_listener_open()` alokuje nasłuchiwacz z puli mieszczącej
  `HAL_TCP_LISTENER_MAX_INSTANCES` instancji; zamykaj nieużywane nasłuchiwacze przez
  `hal_tcp_listener_close()`.
- `hal_tcp_listener_bind(...)` wiąże lokalny punkt końcowy IPv4
  (`HAL_NET_AF_INET`) z niezerowym portem. Niektóre natywne backendy przyjmują
  też punkty końcowe IPv6, ale to zachowanie pozostaje poza zakresem wsparcia JaszczurHAL.
- `hal_tcp_listener_listen(...)` rozpoczyna przyjmowanie klientów i wymaga
  niezerowego parametru `backlog`. Przenośna implementacja testowa ogranicza
  liczbę oczekujących klientów do `HAL_TCP_LISTENER_BACKLOG_MAX`; rzeczywiste
  backendy mogą stosować własne limity platformy.
- `hal_tcp_listener_accept(...)` zwraca połączony `hal_tcp_socket_t` ze
  zwykłej puli gniazd TCP. `timeout_ms == 0` odpytuje natychmiast, a
  `HAL_NET_TIMEOUT_FOREVER` żąda blokującego oczekiwania. Klient mógł zakończyć
  połączenie, gdy czekało ono w kolejce; sprawdza to
  `hal_tcp_socket_is_connected(...)`.
- `hal_tcp_listener_can_accept(...)` sprawdza, czy oczekuje klient, ale nie
  pobiera jeszcze zaakceptowanego gniazda.
- `hal_tcp_listener_close(...)` zatrzymuje wyłącznie nasłuchiwacz. Już
  zaakceptowane gniazda klientów pozostają niezależne i muszą być zamknięte
  osobno.
- Gdy `hal_wireguard` jest aktywny, połączenia do celów objętych
  trasą/AllowedIPs WireGuard są przenoszone przez zaszyfrowany tunel.

- **impl/rp2040:** opracowany w JaszczurHAL silnik TCP korzystający z surowego
  API lwIP oraz statycznych pul gniazd i nasłuchiwaczy.
- **impl/esp32:** ograniczona pula uchwytów HAL nad gniazdami z jhbase
  (`jb/socket.h`) i natywnym lwIP z ESP-IDF. Obejmuje połączenie z timeoutem, operacje
  `bind`/`listen`/`accept`, zamykanie oraz sprawdzanie gotowości przez `select()`.
  Gniazda pozostają nieblokujące: wysyłanie do odbiorcy, który przestał
  czytać, zwraca częściową liczbę bajtów albo `HAL_EAGAIN`, zamiast wstrzymać
  wywołującego. Rozłączenie lub wyłączenie WiFi kończy w ciągu około 50 ms
  kodem `HAL_ECANCELED` odbiór, `accept` albo połączenie, na które czeka inny
  task, także dla UDP, gdzie lwIP sam nie budzi czekającego.
- **impl/.mock:** deterministyczna implementacja testowa klienta
  i nasłuchiwacza. Pozwala ustawić wynik połączenia, wstrzykiwać bajty RX,
  rejestrować zawartość TX i zdalny punkt końcowy oraz utrzymuje osobną kolejkę
  oczekujących klientów dla każdego nasłuchiwacza.
- **backend hostowy:** te same gniazda z jhbase co w backendzie ESP32, nad
  gniazdami TCP systemu operacyjnego, z tym samym połączeniem z timeoutem,
  operacjami `bind`/`listen`/`accept`, sprawdzaniem gotowości i nieblokującym
  wysyłaniem; `test_hal_host_network` uruchamia ją na loopbacku.

**Współbieżność:** Backendy rodziny RP i ESP32-S3 pozwalają
bezpiecznie korzystać z publicznego API z wielu wątków i rdzeni. Muteksy
poszczególnych backendów chronią ich statyczne pule TCP oraz operacje stosu.
Backend hostowy korzysta z tych samych muteksów fasady i puli gniazd.

**Pomocnicy mock:**
```c
void        hal_mock_tcp_reset(void);
void        hal_mock_tcp_set_connect_result(bool result);
void        hal_mock_tcp_set_connect_pending_polls(uint32_t polls);
void        hal_mock_tcp_set_connect_step_ms(uint32_t ms);
bool        hal_mock_tcp_queue_connect_status(hal_status_t status);
void        hal_mock_tcp_inject_rx(hal_tcp_socket_t socket,
                                   const uint8_t *payload,
                                   uint16_t len);
void        hal_mock_tcp_set_next_rx(const uint8_t *payload, uint16_t len);
bool        hal_mock_tcp_queue_next_rx(const uint8_t *payload, uint16_t len);
const uint8_t *hal_mock_tcp_get_last_tx_payload(hal_tcp_socket_t socket);
uint16_t    hal_mock_tcp_get_last_tx_len(hal_tcp_socket_t socket);
uint16_t    hal_mock_tcp_get_unread_len(hal_tcp_socket_t socket);
bool        hal_mock_tcp_get_remote_endpoint(hal_tcp_socket_t socket,
                                             hal_net_endpoint_t *out);
bool        hal_mock_tcp_listener_inject_client(hal_tcp_listener_t listener,
                                                const hal_net_endpoint_t *remote);
bool        hal_mock_tcp_listener_inject_ended_client(
    hal_tcp_listener_t listener, const hal_net_endpoint_t *remote);
uint16_t    hal_mock_tcp_listener_get_local_port(hal_tcp_listener_t listener);
uint8_t     hal_mock_tcp_listener_get_backlog(hal_tcp_listener_t listener);
uint8_t     hal_mock_tcp_listener_get_pending_count(hal_tcp_listener_t listener);
```

---

<a id="hal_tls---klient-tls--opt-in---hal_enable_tls"></a>

## `hal_tls` - szyfrowane połączenia klienckie  *(opt-in - `HAL_ENABLE_TLS`)*

Nawiązywanie szyfrowanych połączeń TLS z weryfikacją serwera przez BearSSL. Wspólne API nie zależy od implementacji transportu, a uchwyty są zabezpieczone licznikami generacji. Moduł automatycznie włącza TCP i WiFi, ale nie włącza ani nie wymaga adaptera BSD.

```c
#include <hal/network/tls/hal_tls.h>

hal_tls_client_config_t config;
hal_tls_client_t client = NULL;
hal_tls_trust_anchor_storage_t ca_storage;

hal_tls_trust_anchor_from_der_ex(ca_der, ca_der_length, &ca_storage);

hal_tls_security_config_t security = {
    .trust_anchors = &ca_storage.anchor,
    .trust_anchor_count = 1u,
    .get_time = hal_tls_default_time,
    .get_entropy = hal_tls_default_entropy,
};

hal_tls_client_config_init(&config);
hal_tls_client_create_ex(&config, &client);
hal_tls_client_configure_server_ex(client, "example.com", 443u);
hal_tls_client_configure_security_ex(client, &security);
hal_tls_client_connect_ex(client);

while (hal_tls_client_poll_ex(client) == HAL_EAGAIN) {
  hal_net_service();
}

hal_tls_client_write_ex(client, request, request_length, &written);
hal_tls_client_read_ex(client, response, sizeof(response), &received);
hal_tls_client_shutdown_ex(client);
hal_tls_client_close_ex(client);
```

`hal_tls_client_config_init()` wybiera tryb pracy oparty na odpytywaniu,
5-sekundowy timeout transportu, 15-sekundowy timeout operacji oraz cztery
kroki backendu na każde wywołanie funkcji odpytywania. Aplikacja może wybrać
`HAL_TLS_EXECUTION_BOUNDED_WORKER`, jeśli wywołanie connect wykonuje osobne
zadanie aplikacji, które może w nim czekać. JaszczurHAL nie tworzy ani nie
uruchamia tego zadania. Oba timeouty muszą mieć niezerową,
skończoną wartość.

W trybie odpytywania `hal_tls_client_connect_ex()` tylko rozpoczyna
połączenie: zapisuje termin i zwraca `HAL_EAGAIN`. Każde wywołanie
`hal_tls_client_poll_ex()` wykonuje potem jeden krótki krok. Kolejne kroki to
callbacki czasu i entropii, rozwiązanie nazwy hosta, połączenie TCP z kolejnymi
zwróconymi adresami oraz handshake. Błąd kroku jest wynikiem tego wywołania,
dlatego sprawdzaj status każdego odpytania, a nie tylko wywołania connect.

W trybie `HAL_TLS_EXECUTION_BOUNDED_WORKER` wywołanie connect samo wykonuje te
same kroki aż do pierwszego kroku handshake i usypia zadanie między nimi, gdy
czeka na odpowiedź sieci. Tylko to zadanie prowadzi wtedy klienta dalej:
`hal_tls_client_poll_ex()` z innego zadania zwraca `HAL_EBUSY`, dopóki
wywołanie trwa. Inne zadania nadal mogą zamknąć klienta albo anulować
połączenie, a zadanie łączące kończy je wtedy z `HAL_ECANCELED`.

`operation_timeout_ms` obejmuje całe zestawianie połączenia, od wywołania
connect do stanu połączenia. `transport_timeout_ms` ogranicza jedną próbę TCP;
po jego upływie klient próbuje następnego adresu, także wtedy, gdy połączenie
zestawi się tuż po limicie. Połączenie albo handshake zakończone po
`operation_timeout_ms` daje `HAL_ETIMEOUT`.
`hal_tls_client_cancel_ex()` przerywa zestawianie na dowolnym kroku i zwalnia
trwające rozwiązywanie nazwy, gniazdo oraz stan BearSSL.

Callbacki czasu i entropii działają wewnątrz jednego kroku, więc w trybie
odpytywania muszą wracać szybko. Błąd callbacku kończy zestawianie z jego
statusem; `HAL_EAGAIN` wyglądałoby jak trwające zestawianie, więc klient
zgłasza wtedy `HAL_EIO`. Żądanie anulowania albo termin, który minie podczas
callbacku bezpieczeństwa, kończy operację zaraz po jego powrocie.

W backendzie hosta zapytanie do resolvera
systemu wykonuje wątek roboczy, więc rozwiązanie nazwy trwa nie dłużej niż
pozostałe kroki. Resolvera systemu nie da się przerwać: anulowane lub
przeterminowane zapytanie zajmuje swój wątek, dopóki resolver nie wróci.
Backend prowadzi cztery zapytania naraz, a połączenie, które potrzebuje
piątego, kończy się błędem `HAL_EBUSY`.

Konfiguracja bezpieczeństwa wymaga co najmniej jednej kotwicy zaufania RSA
lub EC oraz callbacków czasu i entropii. `hal_tls_trust_anchor_from_der_ex()`
dekoduje certyfikat CA w formacie DER do pamięci o stałym rozmiarze
dostarczonej przez wywołującego. Wszystkie wskazywane bufory zaufania muszą
pozostać ważne aż do zamknięcia klienta. `hal_tls_default_time()` wymaga
wiarygodnego, zsynchronizowanego zegara, a `hal_tls_default_entropy()` korzysta
z bezpiecznego źródła entropii wybranego dla danej platformy.

Handshake z certyfikatem RSA-2048 zużywa około 4,3 KB stosu zadania, które
odpytuje klienta, więc przeznacz na nie co najmniej 6 KB. W buildach FreeRTOS
i na ESP32 ustawia to `HAL_FREERTOS_TASK0_STACK`. Na RP2040 i RP2350 bez
FreeRTOS stos rdzenia 0 ma najwyżej 4 KB, a nadmiar trafia do pamięci stosu
rdzenia 1. TLS działa tam tylko wtedy, gdy rdzeń 1 jest nieużywany
i `HAL_ENABLE_STACK_GUARD` wyłączone. Aplikacja, która potrzebuje TLS i obu
rdzeni, powinna użyć FreeRTOS.

BearSSL otrzymuje skonfigurowaną nazwę hosta do SNI i weryfikacji
tożsamości certyfikatu. Waliduje łańcuch, okres ważności certyfikatu oraz
nazwę hosta. Opcjonalne `server_public_key_sha256` dodaje pinning klucza
publicznego SHA-256 po walidacji certyfikatu. Callbacki anulowania i obsługi
pozwalają kooperacyjnie przerywać długie operacje, jednocześnie kontynuując
obsługę sieci i watchdoga. Uchwyty klienta są zabezpieczone licznikami
generacji. Zamknięcie zwalnia miejsce w puli, a wcześniejsze kopie uchwytu
pozostają nieważne.

Podstawowa ścieżka TLS wyszukuje nazwę hosta w krokach bez czekania
i zarządza cyklem życia natywnego `hal_tcp_socket_t`. Nazwa z więcej niż
8 adresami IPv4 i IPv6 łącznie (16 na backendzie hostowym) kończy się statusem
`HAL_EOVERFLOW`. Rekordy BearSSL są
przetwarzane przez niewielki, prywatny interfejs transportowy zamiast
deskryptorów POSIX. Dzięki temu TLS działa również przy wyłączonym
`HAL_ENABLE_BSD_SOCKETS`.

Gniazda BSD mogą niezależnie służyć jako transport TLS. Gdy obie flagi są
włączone, adapter BSD dla BearSSL odwzorowuje nieblokujące operacje
`send()`/`recv()` istniejącego deskryptora na ten sam prywatny interfejs
transportowy BearSSL. Aplikacje i zewnętrzni klienci TLS korzystający
z operacji wejścia/wyjścia BSD nadal działają przez publiczne API gniazd.
Włączenie natywnego `hal_tls` nie zmienia zasad zarządzania deskryptorem ani
semantyki BSD.

**Implementacja:**

- `hal_tls.cpp` odpowiada za cykl życia, rozwiązywanie DNS, natywny transport
  HAL TCP oraz konfigurację zabezpieczeń niezależną od backendu;
- `hal/network/tls/BearSSL/jh_bearssl_hal_tcp_io.*` adaptuje HAL TCP;
- `hal/network/tls/BearSSL/jh_bearssl_bsd_io.*` to opcjonalny most
  TLS-nad-BSD;
- `hal/network/tls/BearSSL/jh_bearssl_engine.*` przetwarza rekordy przez
  dowolny z transportów, nie zależąc od żadnej z reprezentacji gniazd.

**Testy:** `test_hal_tls` obejmuje publiczny cykl życia, a
`test_bearssl_provider` sprawdza zachowanie silnika niezależnie od transportu
natywnego oraz operacje wejścia/wyjścia TLS przez BSD. Testy konfiguracji
weryfikują niezależny wybór TLS i BSD.
`tests/run_bearssl_native_integration.sh` tworzy tymczasowe CA RSA oraz
certyfikat serwera `localhost` z nazwami SAN DNS/IP, uruchamia serwer OpenSSL
na interfejsie pętli zwrotnej i sprawdza poprawne połączenie oraz przypadki
błędnej nazwy hosta, certyfikatu jeszcze nieważnego i certyfikatu wygasłego.
Wygenerowane klucze prywatne i certyfikaty są usuwane po zakończeniu testu.

---

## Adapter gniazd BSD  *(opt-in - `HAL_ENABLE_BSD_SOCKETS`)*

Włączenie tego modułu automatycznie włącza UDP, TCP i WiFi. Konfiguracje CYW43
oraz implementacja testowa korzystają z opisanej niżej minimalnej warstwy
zgodności IPv4 BSD/POSIX nad `hal_udp` i `hal_tcp`. ESP32-S3 udostępnia
natywne API BSD dostarczane przez lwIP z ESP-IDF. Wspólny adapter celowo nie
definiuje na tej platformie konkurencyjnych symboli gniazd.

```c
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <fcntl.h>
#include <sys/select.h>
#include <unistd.h>

int socket(int domain, int type, int protocol);
int bind(int sockfd, const struct sockaddr *addr, socklen_t addrlen);
int listen(int sockfd, int backlog);
int accept(int sockfd, struct sockaddr *addr, socklen_t *addrlen);
int connect(int sockfd, const struct sockaddr *addr, socklen_t addrlen);
ssize_t send(int sockfd, const void *buf, size_t len, int flags);
ssize_t recv(int sockfd, void *buf, size_t len, int flags);
ssize_t sendto(int sockfd, const void *buf, size_t len, int flags,
               const struct sockaddr *dest_addr, socklen_t addrlen);
ssize_t recvfrom(int sockfd, void *buf, size_t len, int flags,
                 struct sockaddr *src_addr, socklen_t *addrlen);
int setsockopt(int sockfd, int level, int optname,
               const void *optval, socklen_t optlen);
int getsockopt(int sockfd, int level, int optname,
               void *optval, socklen_t *optlen);
int getsockname(int sockfd, struct sockaddr *addr, socklen_t *addrlen);
int getpeername(int sockfd, struct sockaddr *addr, socklen_t *addrlen);
int shutdown(int sockfd, int how);
int fcntl(int fd, int cmd, ...);
int select(int nfds, fd_set *readfds, fd_set *writefds, fd_set *exceptfds,
           struct timeval *timeout);
int close(int fd);
ssize_t read(int fd, void *buf, size_t count);
ssize_t write(int fd, const void *buf, size_t count);

uint16_t htons(uint16_t hostshort);
uint16_t ntohs(uint16_t netshort);
uint32_t htonl(uint32_t hostlong);
uint32_t ntohl(uint32_t netlong);
in_addr_t inet_addr(const char *cp);
int inet_pton(int af, const char *src, void *dst);
const char *inet_ntop(int af, const void *src, char *dst, socklen_t size);

struct addrinfo;
int getaddrinfo(const char *node, const char *service,
                const struct addrinfo *hints, struct addrinfo **res);
void freeaddrinfo(struct addrinfo *res);
const char *gai_strerror(int errcode);
```

**Zakres MVP wspólnego adaptera:** `AF_INET`, `SOCK_STREAM`, `SOCK_DGRAM`,
protokoły TCP i UDP, `sockaddr_in`, funkcje pomocnicze kolejności bajtów,
konwersja adresów IPv4 między postacią tekstową i binarną oraz funkcja
`getaddrinfo()` dla IPv4, zwracająca jeden wynik. Wartości deskryptorów zaczynają
się od `HAL_BSD_SOCKET_FD_BASE` i są przechowywane w tabeli o rozmiarze
`HAL_BSD_SOCKET_MAX_FDS`.

**Uwagi dotyczące zachowania:**
- `socket(AF_INET, SOCK_DGRAM, 0/IPPROTO_UDP)` odwzorowuje się na
  `hal_udp_socket_open()`.
- `socket(AF_INET, SOCK_STREAM, 0/IPPROTO_TCP)` odwzorowuje się na
  `hal_tcp_socket_open()`.
- Adapter korzysta ze standardowego trasowania `hal_udp`/`hal_tcp`. Gdy
  `hal_wireguard` jest aktywny, ruch do celów objętych trasą/AllowedIPs
  WireGuard jest przenoszony przez zaszyfrowany tunel. Jest to tunelowanie
  warstwy sieciowej i nie zastępuje gniazd TLS, które zapewniają szyfrowanie
  end-to-end w warstwie aplikacji lub sesji.
- Gniazda BSD mogą być użyte jako transport dla bibliotek TLS. Dołączony
  adapter BearSSL BSD pozostaje dostępny, gdy wybrano zarówno
  `HAL_ENABLE_BSD_SOCKETS`, jak i `HAL_ENABLE_TLS`; natywne API `hal_tls`
  używa bezpośrednio HAL TCP, dlatego nie włącza gniazd BSD w niezależnych
  konfiguracjach.
- UDP `sendto()` automatycznie wiąże gniazdo z efemerycznym portem lokalnym,
  gdy gniazdo nie zostało jawnie związane.
- UDP `connect()` zapisuje domyślny punkt końcowy peera i w razie potrzeby
  automatycznie wiąże gniazdo. Następnie `send()`/`write()` przesyłają
  datagramy do tego peera, natomiast `recv()`/`read()` odbierają datagramy
  bez zwracania adresu źródłowego. W przeciwieństwie do gniazda UDP połączonego
  przez `connect()` w POSIX adapter nie filtruje przychodzących datagramów
  według tego peera;
  akceptuje kolejny datagram dostarczony przez gniazdo HAL UDP.
- TCP `bind()` zapamiętuje lokalny punkt końcowy, a `listen()` przekształca
  deskryptor w nasłuchiwacz HAL TCP. Zaakceptowani klienci otrzymują osobne
  deskryptory gniazd.
- `getaddrinfo(...)` rozwiązuje dosłowne adresy IPv4 lub nazwy hostów przez
  `hal_net_resolve_ipv4(...)`. Parametr `service` musi mieć postać liczbową.
  Obsługiwane flagi w `hints` to `AI_PASSIVE`, `AI_CANONNAME`, `AI_NUMERICHOST`,
  `AI_NUMERICSERV` i `AI_ADDRCONFIG`; IPv6 pozostaje poza zakresem adaptera.
- `setsockopt(...)` przyjmuje `SOL_SOCKET` + `SO_REUSEADDR`/`SO_REUSEPORT`,
  `SO_RCVTIMEO` i `SO_SNDTIMEO`. `getsockopt(...)` zgłasza te wartości oraz
  `SO_ERROR`; odczyt `SO_ERROR` kasuje zapamiętany błąd adaptera. Timeouty są
  przechowywane z rozdzielczością milisekundową, dlatego wartości `timeval`
  krótsze niż milisekunda mogą po odczycie zostać zaokrąglone w górę.
- `getsockname(...)` zwraca lokalny punkt końcowy znany adapterowi.
  Klienci TCP, którzy nie wykonali jawnego `bind()`, mogą zgłaszać
  `0.0.0.0:0`, ponieważ API HAL TCP nie ujawnia lokalnego portu przypisanego
  przez backend.
- `getpeername(...)` zwraca połączonego peera TCP lub UDP, również dla gniazd
  TCP uzyskanych z `accept()`. Zanim peer będzie znany, funkcja zgłasza
  `ENOTCONN`.
- Wywołania blokujące domyślnie używają `HAL_NET_TIMEOUT_FOREVER`.
  `SO_RCVTIMEO` wpływa na `accept()`, `recv()`/`read()` i `recvfrom()`;
  `SO_SNDTIMEO` wpływa na wybór timeoutu dla `connect()`.
  `fcntl(F_SETFL, O_NONBLOCK)` sprawia, że `accept()`, `connect()`,
  `recv()`/`read()` i `recvfrom()` używają natychmiastowych odpytań HAL;
  `MSG_DONTWAIT` wybiera ten tryb dla pojedynczego wywołania `recv`,
  `recvfrom`, `send` lub `sendto`.
- Minimalny `select()` obsługuje gotowość do odczytu i zapisu dla deskryptorów
  gniazd HAL. Zbiór `exceptfds` jest przyjmowany, ale zawsze czyszczony;
  `poll()` pozostaje poza zakresem tego etapu.
- Nieblokujący `connect()` TCP zapewnia jedynie zachowanie best-effort, a nie
  pełny automat stanów oczekującego połączenia POSIX. Adapter wykonuje jedną
  natychmiastową próbę połączenia przez HAL. Po jej powodzeniu deskryptor
  staje się gotowy do zapisu, a `SO_ERROR` ma wartość zero. Jeśli próba nie
  zakończy się od razu, `connect()` zwraca `-1`/`EINPROGRESS` i zapisuje
  `EINPROGRESS` w `SO_ERROR`, lecz w tle nie pozostaje oczekujące połączenie.
  Wywołaj `connect()` ponownie później albo użyj wariantu blokującego lub
  ograniczonego timeoutem.
- Zamknięcie deskryptora z innego zadania, gdy blokujące `connect()`,
  `accept()`, `recv()` lub `recvfrom()` oczekuje, nie zapewnia
  asynchronicznego anulowania. Adapter zwalnia blokadę tabeli deskryptorów
  podczas oczekiwania i ponownie waliduje deskryptory po powrocie wywołania
  backendu, ale wywołujący potrzebujący anulowalnych oczekiwań powinni
  używać `O_NONBLOCK` wraz z odpytywaniem `select()`.
- Nieobsługiwane flagi i operacje kończą się błędem oraz ustawieniem `errno`.

- **Wspólna implementacja modułu:** `hal/network/adapters/bsd/hal_bsd_sockets.cpp`
  zawiera obsługę tabeli deskryptorów, funkcje konwersji adresów oraz obsługę
  resolvera `netdb.h`.
- **impl/esp32:** natywne nagłówki i symbole BSD lwIP z ESP-IDF; zachowanie
  deskryptorów i opcji wynika z używanej wersji konfiguracji ESP-IDF, a nie
  ze stałej tabeli deskryptorów wspólnego adaptera.
- **Testy impl/.mock:** `test_bsd_sockets` sprawdza zachowanie i mapowanie
  `errno`; `test_bsd_sockets_c_compile` weryfikuje, czy proste klienty
  i serwery TCP/UDP napisane w C oraz wywołania `getaddrinfo()` i
  `setsockopt()` kompilują się i linkują z nagłówkami warstwy zgodności.

---

<a id="hal_wireguard---obsługa-tunelu-wireguard--opt-in---hal_enable_wireguard"></a>

## `hal_wireguard` - tunel VPN WireGuard  *(opt-in - `HAL_ENABLE_WIREGUARD`)*

Konfiguracja tunelu WireGuard i komunikacja z jego drugą stroną przez wspólny interfejs oparty na WireGuard/lwIP. API synchronizuje wywołania z wielu zadań.

```c
#include <hal/network/wireguard/hal_wireguard.h>

#define HAL_WIREGUARD_IPV4_OCTETS 4u
#define HAL_WIREGUARD_IP_STR_LEN 16u
#define HAL_WIREGUARD_KEEPALIVE_DEFAULT_S 25u
#define HAL_WIREGUARD_KEEPALIVE_MAX_S 180u

typedef struct {
  uint8_t local_ip[HAL_WIREGUARD_IPV4_OCTETS];
  const char *private_key;
  const char *remote_peer_address;
  const char *remote_peer_public_key;
  uint16_t remote_peer_port;
  const char *preshared_key;
  uint8_t allowed_ip[HAL_WIREGUARD_IPV4_OCTETS];
  uint8_t allowed_mask[HAL_WIREGUARD_IPV4_OCTETS];
  uint16_t keepalive_s;
} hal_wireguard_config_t;

hal_status_t hal_wireguard_config_init(hal_wireguard_config_t *config);
hal_status_t hal_wireguard_begin_config_ex(const hal_wireguard_config_t *config);
bool hal_wireguard_begin_config(const hal_wireguard_config_t *config);

bool hal_wireguard_parse_ipv4(const char *ip_text,
                              uint8_t out_ip[HAL_WIREGUARD_IPV4_OCTETS]);

bool hal_wireguard_begin(const uint8_t local_ip[HAL_WIREGUARD_IPV4_OCTETS],
                         const char *private_key,
                         const char *remote_peer_address,
                         const char *remote_peer_public_key,
                         uint16_t remote_peer_port);

bool hal_wireguard_begin_text(const char *local_ip_text,
                              const char *private_key,
                              const char *remote_peer_address,
                              const char *remote_peer_public_key,
                              uint16_t remote_peer_port);

bool hal_wireguard_begin_advanced(const uint8_t local_ip[HAL_WIREGUARD_IPV4_OCTETS],
                                  const char *private_key,
                                  const char *remote_peer_address,
                                  const char *remote_peer_public_key,
                                  uint16_t remote_peer_port,
                                  const uint8_t allowed_ip[HAL_WIREGUARD_IPV4_OCTETS],
                                  const uint8_t allowed_mask[HAL_WIREGUARD_IPV4_OCTETS]);

bool hal_wireguard_begin_advanced_text(const char *local_ip_text,
                                       const char *private_key,
                                       const char *remote_peer_address,
                                       const char *remote_peer_public_key,
                                       uint16_t remote_peer_port,
                                       const char *allowed_ip_text,
                                       const char *allowed_mask_text);

void hal_wireguard_end(void);
bool hal_wireguard_is_initialized(void);

bool hal_wireguard_peer_up(char *endpoint_ip_out,
                           size_t endpoint_ip_out_size,
                           uint16_t *endpoint_port_out);

bool hal_wireguard_peer_up_quick(void);

bool hal_wireguard_kick_handshake(const uint8_t probe_ip[HAL_WIREGUARD_IPV4_OCTETS],
                                  uint16_t probe_port,
                                  uint32_t min_interval_ms);

bool hal_wireguard_kick_handshake_text(const char *probe_ip_text,
                                       uint16_t probe_port,
                                       uint32_t min_interval_ms);
```

**Uwagi dotyczące zachowania:**
- Moduł jest dostępny wyłącznie, gdy zdefiniowano `HAL_ENABLE_WIREGUARD`.
- `hal_wireguard_parse_ipv4(...)` sprawdza poprawność tekstowego adresu IPv4
  w zapisie kropkowym (`a.b.c.d`) i przekształca go na oktety.
- `hal_wireguard_begin(...)` używa trybu pełnego tunelu (full-tunnel)
  (`AllowedIPs = 0.0.0.0/0`).
- `hal_wireguard_begin_text(...)` analizuje lokalny adres IP w zapisie
  kropkowym i wywołuje `hal_wireguard_begin(...)`.
- `hal_wireguard_begin_advanced(...)` włącza tryb podzielonego tunelu
  (split-tunnel) przez jawne AllowedIPs.
- `hal_wireguard_begin_advanced_text(...)` analizuje adresy IPv4
  `local`/`allowed`/`mask` w zapisie kropkowym i wywołuje
  `hal_wireguard_begin_advanced(...)`.
- `hal_wireguard_peer_up(...)` może opcjonalnie zwrócić bieżący adres IP
  i port punktu końcowego.
- `hal_wireguard_peer_up_quick(...)` to uproszczone sprawdzenie bez argumentów,
  równoważne `hal_wireguard_peer_up(NULL, 0u, NULL)`.
- `hal_wireguard_kick_handshake(...)` wysyła nieblokującą sondę inicjującą
  uzgadnianie.
- `hal_wireguard_kick_handshake_text(...)` analizuje tekstowy adres IP sondy
  w zapisie kropkowym i wywołuje `hal_wireguard_kick_handshake(...)`.
- `hal_wireguard_config_init(...)` przywraca `hal_wireguard_config_t` do
  wartości domyślnych: pełny tunel, bez klucza preshared, keepalive 25 s.
- `hal_wireguard_begin_config_ex(...)` uruchamia tunel z tej konfiguracji i
  jako jedyne wywołanie ustawia klucz preshared oraz odstęp keepalive.
  Powyższe funkcje `begin*` startują bez klucza preshared i z keepalive 25 s.
  Konfiguracja `NULL`, pusty klucz lub adres, port 0 albo keepalive powyżej
  180 s zwracają `HAL_EINVAL`, zanim stos zostanie dotknięty.
- Klucz preshared to tekst base64 32 bajtów, jak w pliku konfiguracji
  WireGuard. Tekst, który nie dekoduje się do 32 bajtów, kończy start błędem
  `HAL_EIO`, zanim interfejs zostanie dodany.
- Keepalive: 0 wyłącza, maksimum to 180 s, bo sesja i tak kończy się 180 s po
  ostatnim ruchu. Z keepalive tunel pozostaje zestawiony za NAT i sam odnawia
  klucze; bez niego sesja kończy się po 180 s ciszy, a kolejny pakiet
  rozpoczyna nowe uzgadnianie. Progi odnowienia kluczy liczą się ze stałą
  Keepalive-Timeout protokołu, nie z ustawionego odstępu.
- Uruchomienie tunelu wymaga zsynchronizowanego zegara. Tunel przyjmuje
  inicjację uzgadniania od peera tylko wtedy, gdy jej znacznik czasu jest
  nowszy od każdej inicjacji przyjętej wcześniej dla tego samego klucza peera,
  także przed `hal_wireguard_end()`, oraz od odczytu zegara w chwili
  `hal_wireguard_begin()` pomniejszonego o 120 s. Ten próg nie przesuwa się
  później razem z zegarem, a reset urządzenia kasuje zapamiętane inicjacje.
  Urządzenie samo rozpoczyna uzgadnianie, więc tunel zestawia się również
  wtedy, gdy zegar peera się spóźnia.
- Adres punktu końcowego peera zmieniają tylko dwa rodzaje pakietów: pakiet
  danych lub keep-alive, który przeszedł uwierzytelnienie i nie jest
  powtórzeniem, oraz poprawna odpowiedź na inicjację uzgadniania wysłaną przez
  urządzenie. Na inicjację uzgadniania od peera, także przyjętą według
  powyższych zasad, tunel odpowiada na jej adres źródłowy. Taka inicjacja nie
  zmienia punktu końcowego i nie przerywa uzgadniania, które urządzenie już
  rozpoczęło, więc powtórzona inicjacja nie przekieruje tunelu ani nie
  zatrzyma jego uzgadniania.
- Po 540 s bez nowej sesji tunel usuwa klucze i wraca do skonfigurowanego
  punktu końcowego.
- Tunel przenosi wyłącznie IPv4. Wewnętrzne pakiety IPv6 są odrzucane na każdej
  platformie, także na ESP32, którego lwIP ma włączone IPv6.

- **Wspólna implementacja modułu:** dołączony silnik protokołu
  i kryptografii wraz z prywatnym portem rozszerzenia lwIP. Korzystają z niego
  backendy stosu sieciowego, które deklarują tę funkcję.
- **impl/rp2040:** rozszerzenie lwIP zarządzane przez HAL; klucze silnika
  pochodzą z `jh_secure_random_bytes()`, generatora Pico SDK, który na RP2350
  dokłada sprzętowy TRNG.
- **impl/stm32g474:** wspólna bazowa warstwa sieciowa CYW43/lwIP, entropia ze
  sprzętowego RNG oraz czas NTP zsynchronizowany z HAL.
- **impl/esp32:** wspólny silnik WireGuard nad natywną warstwą lwIP z ESP-IDF.
  Zapewnia jawne blokowanie stosu i dostęp do `netif`, natywny resolver,
  bezpieczną entropię ESP oraz zsynchronizowany czas libc dla uzgadniania
  TAI64N. Build ESP-IDF polecenia `jh esp` włącza `CONFIG_ESP_NETIF_BRIDGE_EN`, więc
  `esp_netif` trzyma swój uchwyt w danych klienta netif i zostawia
  `netif->state` interfejsowi tunelu. Zwiększa też stos wątku lwIP do 6 KiB
  na potrzeby odszyfrowywania ruchu tunelu i odpowiedzi na handshake'i.
- **impl/.mock:** deterministyczna implementacja testowa z zachowywaniem
  stanu. Rejestruje konfigurację, pozwala wstrzyknąć punkt końcowy peera
  i sprawdzić wyzwolenie uzgadniania.

**Współbieżność:** Jeden `hal_mutex_t` serializuje wszystkie
publiczne wywołania warstwy wspólnej, a wybrany backend serializuje dostęp do
prywatnego stosu lwIP.

**Pomocnicy mock:**
```c
void        hal_mock_wireguard_reset(void);
void        hal_mock_wireguard_set_begin_result(bool result);
void        hal_mock_wireguard_set_peer_up_result(bool result);
void        hal_mock_wireguard_set_kick_result(bool result);
void        hal_mock_wireguard_set_initialized(bool initialized);
void        hal_mock_wireguard_set_peer_endpoint(const uint8_t ip[HAL_WIREGUARD_IPV4_OCTETS], uint16_t port);
uint32_t    hal_mock_wireguard_get_peer_up_quick_call_count(void);
const uint8_t *hal_mock_wireguard_get_last_local_ip(void);
const uint8_t *hal_mock_wireguard_get_last_allowed_ip(void);
const uint8_t *hal_mock_wireguard_get_last_allowed_mask(void);
const char *hal_mock_wireguard_get_last_remote_peer_address(void);
uint16_t    hal_mock_wireguard_get_last_remote_peer_port(void);
const char *hal_mock_wireguard_get_last_preshared_key(void);
uint16_t    hal_mock_wireguard_get_last_keepalive_s(void);
bool        hal_mock_wireguard_was_begin_advanced(void);
const uint8_t *hal_mock_wireguard_get_last_probe_ip(void);
uint16_t    hal_mock_wireguard_get_last_probe_port(void);
uint32_t    hal_mock_wireguard_get_last_probe_min_interval_ms(void);
```

---

<a id="hal_mqtt---klient-mqtt--opt-in---hal_enable_mqtt"></a>

## `hal_mqtt` - publikowanie i odbiór wiadomości MQTT  *(opt-in - `HAL_ENABLE_MQTT`)*

Publikowanie wiadomości MQTT i odbiór subskrybowanych tematów przez klienta opartego na dołączonej bibliotece PubSubClient. API synchronizuje współbieżne wywołania. Callbacki aplikacji są wykonywane poza wewnętrznym muteksem, aby nie powodować zakleszczeń wynikających z kolejności blokad w kodzie użytkownika.

```c
#include <hal/network/mqtt/hal_mqtt.h>

typedef void (*hal_mqtt_message_callback_t)(const char *topic,
                                            const uint8_t *payload,
                                            uint16_t length,
                                            void *user);

hal_status_t hal_mqtt_set_server_ex(const char *host, uint16_t port);
hal_status_t hal_mqtt_connect_ex(const char *client_id);
#ifdef HAL_ENABLE_TLS
hal_status_t hal_mqtt_configure_tls_ex(
    const hal_tls_security_config_t *security);
hal_status_t hal_mqtt_disable_tls_ex(void);
#endif

bool hal_mqtt_set_server(const char *host, uint16_t port);
bool hal_mqtt_set_callback(hal_mqtt_message_callback_t callback, void *user);
bool hal_mqtt_set_keepalive(uint16_t keepalive_s);
bool hal_mqtt_set_socket_timeout(uint16_t timeout_s);
bool hal_mqtt_set_buffer_size(uint16_t size);
uint16_t hal_mqtt_get_buffer_size(void);

bool hal_mqtt_connect(const char *client_id);
bool hal_mqtt_connect_auth(const char *client_id, const char *user, const char *pass);
void hal_mqtt_disconnect(void);
bool hal_mqtt_connected(void);
int  hal_mqtt_state(void);

bool hal_mqtt_loop(void);
bool hal_mqtt_publish(const char *topic, const uint8_t *payload, uint16_t payload_len, bool retained);
bool hal_mqtt_publish_str(const char *topic, const char *payload, bool retained);
bool hal_mqtt_subscribe(const char *topic, uint8_t qos);
bool hal_mqtt_unsubscribe(const char *topic);
```

**Uwagi dotyczące zachowania:**
- Moduł jest dostępny wyłącznie, gdy zdefiniowano `HAL_ENABLE_MQTT`.
- Backend RP używa dołączonego `PubSubClient` przez adapter klienta HAL TCP.
- STM32G474 używa tego samego adaptera PubSubClient/HAL TCP, gdy
  skonfigurowany jest jego backend CYW43 gSPI.
- ESP32-S3 używa tego samego adaptera PubSubClient nad swoimi natywnymi
  gniazdami HAL TCP.
- Przy włączonym `HAL_ENABLE_TLS` wywołaj `hal_mqtt_configure_tls_ex()` przed
  połączeniem, aby użyć MQTTS. Kotwice zaufania i callbacki wskazywane przez
  konfigurację podlegają zasadom cyklu życia `hal_tls`. Ponowna konfiguracja
  zamyka bieżący transport. `hal_mqtt_disable_tls_ex()` również rozłącza
  klienta i sprawia, że kolejne połączenia używają zwykłego MQTT.
- MQTTS tworzy klienta TLS zabezpieczonego licznikiem generacji i pracującego
  w trybie `bounded-worker`. Timeout gniazda MQTT wyznacza terminy dla
  transportu TLS i operacji. Kod odpytuje stan nawiązywania połączenia aż do
  jego zakończenia, a kolejne operacje odczytu i zapisu korzystają z klienta TLS
  do chwili rozłączenia.
- `hal_mqtt_loop()` należy wywoływać regularnie, aby obsługiwać keepalive
  i odbierać przychodzące publikacje.
- Wiadomości przychodzące są kopiowane do wewnętrznego bufora i dostarczane
  z `hal_mqtt_loop()` po zwolnieniu wewnętrznego muteksu.

- **impl/rp2040/stm32g474/esp32:** dołączony `PubSubClient`
  (`frameworks/PubSubClient`) nad `hal_tcp` lub klientem BearSSL `hal_tls`.
- **impl/.mock:** deterministyczna implementacja testowa z zachowywaniem
  stanu. Pozwala wstrzyknąć wynik połączenia, wynik obsługi pętli oraz
  wiadomości przychodzące.

**Współbieżność:** Jeden `hal_mutex_t` serializuje wszystkie
wywołania klienta MQTT. Callbacki są wykonywane po zwolnieniu wewnętrznego
muteksu.

**Pomocnicy mock:**
```c
void        hal_mock_mqtt_reset(void);
void        hal_mock_mqtt_set_connect_result(bool result);
void        hal_mock_mqtt_set_loop_result(bool result);
void        hal_mock_mqtt_set_connected(bool connected);
void        hal_mock_mqtt_set_state(int state);
void        hal_mock_mqtt_inject_message(const char *topic, const uint8_t *payload, uint16_t length);
const char *hal_mock_mqtt_get_server_host(void);
uint16_t    hal_mock_mqtt_get_server_port(void);
const char *hal_mock_mqtt_get_last_publish_topic(void);
const uint8_t *hal_mock_mqtt_get_last_publish_payload(void);
uint16_t    hal_mock_mqtt_get_last_publish_len(void);
bool        hal_mock_mqtt_get_last_publish_retained(void);
const char *hal_mock_mqtt_get_last_subscribe_topic(void);
uint8_t     hal_mock_mqtt_get_last_subscribe_qos(void);
const char *hal_mock_mqtt_get_last_unsubscribe_topic(void);
uint16_t    hal_mock_mqtt_get_keepalive(void);
uint16_t    hal_mock_mqtt_get_socket_timeout(void);
```

---

<a id="hal_time---funkcje-pomocnicze-kalendarza-oraz-opcjonalny-czas-systemowyntp"></a>

## `hal_time` - kalendarz, czas systemowy i NTP

Obliczenia kalendarzowe oraz opcjonalny zegar czasu rzeczywistego aplikacji, ustawiany ręcznie, z RTC lub przez NTP. Czas działania urządzenia i czas kalendarzowy są odrębnymi wartościami; poniżej opisano ich zakresy i zasady synchronizacji.

```c
#include <hal/time/hal_time.h>

// Zawsze dostępne; brak zależności sieciowej.
unsigned long hal_get_seconds(void);
typedef struct {
  uint16_t year;
  uint8_t month;
  uint8_t day;
  uint8_t hour;
  uint8_t minute;
  uint8_t second;
  uint8_t weekday;
  uint16_t utc_offset_minutes;
} hal_time_local_datetime_t;

hal_status_t hal_time_utc_to_cet_cest_ex(
    uint64_t utc_epoch, hal_time_local_datetime_t *out_local);
uint32_t hal_time_from_components(int year, int month, int day,
                                  int hour, int minute, int second);
bool     hal_time_is_daylight_saving_time(int year, int month, int day);
void     hal_time_adjust_cet_cest(int *year, int *month, int *day,
                                  int *hour, int *minute);
bool     hal_time_is_in_range(long now, long start, long end);
void     hal_time_extract_minutes(long time_in_minutes,
                                  int *hours, int *minutes);

// Dostępne z HAL_ENABLE_TIME.
typedef enum {
  HAL_TIME_SOURCE_UNSET = 0,
  HAL_TIME_SOURCE_MANUAL,
  HAL_TIME_SOURCE_RTC,
  HAL_TIME_SOURCE_NTP,
} hal_time_source_t;

typedef enum {
  HAL_TIME_NTP_IDLE = 0,
  HAL_TIME_NTP_IN_PROGRESS,
  HAL_TIME_NTP_SYNCHRONIZED,
  HAL_TIME_NTP_FAILED,
} hal_time_ntp_state_t;

hal_status_t hal_time_set_unix_ex(uint64_t unix_time, uint32_t micros,
                                  hal_time_source_t source);
hal_status_t hal_time_get_status_ex(hal_time_status_t *out_status);
bool     hal_time_set_timezone(const char *tz);     // łańcuch strefy czasowej POSIX TZ
bool     hal_time_sync_ntp(const char *primary_server, const char *secondary_server);
hal_status_t hal_time_sync_ntp_ex(const char *primary_server,
                                  const char *secondary_server);
uint64_t hal_time_unix(void);                       // sekundy od epoki (bezpieczne dla Y2038)
bool     hal_time_is_synced(uint64_t min_unix);     // ważne i czas >= min_unix
bool     hal_time_get_local(struct tm *out_tm);
bool     hal_time_format_local(char *out, size_t out_size, const char *format);

// Dodatkowo dostępne z HAL_ENABLE_RTC.
hal_status_t hal_time_attach_rtc_ex(hal_rtc_t rtc, uint32_t policy_flags);
hal_status_t hal_time_detach_rtc_ex(void);
```

`hal_get_seconds()` zwraca monotoniczny czas działania zaokrąglony według
`(hal_millis() + 500) / 1000`. Funkcje kalendarza korzystają ze wspólnego
rdzenia proleptycznego kalendarza gregoriańskiego. Konwersja składowych przyjmuje daty
od początku epoki Unix do ostatniej sekundy możliwej do przedstawienia przez
`uint32_t`. Zwraca `0` zarówno dla błędu, jak i dla poprawnego początku epoki.
Funkcja CET/CEST stosuje politykę opartą wyłącznie na dacie: czas letni
zaczyna się w ostatnią niedzielę marca
(włącznie), a kończy w ostatnią niedzielę października (wyłącznie). Obie
zmiany następują o 00:00, ponieważ funkcja nie otrzymuje informacji o porze
dnia. Nieprawidłowe daty są odrzucane, a korekta normalizuje przejście między
dniami, miesiącami i latami.

Do konwersji znacznika czasu służy `hal_time_utc_to_cet_cest_ex()`. Zwraca
lokalne pola `year`, `month`, `day`, `hour`, `minute`, `second`, `weekday`
(niedziela = 0) i `utc_offset_minutes` (60 dla CET, 120 dla CEST).
Obie zmiany następują o 01:00 UTC w ostatnie niedziele marca i października,
według [dyrektywy 2000/84/WE, art. 2-3](https://eur-lex.europa.eu/eli/dir/2000/84/oj/pol).
Te same reguły obowiązują w całym obsługiwanym zakresie lat 1970-65535;
funkcja nie odwzorowuje historycznych zmian strefy ani sekund przestępnych.

Funkcja nie wymaga `HAL_ENABLE_TIME` ani `HAL_ENABLE_RTC`, nie alokuje
pamięci, używa arytmetyki całkowitej i nie zmienia `TZ` ani zegarów.
Zwraca `HAL_EINVAL` dla wyjścia NULL oraz `HAL_EOVERFLOW`, gdy UTC lub
wynikowa lokalna data wykracza poza rok 65535. Błąd pozostawia wyjście
bez zmian. Osobne wyjścia pozwalają na współbieżne wywołania. Zwrócony
offset rozróżnia powtarzającą się godzinę w październiku. Znaczniki czasu
przechowuj i przesyłaj w UTC:

```c
hal_time_local_datetime_t local;
if (hal_time_utc_to_cet_cest_ex(utc_epoch, &local) == HAL_OK) {
  // Render local.hour/local.minute; retain utc_epoch for storage and transport.
}
```

[Przykład GPS](../../../examples/05_serial_gps/README.pl.md) pokazuje tę
konwersję bez włączania usługi czasu systemowego.

`hal_time_is_in_range()` implementuje półotwarty przedział `[start, end)`.
`hal_time_extract_minutes()` używa semantyki ilorazu/reszty z C i akceptuje
każdy ze wskaźników wyjściowych jako opcjonalny.

**Wspólna implementacja:** `hal/time/hal_time_ntp.cpp` jako jedyny zarządza
zegarem czasu rzeczywistego (`wall clock`) w runtime.
`hal_time_set_unix_ex()` jest wspólną funkcją ustawiającą czas. Korzystają
z niej ręczne ustawianie czasu, przywracanie czasu z RTC, NTP oraz adaptery libc
danej platformy. Upływ czasu jest obliczany na podstawie monotonicznego,
64-bitowego licznika mikrosekund. Zawinięcie 32-bitowego licznika milisekund
nie cofa więc zegara czasu rzeczywistego. Adaptery `gettimeofday()`
i `settimeofday()` dla RP i STM32G474 odczytują i aktualizują ten sam stan,
zamiast utrzymywać drugą, programową epokę.

`hal_time_status_t` zapewnia jeden spójny odczyt: informację o ważności
i źródle czasu, sekundy i mikrosekundy Unix, stan NTP, ostatni wynik NTP
i epokę synchronizacji, a także pola stanu dołączenia RTC i wyniku jego
obsługi. `HAL_TIME_NTP_IN_PROGRESS` używa `HAL_EAGAIN`, natomiast
`HAL_TIME_NTP_FAILED` zachowuje konkretny błąd transportu lub timeoutu.
`HAL_TIME_NTP_IDLE` oznacza brak historii i zgłasza `HAL_NONE`. Dzięki temu
aplikacja może odróżnić poprawny czas przywrócony z RTC od zakończenia nowego
żądania NTP.

Przy włączonym RTC dołącz uchwyt RTC zarządzany przez wywołującego, używając
`HAL_TIME_RTC_RESTORE_IF_VALID`, `HAL_TIME_RTC_WRITE_AFTER_NTP` lub obu
naraz. Poprawny odczyt z RTC inicjalizuje tylko nieustawiony zegar programu.
Nieprawidłowy RTC pozostaje dołączony i zostanie zainicjalizowany po następnym
zweryfikowanym wyniku NTP. Błąd odczytu podczas przywracania również nie
odłącza RTC i jest dostępny w `last_rtc_status`. Uchwyt RTC musi pozostać
ważny, dopóki RTC jest dołączony. Przed powrotem `hal_time_detach_rtc_ex()`
czeka na zakończenie trwającego zapisu czasu NTP w RTC; dopiero potem
wywołujący może zdeinicjalizować RTC.

**Współbieżność:** Funkcje pomocnicze bez efektów ubocznych są
reentrantne. Opcjonalne API czasu systemowego i NTP używają chronionych
muteksem, spójnych kopii stanu i obsługują współbieżne zadania oraz rdzenie;
nie wolno ich wywoływać z ISR. Operacje wejścia/wyjścia DNS, UDP i RTC
odbywają się bez muteksu stanu zegara, dzięki czemu callback obsługi sieci może
bez deadlocku ponownie wywołać funkcję odczytującą czas. Każde wywołanie takiej
funkcji lub `hal_time_get_status_ex()` obsługuje oczekujące żądanie.
Opcjonalny serwer zapasowy przejmuje żądanie, gdy podstawowy nie odpowie w ciągu
5 sekund albo nie da się go w ogóle zapytać, np. jego nazwa się nie rozwiązuje.
Żądanie obsługuje w danej chwili tylko jeden wywołujący.
Funkcja odczytu, która zastanie obsługę zajętą, pomija ją i zwraca ostatnią
kopię stanu, a `hal_time_sync_ntp()` czeka, aż zajęty wywołujący skończy.

`hal_time_set_timezone()` oraz dołączanie i odłączanie RTC traktuj jako
konfigurację. Na platformach sprzętowych zmiana strefy czasowej nie jest
synchronizowana z `hal_time_get_local()` ani `hal_time_format_local()`; ustaw
ją, zanim inne zadania zaczną odczytywać czas lokalny. Dołączanie, odłączanie
RTC i jego deinicjalizacja nie mogą się na siebie nakładać.

**Pomocnicy mock:**
```c
void        hal_mock_time_reset(void);
void        hal_mock_time_set_unix(uint64_t unix_time);
void        hal_mock_time_set_local(const struct tm *tm_local);
const char *hal_mock_time_get_timezone(void);
const char *hal_mock_time_get_ntp_primary(void);
const char *hal_mock_time_get_ntp_secondary(void);
```

---


---

*Dalej: [Narzędzia](16_utilities.md)*
