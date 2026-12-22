# Event Correlation — korelacja podobnych zdarzeń bezpieczeństwa

Projekt C++17 zawiera wspólny moduł `common`, powtarzalny generator danych
i pełny sekwencyjny algorytm referencyjny. OpenMP, MPI i OpenCL są
opcjonalnymi backendami wykrywanymi podczas konfiguracji CMake.

Wyniki i wnioski: [raport](reports/raport.md). Dokumenty projektu: [CAPSULE.md](CAPSULE.md) opisuje zakres i decyzje techniczne,
[AGENTS.md](AGENTS.md) — zasady pracy, a [TASKS.md](TASKS.md) — zadania,
właścicieli i statusy. Wymagania źródłowe znajdują się w
[project_design.docx](project_design.docx).


## Budowanie i uruchomienie

Wymagane: kompilator MinGW obsługujący C++17, CMake >= 3.16 i Ninja.
Programy `g++`, `cmake` i `ninja` muszą być dostępne w `PATH`.

1. Otwórz folder projektu w VS Code.
2. Wybierz **Terminal → New Terminal**. Z menu obok przycisku `+` wybierz
   **Command Prompt (CMD)**. Polecenia wykonuj w głównym folderze projektu,
   w którym znajduje się `CMakeLists.txt`.
3. Przy pierwszym budowaniu skonfiguruj projekt:

```cmd
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
```

4. Skompiluj projekt. Powtarzaj to polecenie po zmianach w kodzie:

```cmd
cmake --build build
```

5. Sprawdź, czy testy przechodzą:

```cmd
ctest --test-dir build --output-on-failure
```

6. Wygeneruj przykładowe dane. Polecenie utworzy lub nadpisze dwa pliki CSV:

```cmd
if not exist data mkdir data
build\generate_events.exe --history data\history.csv --queries data\queries.csv --count 1000 --query-count 10 --features 4 --seed 1337
```

7. Uruchom wyszukiwanie pięciu najbardziej podobnych zdarzeń dla każdego zapytania:

```cmd
build\main.exe --backend sequential --history data\history.csv --queries data\queries.csv --mode top-k --k 5
```

Aby zapisać wynik do pliku, dodaj na końcu polecenia `> data\results.csv`:

```cmd
build\main.exe --backend sequential --history data\history.csv --queries data\queries.csv --mode top-k --k 5 > data\results.csv
```

Możesz też wyszukać wszystkie zdarzenia z podobieństwem co najmniej `0.8`
w oknie ostatnich 3600 sekund:

```cmd
build\main.exe --backend sequential --history data\history.csv --queries data\queries.csv --mode threshold --threshold 0.8 --window 3600
```

`--help` wypisuje parametry. Wyniki wyszukiwania to CSV na standardowym wyjściu;
błędy trafiają na stderr, a kod zakończenia przy błędzie wynosi 1.
Generator wymaga istniejących katalogów docelowych; pliki historii i zapytań
muszą być różne. Domyślne ścieżki obu programów to `history.csv` i `queries.csv`
w bieżącym katalogu. W przykładzie powyżej ścieżki do `data/` podano jawnie.

## Dane z etykietami serii

`generate_events --labels PLIK` włącza osobny scenariusz: serie powiązanych
zdarzeń ukryte w tle. Bez `--labels` wyjście generatora jest takie jak dotąd.

```cmd
build\generate_events.exe --history data\history.csv --queries data\queries.csv --labels data\labels.csv --count 20000 --query-count 200
```

| Opcja (wymaga `--labels`) | Domyślnie | Znaczenie |
| --- | --- | --- |
| `--series` | 20 | Liczba serii |
| `--series-length` | 20 | Liczba zdarzeń w każdej serii |
| `--series-duration` | 600 | Maksymalny odstęp w sekundach między zdarzeniami serii |
| `--related-queries` | 0.5 | Udział zapytań pochodzących z serii (zaokrąglony do całych zapytań) |
| `--field-change` | 0.15 | Prawdopodobieństwo zmiany każdego pola kategorycznego na inną wartość |
| `--feature-noise` | 0.1 | Maksymalne odchylenie cechy od środka profilu |

Scenariusz to jedna oś czasu z `count + query-count` zdarzeniami (ID i czasy
rosną razem). Każda seria ma własne urządzenie, konto, źródło, cel, środek cech
i cztery etapy operacji. Tło pochodzi z 256 powracających profili korzystających
z tych samych pul wartości; około 5% tła to rutynowa praca tego samego
użytkownika i hosta co w serii (inny cel i przesunięte cechy) — trudne przypadki
negatywne. `--field-change` i `--feature-noise` dotyczą serii i tła. Zapytania są
wybierane z tej samej osi czasu, więc historia zawiera też zdarzenia późniejsze
niż zapytanie (odfiltruje je okno czasu). Zapytanie z serii w miarę możliwości
nie jest jej pierwszym zdarzeniem.

Plik etykiet ma nagłówek `event_id,series_id` i wiersz dla każdego zdarzenia
historii i każdego zapytania; `0` oznacza tło, serie mają numery od 1:

```csv
event_id,series_id
1,0
2,0
3,7
```

Etykiety nie trafiają do CSV zdarzeń. Trafne dla zapytania są zdarzenia historii
z tej samej niezerowej serii, które spełniają okno czasu (`e.id != q.id`, nie
później niż zapytanie, w oknie); zapytanie z tła nie ma trafnych zdarzeń.
W C++ służą do tego `generate_labeled_dataset`, `relevant_events`,
`write_labels_csv` i `read_labels_csv` z `correlation/generator.hpp`.

Konfiguracja, której nie da się zrealizować (udziały poza `[0,1]`, serie
niemieszczące się na osi czasu, niemożliwy udział zapytań), kończy się błędem.
Przy małym `--count` trzeba zmniejszyć `--series` lub `--series-length`;
przy bardzo gęstym upakowaniu (krótkie `--series-duration`, dużo serii) wolne
miejsca mogą być zbyt rozproszone i generator też zgłosi błąd.

## Pomiary (cztery wersje, opóźnienia, jakość, pamięć)

| Program | Co mierzy |
| --- | --- |
| `benchmark` | Czas całego zbioru zapytań: `sequential`, `openmp`, `mpi`, `opencl`; zapytania/s i pamięć |
| `latency` | Opóźnienie pojedynczych zapytań (mediana, P95, P99) |
| `quality` | Precision/recall na danych z etykietami serii |

Każdy zapisuje surowy CSV (`--output`) i `<output>.meta.txt` z konfiguracją;
`--note` dopisuje opis sprzętu. `--help` wypisuje wszystkie opcje.

Windows (PowerShell; MPI wymaga MS-MPI i `& $mpiExec -n 4` jak niżej):

```powershell
.\build\benchmark.exe --history 200000 --queries 2000 --threads 1,2,4,6,8,12 --repeats 7 --output openmp.csv --note "CPU, system"
.\build\benchmark.exe --backends sequential,opencl --cl-history-tile 4096,65536 --cl-work-group 64,256 --output opencl.csv
.\build\latency.exe --backends sequential,openmp,opencl --threads 1 --samples 1000 --output latency.csv
.\build\quality.exe --count 20000 --query-count 200 --seeds 1337,1338,1339 --output quality.csv
python benchmarks\plot_results.py --prefix wykresy openmp.csv opencl.csv latency.csv quality.csv
```

Linux / WSL z Open MPI (każda liczba procesów to osobne uruchomienie i plik):

```sh
for p in 1 2 4 6; do
  mpiexec -n $p ./build-mpi/benchmark --backends sequential,mpi --history 200000 --queries 2000 --output mpi_$p.csv
done
mpiexec -n 4 ./build-mpi/latency --backends mpi --samples 1000 --output latency_mpi.csv
python3 benchmarks/plot_results.py --prefix wykresy mpi_1.csv mpi_2.csv mpi_4.csv mpi_6.csv latency_mpi.csv
```

### Powtórzenie eksperymentów z raportu

Zamknij inne programy. Skrypt pomija wersje, których nie ma w danym buildzie; na
Windowsie uruchom go w Git Bash (OpenCL), a w Linuksie lub WSL z Open MPI. Cały zestaw
trwa ok. 15 minut w każdym środowisku.

```sh
bash benchmarks/run_experiments.sh build benchmarks/results/t14/windows "CPU, GPU, system"
bash benchmarks/run_experiments.sh build-mpi benchmarks/results/t14/wsl "CPU, system"
bash benchmarks/mpi_balance.sh build-mpi benchmarks/results/t14/wsl/mpi_balance.csv
bash benchmarks/full_time.sh build benchmarks/results/t14/windows/full_time.csv
bash benchmarks/full_time.sh build-mpi benchmarks/results/t14/wsl/full_time.csv
bash benchmarks/plot_experiments.sh benchmarks/results/t14
```

`full_time.sh` mierzy pełny czas: każde powtórzenie to osobne uruchomienie `main`
z odczytem plików z dysku. `run_experiments.sh` używa `--parse-once 1`, więc jego
`total_s` zawiera odczyt CSV zmierzony tylko raz na plik wyników.

Ostatnie polecenie tworzy z surowych plików [tabele](benchmarks/results/t14/summary.md)
i wykresy w `benchmarks/results/t14/plots/`.

### Zasady `benchmark`

Opcje `--history`, `--queries`, `--features`, `--seed` (1337), `--mode`, `--k`,
`--threshold`, `--window`, `--threads`, `--repeats` (min. 5), `--warmup` (min. 1).
Dodatkowo:

- `--backends sequential,openmp,mpi,opencl` — domyślnie `sequential` i `openmp`
  (jeśli zbudowany). Niedostępna implementacja z listy kończy program błędem.
- `--verify 0` — bez referencji (do pomiaru pamięci); `equal_to_reference` jest puste.
  Domyślnie `1`: każdy wynik jest porównywany z referencją co do bitu.
- `--cl-query-tile`, `--cl-history-tile`, `--cl-work-group` przyjmują listy po
  przecinku; każda kombinacja to osobna konfiguracja (0 = automatycznie).
- `--parse-once 1` — CSV jest parsowany raz, a `read_s` powtarza ten jeden pomiar.
  Domyślnie (`0`) parsowanie poprzedza każdy pomiar. Przerwa na CPU pozwala GPU
  obniżyć taktowanie, co wydłuża następny pomiar OpenCL; do pracy ciągłej GPU
  użyj tej opcji z samym `--backends opencl`.
- Kolejność jest przeplatana (pętla po powtórzeniach na zewnątrz).

MPI: dane generuje, mierzy i zapisuje tylko ranga 0; referencję liczy też tylko
ona, a pozostałe rangi w tym czasie śpią, żeby nie zajmować rdzeni. MPI jest
inicjalizowane wyłącznie, gdy `--backends` zawiera `mpi`; uruchomienie przez
`mpiexec -n >1` bez `mpi` kończy się błędem zamiast powstania kopii programu.
`openmp` razem z `mpi` wymaga jednego procesu; w Open MPI dodaj wtedy
`--bind-to none`, bo inaczej wątki mogą zostać przypięte do jednego rdzenia.

### Kolumny `benchmark`

| Kolumna | Zakres |
| --- | --- |
| `threads`, `processes` | Wątki OpenMP i procesy MPI (1 tam, gdzie nie dotyczą) |
| `read_s` | Parsowanie historii i zapytań z tekstu CSV (w pamięci, bez dysku) |
| `core_s` | Jedno wywołanie backendu dla wszystkich zapytań, z jego walidacją O(N). MPI: dystrybucja, obliczenia i scalanie (bez `MPI_Init`). OpenCL: pakowanie, transfery, kernele i końcowy wybór (bez `setup_s`) |
| `validate_s` | `validate_batch` osobno (już wliczone w `core_s`) |
| `write_s` | Zapis wszystkich dopasowań jako CSV (w pamięci) |
| `total_s` | `read_s + core_s + write_s`, dla OpenCL także `+ setup_s` (rzeczywisty przebieg płaci ten koszt raz) |
| `setup_s` | OpenCL: kontekst i kompilacja kerneli, raz na konfigurację (powtórzone w wierszach); poza rozgrzewką. Sterownik może buforować kompilację, więc kolejne konfiguracje bywają tańsze |
| `pack_s`, `upload_s`, `kernel_s`, `download_s`, `select_s` | Części `core_s` z `OpenClStats` (puste poza OpenCL; nie sumują się do całego `core_s`) |
| `query_tile`, `history_tile`, `work_group`, `device_bytes` | Użyte kafle, zadana grupa robocza (0 = wybór sterownika) i suma buforów na urządzeniu |
| `queries_per_s` | `queries / core_s` |
| `peak_memory_bytes` | Szczytowa pamięć rezydentna od startu procesu; w wierszach MPI suma po rangach |
| `peak_memory_max_rank_bytes` | Największa wartość jednej rangi (poza MPI taka jak wyżej) |

**Pamięć** to szczytowy zbiór roboczy (Windows) lub `VmHWM` (Linux). Jest
monotoniczna dla całego procesu i obejmuje dane, tekst CSV, biblioteki i sterownik,
a przy `--verify 1` także referencję. Porównywalny pomiar to osobne uruchomienie
jednej konfiguracji z `--verify 0`; tylko z takich plików powstaje wykres pamięci:

```powershell
foreach ($h in 50000,100000,200000) { .\build\benchmark.exe --backends sequential --verify 0 --history $h --output mem_seq_$h.csv }
```

### `latency`

Każde zapytanie jest osobnym wywołaniem (wsad 1), po `--warmup` zapytaniach
rozgrzewki; `--samples` domyślnie 1000, minimum 100. Kolejność konfiguracji jest
losowana dla każdego zapytania. Zakres `scope`:

- `call` — ta sama funkcja backendu co w programie, z walidacją O(N) w każdym
  wywołaniu; MPI rozsyła historię, a OpenCL wysyła ją na urządzenie za każdym razem
  (bez `setup_s`). OpenMP dzieli zapytania, więc przy jednym zapytaniu nie przyspiesza.
- `core` — samo `search_unchecked` (tylko sekwencyjna).

Surowy CSV: `backend,threads,processes,scope,sample,query_id,latency_s`.
`<output>.summary.csv`: `backend,threads,processes,scope,history,samples,median_s,`
`p95_s,p99_s,min_s,max_s,percentile_method,setup_s,equal_to_reference`.
Percentyl liczony metodą **nearest-rank**: próbka o randze `ceil(p/100*n)`;
mediana to P50 tą samą metodą.

### `quality`

Dane z `generate_labeled_dataset` (opcje scenariusza jak w `generate_events`),
wyniki z referencji (pozostałe wersje dają te same). Jeden wiersz na seed i
każdy próg z `--thresholds` oraz każde `k` z `--k`, przy jednym `--window`:
`seed,history,queries,window,mode,k,threshold,tp,retrieved,relevant,precision,`
`recall,f1,macro_recall,queries_without_results,queries_without_relevant`.

Liczby są mikrouśrednione po wszystkich zapytaniach, także z tła:
`precision = tp/retrieved`, `recall = tp/relevant`. Gdy mianownik jest zerem,
wartość jest nieokreślona i pole CSV jest puste (nie 0 ani 1). `f1` jest puste,
gdy brak precision lub recall, a 0, gdy oba są zerami. `macro_recall` to średni
recall zapytań mających trafne zdarzenia (puste, gdy takich nie ma).

### Wykresy

`plot_results.py --prefix P plik.csv ...` (tylko `matplotlib`) rozpoznaje pliki po
nagłówku i rysuje: S(p), E(p) OpenMP i lokalnego MPI (baza T(1) tej samej wersji
oraz sekwencyjna), porównanie median z min–max, kafle i podział czasu OpenCL,
pamięć, medianę i P95 opóźnień oraz jakość. Pliki są łączone, więc podawaj tylko
pomiary z jednego komputera i środowiska. Dla GPU nie liczy się efektywności.
Starszy `plot_speedup.py plik.csv` (OpenMP, tabela i `_summary.csv`) nadal działa.
Surowe wyniki są w `benchmarks/results/`; uruchomienie na jednym komputerze nie
mówi nic o skalowalności klastra.

## Wybór implementacji wyszukiwania

Wyszukiwanie uruchamia się jednym programem `main.exe`. Parametr
`--backend` wybiera implementację, a `--mode` wybiera sposób zwracania wyników
(`top-k` albo `threshold`). Są to niezależne ustawienia.

Punkt wejścia programu (funkcja `main`) znajduje się w `apps/main.cpp`.
CMake kompiluje ten plik do `build\main.exe`; do uruchamiania używaj
tej nazwy, zgodnie z poleceniami powyżej.

| Wartość `--backend` | Implementacja | Aktualny stan |
| --- | --- | --- |
| `sequential` | Sekwencyjna | Dostępna, domyślna |
| `openmp` | OpenMP | Dostępna, gdy CMake znalazł OpenMP (`--threads N`, 0 = domyślna liczba wątków) |
| `mpi` | MPI | Dostępna, gdy CMake znalazł MPI |
| `opencl` | OpenCL | Dostępna, gdy CMake znalazł OpenCL, a w systemie jest urządzenie z obsługą fp64 |

Pominięcie `--backend` oznacza `sequential`, więc wcześniejsze polecenia nadal
działają. Wybór niedostępnej implementacji lub nieznanej nazwy kończy program
kodem 1 i komunikatem na stderr, przed wczytaniem danych i wypisaniem CSV.
Program nie zastępuje wybranej implementacji inną.

Argumenty, wczytywanie danych i zapis wyników są wspólne. Moduł `search/`
wybiera funkcję `BatchSearchFunction`, która obsługuje cały zbiór zapytań naraz.
Generator danych jest osobnym programem `generate_events.exe`.

### Uruchamianie MPI

CMake szuka biblioteki MPI dla kompilatora C++ i sprawdza obsługę
`MPI_UINT64_T` oraz `MPI_Type_create_resized`. Do uruchamiania
wieloprocesowego potrzebny jest też `mpiexec`. W Ubuntu pakiety `g++`,
`cmake`, `ninja-build`, `libopenmpi-dev` i `openmpi-bin` zapewniają potrzebne
narzędzia. W Linuksie lub WSL z Open MPI uruchom poniższe polecenia w katalogu
projektu.

```sh
cmake -S . -B build-mpi -G Ninja -DCMAKE_BUILD_TYPE=Release -DCORRELATION_ENABLE_MPI=ON
cmake --build build-mpi
ctest --test-dir build-mpi --output-on-failure
mpiexec -n 4 ./build-mpi/main --backend mpi --history tests/fixtures/history.csv --queries tests/fixtures/queries.csv --mode top-k --k 3
```

Na Windowsie zainstaluj Microsoft MPI Runtime (`msmpisetup.exe`) i SDK
(`msmpisdk.msi`). Otwórz nowy PowerShell po instalacji i wykonaj polecenia
w katalogu projektu z 64-bitowym MinGW, CMake i Ninja dostępnymi w `PATH`.

```powershell
cmake -S . -B build-mpi-win-mingw -G Ninja -DCMAKE_BUILD_TYPE=Release -DCORRELATION_ENABLE_MPI=ON
cmake --build build-mpi-win-mingw
ctest --test-dir build-mpi-win-mingw --output-on-failure
$mpiExec = Join-Path $env:ProgramFiles 'Microsoft MPI/Bin/mpiexec.exe'
& $mpiExec -n 4 .\build-mpi-win-mingw\main.exe --backend mpi --history tests\fixtures\history.csv --queries tests\fixtures\queries.csv --mode top-k --k 3
```

Liczbę procesów ustawia `mpiexec -n`. Przełącznik `--threads` dotyczy OpenMP.
Ranga 0 wczytuje historię i zapytania oraz wypisuje jeden CSV, także w trybie
`threshold`. W kodzie C++ nagłówek `correlation/mpi.hpp` udostępnia
`MpiSession` i `search_batch_mpi`. Funkcję wywołują wszystkie rangi wybranego
komunikatora MPI, a dane wejściowe i wynik należą do jego rangi 0.
Testy `mpi_correctness_1` i `mpi_correctness_2` są rejestrowane, gdy CMake
znajdzie bibliotekę i program uruchamiający MPI. Aby budować bez MPI,
ustaw `-DCORRELATION_ENABLE_MPI=OFF`.

`--timing 1` dla MPI wypisuje na stderr liczbę procesów i czasy z rangi 0.
`core_seconds` obejmuje walidację wsadu, dystrybucję, obliczenia i scalanie.
`total_seconds` obejmuje także inicjalizację i operacje CSV, a kończy się
przed finalizacją MPI. Niektóre wersje `mpiexec` (zaobserwowano w Open MPI 5.0.10)
mogą wkleić stderr w środek stdout, dlatego nie łącz `--timing 1` z zapisem
lub porównywaniem CSV: uruchom program osobno dla czasu i osobno dla wyników.

### Uruchamianie OpenCL

Potrzebne są nagłówki OpenCL, biblioteka ładująca (ICD) i sterownik urządzenia
z obsługą fp64 (`double`). Na Windowsie bibliotekę `OpenCL.dll` instaluje sterownik
karty graficznej, a MinGW linkuje z nią bezpośrednio. Nagłówki pobierz do katalogu
obok projektu:

```powershell
git clone --depth 1 https://github.com/KhronosGroup/OpenCL-Headers ..\OpenCL-Headers
cmake -S . -B build-opencl -G Ninja -DCMAKE_BUILD_TYPE=Release "-DOpenCL_INCLUDE_DIR=$((Resolve-Path ..\OpenCL-Headers).Path)" "-DOpenCL_LIBRARY=C:/Windows/System32/OpenCL.dll"
cmake --build build-opencl
ctest --test-dir build-opencl --output-on-failure
.\build-opencl\main.exe --list-opencl-devices
.\build-opencl\main.exe --backend opencl --history tests\fixtures\history.csv --queries tests\fixtures\queries.csv --mode top-k --k 3
```

W Ubuntu wystarczą pakiety `opencl-headers`, `ocl-icd-opencl-dev` i sterownik
urządzenia (tego wariantu nie sprawdzono). WSL nie udostępnia OpenCL kart NVIDIA.

| Opcja | Znaczenie (0 = wartość automatyczna) |
| --- | --- |
| `--cl-device` | Numer z `--list-opencl-devices`; `-1` = pierwsze GPU z fp64, a gdy go brak, inne urządzenie z fp64 |
| `--cl-query-tile` | Liczba zapytań w kaflu (automatycznie 1024) |
| `--cl-history-tile` | Liczba zdarzeń historii w kaflu (automatycznie 65536) |
| `--cl-work-group` | Rozmiar grupy roboczej (automatycznie wybiera sterownik) |

Kafle i grupa robocza zmieniają tylko czas, nigdy wyniki. `core_seconds` w `main`
zawiera tu także utworzenie kontekstu i kompilację kerneli (ok. 0,1 s). Aby budować
bez OpenCL, ustaw `-DCORRELATION_ENABLE_OPENCL=OFF`.

## Preselekcja kandydatów

Opcja `--preselect` (tylko z `--backend sequential`) najpierw tanio wybiera kandydatów
z indeksu, a pełne podobieństwo liczy tylko dla nich. Domyślnie (`none`) działa pełna
referencja.

| Wartość | Kandydaci | Utrata dopasowań |
| --- | --- | --- |
| `time` | Wszystkie zdarzenia z okna czasu (wyszukiwanie binarne) | Nigdy |
| `operation`, `operation+device`, ... | Zdarzenia z okna o tej samej wartości co najmniej jednego podanego pola | Możliwa |

Nazwy pól: `operation`, `device`, `account`, `source`, `destination`.

```powershell
.\build\main.exe --preselect operation+device --history data\history.csv --queries data\queries.csv --mode threshold --threshold 0.8
```

Pominięte zdarzenie różni się od zapytania wszystkimi podanymi polami, więc jego
podobieństwo nie przekracza (suma wag − wagi tych pól) / suma wag. Przy równych wagach
i cechach liczbowych jest to 5/6 dla jednego pola i 4/6 dla dwóch. Jeśli próg jest
wyższy od tej granicy, preselekcja na pewno niczego nie gubi. W `top-k` nie ma takiej
gwarancji.

Program `preselection_benchmark` mierzy na danych z etykietami czas budowy indeksu,
czas zapytań, liczbę kandydatów, utratę dopasowań względem pełnej referencji i liczbę
zapytań ze zmienionym rankingiem. Zapisuje też liczniki do precision/recall.
Parametry wypisuje `--help`.

## Pola struktury Event

Każdy `Event` opisuje pojedyncze zdarzenie, np. połączenie sieciowe wykonane
przez użytkownika na komputerze.

| Pole | Co opisuje | Przykład |
| --- | --- | --- |
| `id` | Unikalny identyfikator zdarzenia w zbiorze (`std::uint64_t`). | `1001` — konkretny wpis w historii. |
| `timestamp` | Czas zdarzenia jako liczba sekund od 1 stycznia 1970 r., UTC (`std::uint64_t`). | `1700000000` — 14 listopada 2023 r., godz. 22:13:20 UTC. |
| `operation_id` | Kod rodzaju operacji (`std::uint32_t`). | `2` może oznaczać połączenie sieciowe. |
| `device_id` | Kod urządzenia, na którym wystąpiło zdarzenie (`std::uint32_t`). | `12` może oznaczać komputer `LAPTOP-KUBA`. |
| `account_id` | Kod konta wykonującego operację (`std::uint32_t`). | `3` może oznaczać konto `FIRMA\jkowalski`. |
| `source_id` | Kod źródła operacji (`std::uint32_t`); znaczenie zależy od rodzaju zdarzenia. | Dla połączenia: `10` może oznaczać adres `192.168.1.20`. |
| `destination_id` | Kod celu operacji (`std::uint32_t`). | Dla połączenia: `20` może oznaczać adres `203.0.113.10`. |
| `features` | Dodatkowe cechy liczbowe (`std::vector<double>`), skończone i znormalizowane do `[0,1]`. | `{0.25, 0.8}` może oznaczać ilość przesłanych danych i czas połączenia po normalizacji. |

Przykładowy zapis w C++:

```cpp
correlation::Event event;
event.id = 1001;
event.timestamp = 1700000000;
event.operation_id = 2;
event.device_id = 12;
event.account_id = 3;
event.source_id = 10;
event.destination_id = 20;
event.features = {0.25, 0.8};
```

Przykład wymaga dołączenia nagłówka `#include "correlation/common.hpp"`.

Powyższe przypisania kodów do nazw komputerów, kont, operacji i adresów są
przykładowe. Generator tworzy sztuczne identyfikatory; projekt nie implementuje
jeszcze słownika przypisującego im nazwy. Znaczenie i kolejność pozycji
w `features` również trzeba ustalić wspólnie dla wszystkich zbiorów
i implementacji. Wartość `0.25` jest wartością po normalizacji, a nie bezpośrednio
liczbą bajtów czy sekund. Kolumny CSV `f0`, `f1`, itd. odpowiadają kolejnym
elementom wektora `features`.

## Kontrakt danych i matematyka

CSV (ASCII/UTF-8 bez BOM, separator przecinek, kropka dziesiętna, LF lub CRLF):

```csv
id,timestamp,operation_id,device_id,account_id,source_id,destination_id,f0,f1
1,1700000000,2,1,3,10,20,0.25,0.75
2,1700000010,2,1,3,10,21,0.50,0.50
```

- `id` i `timestamp`: liczby całkowite bez znaku 64-bit; czas w sekundach Unix UTC.
- `operation_id`, `device_id`, `account_id`, `source_id`, `destination_id`: kody kategorii bez znaku 32-bit. Taki sam kod
  musi oznaczać tę samą kategorię we wszystkich zbiorach i implementacjach.
  Źródło/cel mogą kodować np. adresy IP przez wspólny słownik.
- `f0,...,f(D-1)`: dowolna wspólna liczba cech liczbowych, także D=0.
  Wszystkie wartości muszą być skończone i należeć do [0,1].
- ID w każdym zbiorze muszą być unikalne; duplikaty i niepoprawne wiersze są błędem.
  Nagłówek bez wierszy oznacza pusty zbiór. Puste wiersze i cytowane pola nie są obsługiwane.
  Zapis pustego zbioru tworzy nagłówek bez cech (wymiary wynikają z niepustego zbioru).

`normalize_features` realizuje `(x-min)/(max-min)` na jawnych zakresach cech;
stała cecha (`min=max=x`) otrzymuje 0. Wartości poza zakresem są odrzucane.
Zakresy należy ustalić raz dla całego projektu (ze schematu lub zbioru uczącego)
i udostępnić wszystkim implementacjom. CLI czyta już znormalizowane dane;
nie dopasowuje zakresów oddzielnie do historii ani zapytań.

Dla D>0 podobieństwo bloku liczbowego wynosi:

```text
N(a,b) = 1 - sum_j(abs(a.f[j] - b.f[j])) / D
S(a,b) = (wo*[a.operation_id=b.operation_id] + wdev*[a.device_id=b.device_id]
          + wa*[a.account_id=b.account_id] + ws*[a.source_id=b.source_id]
          + wd*[a.destination_id=b.destination_id] + wn*N(a,b))
          / (wo+wdev+wa+ws+wd+wn)
```

W zapisie wzoru `a.f[j]` oznacza `a.features[j]`. Wagi `wo`, `wdev`, `wa`,
`ws`, `wd`, `wn` odpowiadają polom `Weights`: `operation`, `device`, `account`,
`source`, `destination`, `numeric`.

Nawias `[warunek]` oznacza 1 dla prawdy, 0 dla fałszu. Domyślnie wszystkie
wagi wynoszą 1; liczba cech nie zmienia łącznej wagi bloku liczbowego.
Dla D=0 blok liczbowy oraz jego wagę pomija się. Wagi muszą być skończone,
nieujemne, a suma aktywnych wag dodatnia i skończona. CLI udostępnia
`--weight-operation`, `--weight-device`, `--weight-account`,
`--weight-source`, `--weight-destination`, `--weight-numeric`.
Identyfikatory kategorii są kodami; słownik nazw nie jest zaimplementowany.
Kod `0` jest traktowany jak każda inna kategoria: dwa zera w tym samym polu
zwiększają podobieństwo przy dodatniej wadze tego pola. Nie ma osobnej obsługi
brakujących wartości.

Historia kwalifikuje zdarzenie `e` dla zapytania `q`, gdy:

```text
e.id != q.id
e.timestamp <= q.timestamp
q.timestamp - e.timestamp <= window_seconds
```

Oba końce okna są włączone; domyślne okno to 3600 s. Okno 0 dopuszcza inne
zdarzenia o tym samym czasie. Przyszłość oraz zdarzenie o ID zapytania są
wykluczane. Czas nie zwiększa podobieństwa; rozstrzyga remisy.
Zapytania są niezależne i **nie są dopisywane do historii**.

Wyniki zawsze mają kolejność: podobieństwo malejąco, czas malejąco, ID rosnąco.
`top-k` zwraca pierwsze `min(k, liczba kandydatów)` wyników, także o wyniku 0;
k=0 zwraca pusty wynik. `threshold` zwraca wszystkie wyniki `score >= threshold`,
bez limitu k. Próg należy do [0,1]. Tryby działają osobno.
Domyślnie wybrany jest `top-k`, `k=10`, a wartość progu wynosi `0.8`.
Konfiguracja sprawdza poprawność progu i wag także wtedy, gdy dany parametr
nie wpływa na wynik wybranego trybu.

Wynik CSV ma kolumny `query_id,event_id,timestamp,score`. Brak dopasowań
oznacza brak wierszy dla danego zapytania, przy zachowaniu nagłówka.

## Moduły i dalsza integracja

| Lokalizacja | Rola |
| --- | --- |
| `common/include/correlation/common.hpp` | Model zdarzenia, konfiguracja, wynik i wspólne funkcje |
| `common/src/common.cpp` | Walidacja, normalizacja, miara, okno i selekcja wyników |
| `common/src/csv.cpp` | Ścisły odczyt/zapis CSV, pełna precyzja double |
| `generator/` | `generate_dataset`: historia i oddzielne zapytania; `generate_labeled_dataset`: serie, tło i etykiety |
| `sequential/` | `search_sequential`: pełna referencja |
| `search/` | Wspólny interfejs `BatchSearchFunction`, odczyt nazwy i wybór implementacji |
| `preselection/` | Tani wybór kandydatów (indeks czasu i pól) oraz pomiar utraty dopasowań |
| `openmp/` | Wersja OpenMP: zapytania rozdzielone między wątki, historia tylko do odczytu |
| `mpi/` | Wersja MPI: podział historii między procesy, rozgłaszanie zapytań i scalanie wyników |
| `opencl/` | Wersja OpenCL: kernele w `kernels.cl`, przetwarzanie kafelkami i wybór wyników na urządzeniu |
| `benchmarks/` | Programy `benchmark`, `latency`, `quality`, biblioteka `metrics` i skrypty wykresów |
| `apps/main.cpp` | Punkt wejścia programu `main.exe`: argumenty, wybór implementacji, odczyt danych i zapis wyników |
| `apps/generate_events.cpp` | Punkt wejścia programu `generate_events.exe`: generowanie i zapis danych |
| `apps/cli.hpp` | Wspólne parsowanie argumentów programów CLI |
| `tests/` | Automatyczne testy poprawności bez dodatkowego frameworka |

Biblioteki CMake: `common`, `generator`, `sequential`, `search`. Wspólny interfejs
`BatchSearchFunction` przyjmuje historię (`const std::vector<Event>&`), cały zbiór
zapytań, konfigurację i `RunOptions` (np. liczbę wątków) i zwraca wyniki w kolejności
zapytań (`std::vector<std::vector<Match>>`). Walidacja (`validate_batch`) wykonuje się
raz na wsad, a rdzeń pojedynczego zapytania (`search_unchecked`) nie waliduje danych
i jest bezpieczny wielowątkowo. W trybie `top-k` rdzeń trzyma co najwyżej `k`
kandydatów (kopiec ograniczony), a nie wszystkich z okna czasu.
`resolve_backend` zwraca funkcję dostępnej implementacji lub zgłasza błąd.
`similarity` wymaga wcześniejszej walidacji zgodności wymiarów i wag;
`search_sequential` wykonuje ją automatycznie. `select_matches` zakłada poprawne,
skończone wyniki i zwalidowaną konfigurację. Opcjonalna selekcja kandydatów jest
osobnym modułem `preselection/` i nie zmienia pełnej referencji.

Referencja przegląda całą historię bez założenia jej posortowania. Dla H zdarzeń,
D cech i M kandydatów w oknie koszt filtrowania i punktowania zapytania wynosi
O(H + M(D+1)). Kopiec `top-k` mieści najwyżej `k` dopasowań, a tryb progu
sortuje wszystkie dopasowania, które przeszły próg. W MPI każda ranga stosuje
ten rdzeń do swojej części historii. Ranga 0 używa `partial_sort` do wybrania
globalnego `top-k` z lokalnych list.

Generator używa `std::mt19937`, jawnego mapowania liczb i ośmiu powracających
profili zdarzeń z szumem liczbowym. Parametry `--start`, `--step`, `--features`
określają czas i wymiar. Historia jest generowana przed zapytaniami; ID są
rozłączne. Dla dodatniego kroku zapytania mają późniejsze czasy niż historia;
przy `--step 0` wszystkie zdarzenia mają ten sam czas.
Domyślnie powstaje 1000 zdarzeń historii i 10 zapytań, każde z 4 cechami;
czas początkowy to `1700000000`, a krok to 1 sekunda. Domyślny seed zarówno CLI
(`generate_events`), jak i `GeneratorConfig::seed` w API C++ wynosi 1337.
Te same parametry i seed dają te same dane. Generator tworzy dane syntetyczne,
bez etykiet ground truth; do precision/recall służy scenariusz z seriami
(sekcja „Dane z etykietami serii”).
Przy długiej historii domyślne okno celowo obejmie tylko jej końcówkę;
do porównywania całej historii zwiększ `--window`.

Testy obejmują ręcznie obliczone podobieństwa, granice czasu, brak dopasowań,
puste dane, zerową i zmienną liczbę cech, remisy, k=0 i k>H, włączony próg,
normalizację, niepoprawne dane, przepełnienia czasu, round-trip CSV i
powtarzalność generatora. Dla wygenerowanych danych wyniki są porównywane
z niezależnym obliczeniem wzoru i pełnym sortowaniem.
CTest uruchamia także test integracyjny CLI: dokładne wyniki CSV dla ręcznego
przykładu w `tests/fixtures`, powtarzalność plików generatora i odrzucanie błędnych
argumentów. Sprawdza też zgodność jawnego `--backend sequential` z wyborem
domyślnym w obu trybach, błędy niedostępnych i nieznanych implementacji, brak
wartości `--backend` oraz opis parametru w pomocy.
Test `openmp_correctness` (gdy zbudowano OpenMP) porównuje wsad OpenMP z referencją
bit w bit: identyczne ID, kolejność, czasy i wartości podobieństwa dla obu trybów,
kilku okien, wartości k, 0–64 wątków, pustych zbiorów i liczby zapytań mniejszej niż
liczba wątków. Test CLI sprawdza ten sam wynik dla `--backend openmp`.
Test `opencl_correctness` porównuje bit w bit wersję OpenCL z referencją dla różnych
kafli, grup roboczych, wag, remisów, granic okna i progu oraz dla przepełnienia bufora
dopasowań. Bez urządzenia z fp64 CTest oznacza go jako pominięty, nie zaliczony.
Po lokalnej weryfikacji Release (GCC 13.2) oba zestawy przeszły;
test C++ wykonał 2052 sprawdzenia. Nie jest to wynik benchmarku.

Porządek wyników używa dokładnych porównań double, bez epsilon w komparatorze
(potrzebny jest porządek przechodni). Testy wartości dopuszczają błąd absolutny
1e-12. Implementacje powinny zachować kolejność sumowania i precyzję
double; tolerancja walidacji nie zmienia definicji progu ani kolejności remisów.
OpenCL wymaga urządzenia obsługującego fp64. Kernele wyłączają łączenie mnożenia
z dodawaniem (`FP_CONTRACT OFF`), bo inaczej GPU zaokrągla wynik inaczej niż CPU.
Może korzystać z odpowiedniego CPU/iGPU/GPU innego producenta.
