# Sprzętowy test transakcji flash na RP

`tests/hardware/rp_flash_transaction` weryfikuje natywnego koordynatora
flash RP na fizycznym Pico lub Pico 2. Wykonuje operacje rezydujące w RAM z
obu rdzeni, sprawdza, że zajęty kanał DMA RAM->RAM jest tolerowany, a kanał
czytający okno XIP odrzucany, odrzuca callbacki XIP, sprawdza obsługę wejścia
rekurencyjnego, mutuje jeden sektor flash oraz weryfikuje czyszczenie i
odzyskiwanie po zatrzymaniu operacji między kasowaniem a programowaniem.

Druga komenda uruchamia sondę obciążenia: pierścień DMA i skan ADC na
ADC0-ADC2 (GPIO 26-28) pracują, host wpisuje śmieci do portu CDC, a szesnaście
publikowanych zapisów `hal_kv` idzie naprzemiennie z obu rdzeni. Słowa
strażnicze za buforem skanu i licznik bloków dowodzą, że pierścień ani nie
staje, ani nie wychodzi poza bufor, gdy rdzeń trzyma przerwania wyłączone na
czas transakcji flash. Linia statusu podaje powód resetu i zapamiętany rekord
faultu, więc awaria z poprzedniego przebiegu jest nazwana przy kolejnym
zapytaniu.

Sonda zawłaszcza rezerwację EEPROM/KV na końcu flash płytki i sektor tuż pod
nią. Nie uruchamiaj jej na firmware, które przechowuje tam niepowiązane dane.
LED płytki przełącza się przy każdym zapisie KV.

Plik `device_tree.json` opisuje sprzęt każdego montażu: `pico` dla Pico oraz
`pico2-arm` i `pico2-riscv` dla Pico 2. Skanowane wejścia GPIO 26-28 to jego
węzły `adc0`-`adc2`; do tych pinów nie trzeba niczego podłączać.

Zbuduj i wgraj wariant bare-metal zgodnie ze zwykłym procesem. Dla Pico 2
zamień `pico` na `pico2-arm` albo `pico2-riscv`:

```sh
vscode/entry/jh-vscode build \
  --project tests/hardware/rp_flash_transaction \
  --assembly pico
vscode/entry/jh-vscode upload \
  --project tests/hardware/rp_flash_transaction \
  --assembly pico \
  --port /dev/serial/by-id/<device>
```

Dla przebiegu z FreeRTOS SMP dodaj `--variant FREERTOS` do tych samych
komend kompilacji i wgrywania. Wariant definiuje `HAL_ENABLE_FREERTOS=1`
i kompiluje się do osobnego katalogu, więc obraz bare-metal pozostaje bez
zmian:

```sh
vscode/entry/jh-vscode upload \
  --project tests/hardware/rp_flash_transaction \
  --assembly pico --variant FREERTOS \
  --port /dev/serial/by-id/<device>
```

Uruchom weryfikator. Odpytuje status, wykonuje sondy transakcji, potem próbę
obciążenia i po każdej fazie oczekuje czystego rekordu błędu, działających
zadań i niezmienionego powodu resetu:

```sh
scripts/jh fixture verify rp_flash_transaction \
  --port /dev/serial/by-id/<device>
```

Weryfikator czeka na każdą odpowiedź do 20 s, a na próbę obciążenia trzy razy
dłużej; czas oczekiwania na odpowiedź zmienia `--timeout-ms`. Polecenie kończy
się kodem 1, gdy raport różni się od oczekiwanego, i kodem 3, gdy raport nie
przyjdzie w terminie albo urządzenie zniknie z USB podczas próby obciążenia.
W Windows uruchom `.\scripts\jh.ps1` z portem `COM`.
