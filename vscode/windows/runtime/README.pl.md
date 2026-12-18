# Środowisko wykonawcze Windows

Publiczny interfejs CLI jest wspólny z Linuksem i udostępniany przez `entry/`.

`entry/jh-vscode.cmd` uruchamia natywne polecenie `jh vscode` przez
`scripts\jh.ps1 -ManagedEnvironment`, który wczytuje narzędzia hosta zapisane
przez `runmefirst.ps1`. Skrypt uruchamiający dla Uniksa uruchamia to samo
polecenie. Buildy firmware korzystają z narzędzi
zapisanych podczas przygotowania środowiska, używają utrzymywanego przez
środowisko katalogu głównego CMake o krótkiej ścieżce oraz zachowują lokalne
artefakty projektu i zmodyfikowaną bazę poleceń kompilacji. Natywne `jh` wykrywa porty COM, w tym `COM10+`, i sprawdza ich VID, PID,
numer seryjny, producenta, produkt, interfejs, lokalizację, HWID i opis.
W przypadku sterownika Windows `usbser` odczytuje nazwę produktu USB
z nadrzędnego urządzenia PnP. Gdy Windows nie udostępnia
producenta, minimalny zestaw pozwalający potwierdzić tożsamość obejmuje dokładną
nazwę produktu oraz zgodne, skonfigurowane wartości VID i PID.

Stale działające monitory zapisują znacznik z numerem wersji w katalogu
tymczasowym użytkownika i używają osobnego dla każdego portu pliku
sygnalizującego zwolnienie jako uzgodnionego kanału sterowania. Przed awaryjnym
zakończeniem system sprawdza, czy PID nie został użyty ponownie, oraz weryfikuje
czas uruchomienia procesu.

Do blokad buildu służą blokady plików `LockFileEx` i nazwane mutexy, więc
Windows zwalnia je po zakończeniu procesu. Diagnostyka zajętego portu traktuje odmowę dostępu w
Windows jako błąd blokady i podaje zweryfikowany PID ze znacznika monitora, gdy
system nie potrafi wskazać właściciela portu COM.

Wykrywanie BOOTSEL pobiera listę katalogów głównych dysków za pomocą
`GetLogicalDrives`, odczytuje etykietę i system plików przez
`GetVolumeInformationW`, a identyfikator GUID woluminu ustala przez
`GetVolumeNameForVolumeMountPointW`. Kandydatami są wyłącznie woluminy FAT lub
FAT32 oznaczone `RPI-RP2`, `RP2350` albo `RPI-RP2350`. Przed resetem
`jh bootsel upload` zapamiętuje ich identyfikatory GUID. Odmawia
automatycznego wgrania, gdy pojawi się więcej niż jeden nowy kandydat.
`--bootsel-volume` lub ustawienie `bootselVolume` w lokalnej konfiguracji
użytkownika pozwala jawnie wybrać jeden sprawdzony katalog dysku albo GUID.

Przed otwarciem urządzenia docelowego mechanizm wgrywania UF2 sprawdza liczby
magiczne bloków, rozmiary danych, kompletność sekwencji, poprawność grupowania
według rodziny, blok
`absolute-ignore` RP2350 oraz scalone obrazy OTA, których globalna sekwencja
obejmuje identyfikatory wielu rodzin. `jh` otwiera plik na wskazanym woluminie przez jego GUID i sprawdza
numer seryjny woluminu na otwartym uchwycie. Wysyła bajty odczytane
do walidacji, sprawdza każdy zapis, wywołuje `FlushFileBuffers` i zamyka
uchwyt. Błąd zapisu, opróżnienia bufora lub zamknięcia kończy wgrywanie
błędem.

`jh-vscode debug-tools` odnajduje też utrzymywane przez
projekt narzędzia GNU Arm GDB i OpenOCD oraz skrypty targetów OpenOCD dla
CMSIS-DAP/ST-Link. Rzeczywista sesja debugowania Cortex nadal wymaga osobno
podłączonej sondy SWD.
