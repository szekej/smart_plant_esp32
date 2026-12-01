# Smart Plant — dokumentacja projektu

## 1. Cel projektu

Smart Plant to prototyp systemu IoT do monitorowania wilgotności gleby i sterowania podlewaniem rośliny. Głównym urządzeniem jest mikrokontroler ESP32. Odczytuje dane z czujnika wilgotności, steruje pompką przez moduł MOSFET i udostępnia panel WWW.

Panel działa lokalnie i jest serwowany bezpośrednio przez ESP32. Do podstawowej obsługi nie jest potrzebny Raspberry Pi ani osobny serwer.

## 2. Zakres funkcjonalny

### Funkcje zaimplementowane

- pomiar wilgotności gleby przez wejście analogowe ESP32;
- przeliczenie odczytu ADC na procent wilgotności;
- ręczne uruchamianie i zatrzymywanie pompki;
- konfiguracja automatycznego podlewania z progami rozpoczęcia i zakończenia;
- cykl podlewania z czasem pracy pompki, czasem wsiąkania i przerwą między cyklami;
- tryb `dry_run`, w którym automat symuluje podlewanie bez fizycznego uruchamiania pompki;
- historia pomiarów do 60 rekordów;
- zapis konfiguracji i historii w pamięci nieulotnej;
- własny punkt dostępowy Wi-Fi ESP32;
- połączenie z routerem lub hotspotem telefonu;
- synchronizacja czasu;
- obsługa kolejki powiadomień Telegram;
- panel WWW z zakładkami: Dashboard, Historia i Ustawienia.

### Poza zakresem potwierdzonego stanu

Dokumentacja nie zakłada istnienia zewnętrznego backendu, zdalnej bazy danych, OTA ani nieograniczonego archiwum pomiarów. Są to możliwe kierunki rozwoju, a nie funkcje potwierdzone w obecnej wersji.

## 3. Architektura systemu

```text
                  ┌──────────────────────────┐
                  │        Panel WWW         │
                  │ Dashboard / Historia /   │
                  │ Ustawienia               │
                  └────────────┬─────────────┘
                               │ HTTP / JSON
                               ▼
┌─────────────────────────────────────────────────────────┐
│                          ESP32                          │
│                                                         │
│  ┌──────────┐   ┌──────────┐   ┌─────────────────────┐  │
│  │ Czujnik  │──▶│ Logika   │──▶│ Historia pomiarów   │  │
│  │ GPIO34   │   │ systemu  │   │ do 60 rekordów      │  │
│  └──────────┘   └────┬─────┘   └─────────────────────┘  │
│                     │                                   │
│                     ▼                                   │
│                ┌──────────┐                              │
│                │ Watering │──▶ GPIO25                   │
│                └──────────┘       │                      │
│                                   ▼                      │
│                              MOSFET / pompka             │
│                                                         │
│       Wi-Fi AP/STA  │  NVS  │  synchronizacja czasu     │
└───────────────┬───────────────────────────┬─────────────┘
                │                           │
          Router / hotspot             Telegram Bot
```

ESP32 pełni jednocześnie rolę kontrolera sprzętu, hosta serwera HTTP, punktu dostępowego Wi-Fi oraz urządzenia zapisującego konfigurację i historię. Panel komunikuje się z firmware przez lokalne endpointy HTTP, a dane są przesyłane w formacie JSON.

## 4. Sprzęt

### 4.1. Główne elementy

| Element | Rola |
|---|---|
| ESP32 Dev Module / ESP-WROOM-32 | Sterowanie, Wi-Fi i serwer WWW |
| Pojemnościowy czujnik wilgotności gleby | Analogowy pomiar wilgotności |
| Moduł MOSFET HW-517 | Załączanie pompki sygnałem GPIO |
| Pompka 5 V | Nawadnianie rośliny |
| Zasilanie 5 V | Zasilanie układu zgodnie z wymaganiami elementów |

### 4.2. Połączenia

| Sygnał / element | Połączenie |
|---|---|
| Wyjście analogowe czujnika | ESP32 GPIO34 |
| Sygnał sterujący modułem MOSFET | ESP32 GPIO25 |
| Masa ESP32 | Wspólna masa z modułem sterującym |
| Pompka | Wyjście obciążenia modułu HW-517 |
| Zasilanie pompki | Osobne źródło 5 V podłączone do wejścia zasilania modułu |

Pompka jest zasilana przez moduł MOSFET, a nie bezpośrednio z pinu ESP32. GPIO25 dostarcza sygnał sterujący — nie zasila silnika.

**Uwaga:** przed zmianą okablowania należy sprawdzić oznaczenia konkretnej wersji modułu HW-517. Nie wolno podłączać pompki bezpośrednio do GPIO. Zasilacz musi zapewniać prąd odpowiedni dla silnika.

### 4.3. Piny używane przez firmware

| GPIO | Funkcja |
|---|---|
| GPIO34 | Analogowy odczyt czujnika wilgotności |
| GPIO25 | Sterowanie pompką przez MOSFET |

## 5. Oprogramowanie

### 5.1. Środowisko

- Mikrokontroler: ESP32.
- Framework: ESP-IDF 6.1.0.
- Firmware: C.
- Interfejs użytkownika: HTML, CSS i JavaScript.
- Serwer HTTP: serwer wbudowany w ESP-IDF.
- Pamięć konfiguracji i danych: NVS (Non-Volatile Storage).
- Komunikacja panelu z firmware: HTTP i JSON.

Projekt jest rozwijany w Visual Studio Code z rozszerzeniem ESP-IDF.

### 5.2. Podział na moduły

| Moduł | Odpowiedzialność |
|---|---|
| `main` | Inicjalizacja i uruchomienie systemu |
| `sensor` | Odczyt ADC i wyznaczanie wilgotności |
| `pump` | Niskopoziomowe sterowanie wyjściem pompki |
| `watering` | Logika automatycznego podlewania, progi i stany cyklu |
| `history` | Gromadzenie i odtwarzanie historii pomiarów |
| `wifi` | Tryby AP/STA, połączenie z siecią i konfiguracja |
| `webserver` | Serwer HTTP, panel WWW i API |
| `telegram` | Kolejka i wysyłanie powiadomień |

Tabela opisuje odpowiedzialność modułów. Szczegółowe sygnatury funkcji, struktury i zależności należy sprawdzać w aktualnych plikach źródłowych i nagłówkowych.

### 5.3. Panel WWW

Panel składa się z trzech zakładek:

**Dashboard**
- aktualna wilgotność gleby;
- status pompki;
- ręczne uruchamianie i zatrzymywanie pompki;
- konfiguracja automatycznego podlewania;
- status automatyki, w tym informacja o `dry_run`.

**Historia**
- wykres zapisanych pomiarów wilgotności;
- liczba dostępnych rekordów;
- czyszczenie historii.

**Ustawienia**
- konfiguracja połączenia z domowym routerem;
- konfiguracja połączenia z hotspotem telefonu.

Przełączanie zakładek odbywa się po stronie przeglądarki. Dane są pobierane z API niezależnie od aktualnie wyświetlanej zakładki.

### 5.4. Częstotliwość odświeżania

| Dane | Interwał |
|---|---:|
| Aktualna wilgotność | 2 s |
| Status podlewania | 2 s |
| Historia pomiarów | 10 s |
| Synchronizacja czasu | 1 h |

Wykres historii jest ponownie rysowany po otwarciu zakładki, aby uwzględnić rozmiar widocznego obszaru.

## 6. Pomiar i kalibracja wilgotności

Czujnik przekazuje sygnał analogowy do GPIO34. Firmware odczytuje wartość ADC i przelicza ją na procent wilgotności na podstawie kalibracji.

Wartości uzyskane podczas testów:

| Warunki testu | Odczyt ADC |
|---|---:|
| Powietrze | ok. 3250 |
| Sucha gleba | ok. 3150 |
| Mokra gleba | ok. 2500 |
| Dłoń przy czujniku | ok. 1057 |

Są to wartości orientacyjne dla używanego egzemplarza czujnika i warunków testowych. Nie stanowią uniwersalnej charakterystyki. Kalibrację należy powtórzyć po zmianie czujnika, zasilania lub sposobu montażu.

Wartość procentowa jest wynikiem przeliczenia odczytu ADC. Nie jest bezpośrednim pomiarem objętościowej zawartości wody w glebie.

## 7. Automatyczne podlewanie

Logika automatycznego podlewania korzysta z dwóch progów:

- `start_threshold` — poziom wilgotności, poniżej którego może rozpocząć się cykl;
- `stop_threshold` — poziom docelowy wykorzystywany do zakończenia podlewania.

Dwa osobne progi tworzą histerezę. Ogranicza to częste przełączanie automatyki przy niewielkich wahaniach odczytu wokół jednej wartości.

### 7.1. Parametry cyklu

| Etap | Czas |
|---|---:|
| Podlewanie | 3000 ms |
| Wsiąkanie | 30000 ms |
| Przerwa między cyklami (cooldown) | 300000 ms |

Czas podlewania ogranicza pojedyncze uruchomienie pompki. Czas wsiąkania pozwala wodzie dotrzeć do gleby i stabilizuje warunki przed kolejną oceną. Cooldown ogranicza częstotliwość kolejnych cykli.

### 7.2. Tryb `dry_run`

W trybie `dry_run` logika automatycznego podlewania działa, ale pompka nie jest fizycznie uruchamiana. System może wykryć warunek rozpoczęcia cyklu i zarejestrować, że podlewanie zostałoby wykonane.

Tryb służy do testowania progów i zachowania automatyki bez ryzyka zalania rośliny. Stan `dry_run` jest przekazywany przez backend do interfejsu — frontend nie powinien zakładać jego wartości na stałe.

Przed testem z wodą należy potwierdzić aktualny stan `dry_run` i sprawdzić możliwość ręcznego zatrzymania pompki.

## 8. Wi-Fi i dostęp do panelu

ESP32 uruchamia własny punkt dostępowy SoftAP i może jednocześnie łączyć się z inną siecią jako klient Wi-Fi (STA).

### 8.1. Punkt dostępowy ESP32

| Parametr | Wartość |
|---|---|
| SSID | `SmartPlant` |
| Hasło | `SmartPlant123` |
| Adres panelu | `http://192.168.4.1` |

Aby otworzyć panel:
1. Połącz komputer lub telefon z siecią `SmartPlant`.
2. Otwórz przeglądarkę.
3. Przejdź pod adres `http://192.168.4.1`.

Podane dane są wartościami używanymi w aktualnej konfiguracji prototypu. Przed szerszym udostępnieniem urządzenia należy zmienić hasło.

### 8.2. Router i hotspot

W zakładce Ustawienia można skonfigurować dane domowego routera lub hotspotu telefonu. ESP32 próbuje połączyć się z wybraną siecią, a własny punkt dostępowy zapewnia lokalną drogę dostępu do panelu.

Konfiguracja Wi-Fi jest zapisywana w NVS, dzięki czemu nie trzeba wprowadzać jej po każdym restarcie urządzenia.

Po zmianie ustawień należy sprawdzić status połączenia w logach. Dostęp do Internetu jest wymagany przez funkcje zewnętrzne, takie jak wysyłanie wiadomości Telegram.

## 9. API HTTP

Panel komunikuje się z firmware przez endpointy HTTP. Poniższa tabela opisuje ścieżki wykorzystywane przez aktualny frontend i ich przeznaczenie.

| Endpoint | Zastosowanie |
|---|---|
| `GET /api/moisture` | Pobranie aktualnego pomiaru wilgotności |
| `GET /api/history` | Pobranie historii pomiarów |
| `/api/history/clear` | Wyczyszczenie historii |
| `/api/pump/start` | Ręczne uruchomienie pompki |
| `/api/pump/stop` | Zatrzymanie pompki |
| `/api/watering/status` | Pobranie statusu automatycznego podlewania |
| `/api/watering/config` | Odczyt lub zapis konfiguracji podlewania |
| `/api/wifi/config` | Odczyt lub zapis konfiguracji Wi-Fi |
| `/api/time/sync` | Uruchomienie synchronizacji czasu |

Dokładne metody HTTP, wymagane pola JSON, kody odpowiedzi i walidację należy odczytywać z implementacji handlerów w `webserver.c`. Sama ścieżka nie określa pełnego kontraktu API.

**Ważne przy zmianach:** konfiguracja serwera HTTP zawiera limit `config.max_uri_handlers = 13`. Przy dodawaniu lub usuwaniu endpointów trzeba sprawdzić limit i rejestrację wszystkich handlerów. Nie należy zmieniać tej wartości bez sprawdzenia aktualnej liczby rejestracji.

## 10. Historia i synchronizacja czasu

Historia przechowuje maksymalnie 60 rekordów pomiarowych. Dane są zapisywane w pamięci nieulotnej i odtwarzane po ponownym uruchomieniu urządzenia.

Do poprawnego oznaczania rekordów wymagany jest zsynchronizowany czas. Jeśli czas nie jest jeszcze poprawny, firmware może odłożyć zapis wymagający prawidłowego znacznika czasu do momentu synchronizacji.

Historia jest prezentowana w panelu jako wykres. Jej wyczyszczenie usuwa zapisane rekordy zgodnie z implementacją modułu historii.

## 11. Powiadomienia Telegram

Moduł Telegram obsługuje powiadomienia generowane przez system, między innymi dotyczące niskiego poziomu wilgotności i zdarzeń związanych z podlewaniem.

Wiadomości są umieszczane w kolejce. Wysyłanie wymaga działającego połączenia z Internetem — samo połączenie z lokalnym punktem dostępowym ESP32 nie zapewnia dostępu do Telegrama.

Token bota i identyfikatory odbiorców są danymi konfiguracyjnymi, które należy chronić. Nie należy umieszczać tokenu w dokumentacji ani commitować go do publicznego repozytorium.

## 12. Uruchomienie projektu

### 12.1. Wymagania

- płytka ESP32 Dev Module;
- ESP-IDF 6.1.0;
- Visual Studio Code z rozszerzeniem ESP-IDF lub terminal skonfigurowany dla ESP-IDF;
- przewód USB do programowania;
- podłączony czujnik i układ sterowania pompką.

### 12.2. Budowanie i wgrywanie firmware

Otwórz katalog projektu:

```text
C:\Users\spam0\Desktop\smart_plant_esp32
```

W terminalu ESP-IDF wykonaj:

```bash
idf.py set-target esp32
idf.py build
idf.py -p COMx flash
idf.py -p COMx monitor
```

Zastąp `COMx` portem szeregowym przypisanym do płytki.

- `set-target esp32` wybiera docelowy układ.
- `build` kompiluje firmware.
- `flash` wgrywa program do ESP32.
- `monitor` wyświetla logi urządzenia.

Jeżeli target jest już poprawnie ustawiony, nie trzeba wykonywać `set-target` przy każdym kolejnym wgrywaniu.

### 12.3. Pierwsze uruchomienie

1. Podłącz ESP32 przez USB.
2. Uruchom monitor portu szeregowego z prędkością 115200 baud.
3. Sprawdź logi inicjalizacji sensora, pompki, historii, Wi-Fi i serwera HTTP.
4. Połącz komputer lub telefon z siecią `SmartPlant`.
5. Otwórz `http://192.168.4.1`.
6. Sprawdź aktualny odczyt wilgotności.
7. Skonfiguruj router lub hotspot w zakładce Ustawienia.
8. Przetestuj ręczne sterowanie pompką, z przygotowanym i zabezpieczonym układem wodnym.
9. Zweryfikuj automat najpierw w trybie `dry_run`.

## 13. Diagnostyka

| Objaw | Co sprawdzić |
|---|---|
| Panel nie otwiera się | Połączenie z `SmartPlant`, adres `192.168.4.1`, log startu serwera HTTP |
| Brak lub stały odczyt wilgotności | Przewody czujnika, GPIO34, zasilanie i kalibrację ADC |
| Pompka nie reaguje | Zasilanie pompki, wspólną masę, GPIO25, wejście sterujące i obciążenie modułu MOSFET |
| Automat nie uruchamia pompki | `enabled`, progi, stan cyklu i `dry_run` |
| Telegram nie wysyła wiadomości | Połączenie STA z Internetem, konfigurację bota i logi kolejki |
| Historia nie ma poprawnych dat | Synchronizację czasu i dostęp do sieci |
| Historia nie zachowuje danych | Inicjalizację NVS, logi modułu historii i dostępne miejsce w pamięci |
| Panel pokazuje nieaktualne dane | Odpowiedź endpointu API, błędy HTTP i konsolę przeglądarki |

## 14. Bezpieczeństwo i ograniczenia

- Hasło punktu dostępowego prototypu należy zmienić przed szerszym udostępnieniem urządzenia.
- Panel HTTP nie powinien być wystawiany bezpośrednio do publicznego Internetu.
- Token Telegram jest sekretem i nie może trafić do publicznego repozytorium.
- Pompka musi być zasilana przez odpowiedni stopień wykonawczy, a nie bezpośrednio z GPIO.
- Tryb `dry_run` jest zalecany do testowania automatyki przed uruchomieniem podlewania.
- Odczyt wilgotności zależy od czujnika, rodzaju gleby, jego położenia i kalibracji.
- Historia ma ograniczoną pojemność — do 60 rekordów.
- Utrata Internetu ogranicza funkcje zewnętrzne, takie jak Telegram, ale nie musi uniemożliwiać lokalnego dostępu do panelu przez SoftAP.

## 15. Możliwe kierunki rozwoju

Poniższe elementy nie są traktowane jako funkcje bieżącej wersji:

- rozbudowa historii i eksport danych;
- powiadomienia o stanie urządzenia i błędach czujnika;
- dopracowanie progów na podstawie długoterminowych pomiarów;
- poprawa zabezpieczeń panelu i zarządzania sekretami;
- aktualizacja firmware przez OTA;
- obudowa i docelowe, autonomiczne zasilanie urządzenia.

## 16. Skrót parametrów

| Parametr | Wartość |
|---|---|
| Mikrokontroler | ESP32 |
| Framework | ESP-IDF 6.1.0 |
| Czujnik | Pojemnościowy, analogowy |
| Pin czujnika | GPIO34 |
| Pin sterowania pompką | GPIO25 |
| Sterownik pompki | MOSFET HW-517 |
| Zasilanie pompki | 5 V |
| Prędkość monitora szeregowego | 115200 baud |
| SSID SoftAP | `SmartPlant` |
| Adres panelu | `http://192.168.4.1` |
| Maksymalna liczba rekordów historii | 60 |
| Odświeżanie wilgotności | 2 s |
| Odświeżanie statusu podlewania | 2 s |
| Odświeżanie historii | 10 s |
| Czas podlewania w cyklu | 3 s |
| Czas wsiąkania | 30 s |
| Cooldown | 300 s |
