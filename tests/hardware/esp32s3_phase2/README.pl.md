# Sprzętowy test ESP32-S3 - faza 2

`tests/hardware/esp32s3_phase2` sprawdza HAL peryferiów fazy 2 w profilu
`waveshare-esp32-s3-zero`. Wymaga jedynie natywnego kabla USB płytki; żaden
zewnętrzny czujnik, zworka ani urządzenie SPI/I2C nie jest wymagane.

Firmware sprawdza:

- czas systemowy, architekturę, UID, stertę, temperaturę układu, watchdog,
  zapis i odtworzenie informacji o błędzie zachowanej po restarcie oraz
  działanie włączonej ochrony stosu FreeRTOS;
- muteksy FreeRTOS, sekcje krytyczne oraz przypisanie `app_task0` i `app_task1`
  do rdzeni 0 i 1;
- wejście GPIO z podciągnięciem (pull-up), wyjście/odczyt zwrotny oraz
  przekonfigurowane przerwanie GPIO przypisane do tego samego rdzenia;
- przerwania GPIO z kontekstem: jeden handler obsługujący dwa piny trafia we
  własny kontekst i raportuje własny pin, callback bez kontekstu podmienia go na
  jednym pinie i z powrotem, a odłączenie wycisza oba;
- odczyty 12-bitowego ADC rozstawione przez wewnętrzne podciągnięcie/
  podwieszenie (pull-down/pull-up) GPIO;
- sprzętowy UART1 TX/RX przez jeden pin pętli zwrotnej macierzy GPIO;
- czyszczenie magistrali mastera I2C, inicjalizację oraz kompletne
  skanowanie adresów (zero wykrytych urządzeń jest prawidłowe dla
  nieokablowanej płytki);
- transakcje mastera SPI2, blokujące DMA oraz synchroniczną ścieżkę zapasową
  dla asynchronicznego DMA, bez zakładania odebranych danych od nieobecnego
  slave'a;
- kontrolowane wstrzymywanie i wznawianie GPTimer z dedykowanej puli,
  powtarzane callbacki ISR oraz poprawne zwalnianie zasobów;
- dwukierunkowy ruch debugowania przez natywny VFS USB Serial/JTAG konsoli
  startowej.

Piny jedynego montażu, `esp32s3-zero`, opisuje `device_tree.json`, a tabela
niżej je powtarza. Nic nie trzeba do nich podłączać.

| Sprawdzenie | W `device_tree.json` | GPIO |
|---|---|---|
| wyjście, odczyt zwrotny i przerwanie | węzeł `gpioSmoke` | 18 |
| przerwania z kontekstem | węzły `ctxA`, `ctxB` | 13, 14 |
| wejście z podciągnięciem | węzeł `gpioInput`, na linii przycisku BOOT (sieć `boot`) | 0 |
| ADC | węzeł `adc` | 3 |
| pętla zwrotna UART1 | magistrala `loopUart`, tylko TX: TX i RX spotykają się w macierzy GPIO | 17 |
| I2C, 100 kHz | magistrala `i2c`, SDA / SCL | 8 / 9 |
| SPI2, 2 MHz | magistrala `spi`, MISO / MOSI / SCK | 10 / 11 / 12 |

Skompiluj projekt i wygeneruj przenośny manifest artefaktów:

```bash
scripts/jh esp build --root . \
  --project tests/hardware/esp32s3_phase2 \
  --assembly esp32s3-zero \
  --name jh_esp32_phase2_hardware \
  --clean

scripts/jh esp artifacts --root . \
  --project tests/hardware/esp32s3_phase2 \
  --assembly esp32s3-zero \
  --name jh_esp32_phase2_hardware
```

Użyj stabilnego aliasu `/dev/serial/by-id/...` płytki na Linuksie (lub jej
portu COM na Windows) zarówno dla flashowania, jak i weryfikacji:

```bash
scripts/jh esp flash --root . \
  --project tests/hardware/esp32s3_phase2 \
  --assembly esp32s3-zero \
  --name jh_esp32_phase2_hardware \
  --port /dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_SERIAL-if00

scripts/jh fixture verify esp32s3_phase2 --root . --assembly esp32s3-zero \
  --port /dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_SERIAL-if00
```

Weryfikator co pół sekundy wysyła `PING` i akceptuje wyłącznie kompletny
raport `status=PASS`. Porównuje go z układem docelowym i płytką montażu,
rdzeniami zadań z deskryptora układu oraz pinami `ctxA` i `ctxB`
z `device_tree.json`. Brakujący callback, zły rdzeń, zablokowana ścieżka RX,
wynik ADC poza zakresem lub błąd peryferium nie mogą więc zostać omyłkowo
zgłoszone jako pomyślny wynik podstawowego testu.

Tak jak weryfikator fazy 1 trzyma DTR i RTS w stanie niskim i czeka na port
po wgraniu; `--timeout-ms` domyślnie wynosi 45 s. Polecenie kończy się kodem
1, gdy żaden raport nie przejdzie albo raport z `status=PASS` nie spełni
któregoś sprawdzenia, i kodem 3, gdy raport nie przyjdzie. W Windows uruchom
`.\scripts\jh.ps1` z portem `COM`.

Firmware testowy celowo nie wywołuje `hal_enter_bootloader()`: udane przejście
do trybu pobierania resetuje MCU i wymaga osobnego testu ponownego połączenia
oraz odzyskiwania. Projekt `tests/fixtures/esp32s3_phase3` sprawdza obecność symbolu podczas
kompilacji i linkowania, a sam reset wymaga osobnego testu sprzętowego.

## Pokrycie sprzętowe

Fixture przechodzi na Waveshare ESP32-S3-Zero, razem z dedykowaną pulą timerów,
sprawdzeniami ochrony stosu i przerwaniami GPIO z kontekstem.

Poza tym fixture'em testów sprzętowych wciąż wymagają: I2C w roli układu
podrzędnego, PWM i PWM_FREQ, RMT/RGB, PCNT, wejście w tryb pobierania,
celowe wymuszanie błędów stosu i innych usterek oraz odtworzenie informacji
o błędzie zachowanej po restarcie.
