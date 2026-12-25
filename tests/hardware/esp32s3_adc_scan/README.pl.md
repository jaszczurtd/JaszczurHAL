# Test skanu ADC na ESP32-S3

`tests/hardware/esp32s3_adc_scan` sprawdza ciągły skan ADC na Waveshare
ESP32-S3-Zero. Skan pracuje na GPIO3 i GPIO4 z konwersją co 12 µs (400 ramek,
9,6 ms na blok). Sonda sprawdza, że bloki przychodzą po kolei z rosnącym czasem
zakończenia, że najnowsza próbka podąża za GPIO3 między wewnętrznym pull-down i
pull-up zarówno przez `hal_adc_scan_latest()`, jak i przez `hal_adc_read()` bez
pobierania bloków w międzyczasie, że pin spoza skanu czyta 0, gdy skan jest
właścicielem ADC1, że cztery zapisy sektora flash (ostatni sektor partycji NVS,
tutaj nieużywanej) kończą się powodzeniem w czasie skanu (utracone bloki
liczone są z sekwencji), oraz że stop oddaje przetwornik
odczytom jednorazowym, a drugi start działa. Dioda WS2812 na GPIO21 świeci
niebiesko w czasie sprawdzeń, zielono przy PASS i czerwono przy FAIL. Nic nie
trzeba podłączać; oceniana jest geometria pierścienia.

`device_tree.json` opisuje jedyny montaż, `esp32s3-zero`: wejścia skanu
`scanA` (GPIO3) i `scanB` (GPIO4), wejście `unscanned` (GPIO5) poza skanem
oraz diodę WS2812 płytki (GPIO21) jako diodę stanu.

Zbuduj, zmaterializuj artefakty i wgraj przez natywny port USB Serial/JTAG, jak
dla sondy fazy 2:

```bash
scripts/jh esp build --root . \
  --project tests/hardware/esp32s3_adc_scan \
  --assembly esp32s3-zero \
  --name jh_esp32_adc_scan_hardware \
  --clean

scripts/jh esp artifacts --root . \
  --project tests/hardware/esp32s3_adc_scan \
  --assembly esp32s3-zero \
  --name jh_esp32_adc_scan_hardware

scripts/jh esp flash --root . \
  --project tests/hardware/esp32s3_adc_scan \
  --assembly esp32s3-zero \
  --name jh_esp32_adc_scan_hardware \
  --port /dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_SERIAL-if00

scripts/jh fixture verify esp32s3_adc_scan \
  --port /dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_SERIAL-if00
```

Weryfikator przyjmuje tylko raport `status=PASS` ze wszystkimi flagami
sprawdzeń, okresem ramki 24000 ns, co najmniej 20 blokami w oknie 300 ms,
pull-down poniżej 600 i pull-up powyżej 3400 na obu ścieżkach odczytu, pinem
spoza skanu równym 0 i czterema zapisami flash.

Trzyma DTR i RTS w stanie niskim i przez restarty płytki czeka do
`--timeout-ms` (domyślnie 60 s). Gdy żaden raport nie przejdzie, polecenie
kończy się kodem 1 z pierwszym problemem ostatniego raportu, a gdy raport nie
przyjdzie, kodem 3. W Windows uruchom `.\scripts\jh.ps1` z portem `COM`.
