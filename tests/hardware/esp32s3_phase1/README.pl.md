# Sprzętowy test ESP32-S3 - faza 1

`tests/hardware/esp32s3_phase1` sprawdza cały podstawowy proces wyboru układu
docelowego i płytki, kompilowania, wgrywania oraz monitorowania Waveshare
ESP32-S3-Zero SKU 25081. Celowo nie obejmuje API HAL dla GPIO, portu
szeregowego, magistral, sieci ani pamięci masowej; przewidziano je w późniejszych
fazach.

`device_tree.json` opisuje jedyny montaż, `esp32s3-zero`: samą płytkę, bez
zewnętrznego sprzętu. Firmware podaje dokładną, wygenerowaną tożsamość układu
docelowego i płytki, a następnie sprawdza wykryty model chipu, liczbę rdzeni,
fizyczny rozmiar flash, inicjalizację PSRAM oraz fizyczny rozmiar PSRAM z
danymi zapisanymi w rejestrze płytek. Polecenie `jh fixture verify esp32s3_phase1`
bierze układ docelowy i płytkę montażu z `device_tree.json`, wyznacza
oczekiwane wartości na podstawie ich deskryptorów, po czym czeka na cykliczny
raport na natywnym porcie USB Serial/JTAG.

Użyj stabilnej ścieżki `/dev/serial/by-id/`, gdy jest dostępna. Skompiluj i
zwaliduj artefakty za pomocą produkcyjnego skryptu ESP-IDF:

```bash
scripts/jh esp build --root . \
  --project tests/hardware/esp32s3_phase1 \
  --assembly esp32s3-zero \
  --output .build/hardware/esp32s3_phase1 --clean
scripts/jh esp artifacts --root . \
  --project tests/hardware/esp32s3_phase1 \
  --assembly esp32s3-zero \
  --output .build/hardware/esp32s3_phase1
```

Ten sam projekt jest zarejestrowany jako projekt ESP-IDF `jh-vscode`. Ustaw `PORT`
na stabilny alias podłączonej płytki, następnie skompiluj projekt, odśwież
IntelliSense, wgraj firmware i uruchom monitorowanie przez publiczny proces:

```bash
PORT="/dev/serial/by-id/<Espressif-USB-Serial-JTAG-device>"
vscode/entry/jh-vscode config-dump \
  --project tests/hardware/esp32s3_phase1
vscode/entry/jh-vscode build \
  --project tests/hardware/esp32s3_phase1
vscode/entry/jh-vscode refresh-intellisense \
  --project tests/hardware/esp32s3_phase1
vscode/entry/jh-vscode upload \
  --project tests/hardware/esp32s3_phase1 --port "$PORT"
vscode/entry/jh-vscode monitor \
  --project tests/hardware/esp32s3_phase1 --port "$PORT" \
  --lock-policy replace-own
```

Wybrane urządzenie musi mieć VID/PID USB Serial/JTAG zgodne z profilem płytki:
`303a:1001`. Aby przetestować przekazanie wgrywania, pozostaw monitor
uruchomiony i wywołaj tę samą komendę `upload` z drugiego terminala. Wgranie
musi zatrzymać monitor wyłącznie tego projektu, wgrać wszystkie trzy obrazy z
manifestu, zresetować płytkę i umożliwić monitorowi ponowne połączenie.

Zatrzymaj monitor przed uruchomieniem samodzielnego weryfikatora, ponieważ
obie komendy wymagają wyłącznego dostępu do portu szeregowego:

```bash
scripts/jh fixture verify esp32s3_phase1 --root . --assembly esp32s3-zero \
  --port "$PORT"
```

Udany przebieg podaje pierwsze bicie serca `task0` z sekwencją co najmniej
jeden i `status=PASS`. Weryfikator trzyma DTR i RTS w stanie niskim, więc
otwarcie portu nie resetuje płytki, i czeka na port, którego po wgraniu
jeszcze nie ma. `--timeout-ms` (domyślnie 30 s) ogranicza cały przebieg.
W Windows uruchom `.\scripts\jh.ps1` z portem `COM`.

`--report <plik>` zamiast `--port` sprawdza pierwszy raport zapisanego logu
monitora. Polecenie kończy się kodem 1, gdy raport różni się od deskryptorów,
a kodem 3, gdy bicie serca nie przyjdzie w terminie, w logu nie ma raportu
albo nie da się go odczytać.
