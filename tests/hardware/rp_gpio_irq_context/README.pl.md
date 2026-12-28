# Sprzętowy test kontekstu przerwań GPIO na RP

`tests/hardware/rp_gpio_irq_context` sprawdza przerwania GPIO z kontekstem na
fizycznym Pico lub Pico 2. Jeden handler obsługuje kilka pinów i musi rozróżnić
instancje po kontekście, z którym został zarejestrowany - czyli dokładnie to, co
musi zadziałać we wspólnym dispatchu `IO_IRQ_BANK0`.

Test nie wymaga żadnego zworkowania i nie steruje pinem: zbocza powstają z
przełączania wewnętrznego pull-a między dołem a górą, więc jest bezpieczny na
płytce o nieznanym otoczeniu. Na czas pull-downa bufor wejścia pinu jest
wyłączony: wejście RP2350 A2 z pull-downem zostałoby w stanie wysokim (erratum
RP2350-E9). Test używa GP2, GP3, GP4 i GP5.

Plik `device_tree.json` opisuje sprzęt każdego montażu: `pico` dla Pico,
`pico2-arm` i `pico2-riscv` dla Pico 2, `picow` dla Pico W oraz `pico2w` dla
Pico 2 W. Piny sondy to jego węzły wejściowe `ctxA` (GP2), `ctxB` (GP3),
`plain` (GP4) i `swap` (GP5), które między impulsami trzyma wewnętrzny
pull-up. Firmware i weryfikator biorą piny z tego pliku.

Co firmware sprawdza na krzemie:

- dwa piny na wspólnym handlerze trafiają we własny kontekst i przy każdym
  wywołaniu raportują własny numer pinu;
- callback bez kontekstu na trzecim pinie wywołuje się tylko dla tego pinu,
  nadal działa obok nich i nie rusza ich liczników;
- oba rodzaje handlerów podmieniają się na jednym pinie, w obie strony:
  przywrócony handler z kontekstem raportuje ten pin, a zastąpiony callback
  już się nie wywołuje;
- odłączenie zatrzymuje każdy handler i czyści zapisanego właściciela rdzenia.

Skompiluj i wykonaj pierwsze wgranie BOOTSEL:

```sh
vscode/entry/jh-vscode build \
  --project tests/hardware/rp_gpio_irq_context \
  --assembly pico
vscode/entry/jh-vscode upload-uf2 \
  --project tests/hardware/rp_gpio_irq_context \
  --assembly pico
```

Dla innej płytki podaj w `--assembly` klucz jej montażu, także weryfikatorowi.

Uruchom weryfikator z montażem, dla którego zbudowano firmware; piny zgłoszone
dla `ctxA` i `ctxB` porównuje właśnie z tym montażem:

```sh
scripts/jh fixture verify rp_gpio_irq_context --root . \
  --port /dev/serial/by-id/<urządzenie> --assembly pico
```

`--root` wskazuje checkout JaszczurHAL; weryfikator czyta piny z jego
`tests/hardware/rp_gpio_irq_context/device_tree.json`. Na linię wyniku czeka
do 20 s, a `--timeout-ms` zmienia ten czas. Polecenie kończy się kodem 1, gdy
wynik różni się od oczekiwanego, kodem 2 dla nieznanego montażu i kodem 3, gdy
wynik nie przyjdzie w terminie. W Windows uruchom `.\scripts\jh.ps1` z portem
`COM`.

Firmware odpowiada na pojedynczą komendę `T` jedną linią wyniku. `checks` to
liczba wykonanych asercji, `failed` to maska tych, które nie przeszły, a pary
`hits/pin` dla każdej sondy pozwalają odróżnić błąd dispatchu od pinu, do
którego po prostu nie dotarło żadne zbocze. Zostaw piny GP2..GP5 nieobciążone -
cokolwiek trzyma któryś z nich, przebije wewnętrzny pull i sonda zaraportuje dla
niego zero trafień.
