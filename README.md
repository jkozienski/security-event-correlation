# C11: Korelacja podobnych zdarzeń bezpieczeństwa

Program znajduje dla każdego nowego zdarzenia najbardziej podobne wcześniejsze zdarzenia
z historii. Ma cztery wersje: sekwencyjną (referencja), OpenMP, MPI i OpenCL.

Metoda, wyniki pomiarów, wnioski i podział pracy: [raport](docs/raport.md).

## Budowanie i testy

Wymagane: kompilator C++17 (GCC lub MinGW), CMake 3.16 i Ninja. OpenMP, MPI i OpenCL są
wykrywane automatycznie; brakująca wersja jest pomijana.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

**MPI.** W Ubuntu: pakiety `libopenmpi-dev` i `openmpi-bin`. Na Windowsie: Microsoft MPI
Runtime i SDK.

**OpenCL.** Potrzebne są nagłówki, biblioteka OpenCL i urządzenie z obsługą `double` (fp64).
Na Windowsie z MinGW:

```powershell
git clone --depth 1 https://github.com/KhronosGroup/OpenCL-Headers ..\OpenCL-Headers
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release "-DOpenCL_INCLUDE_DIR=$((Resolve-Path ..\OpenCL-Headers).Path)" "-DOpenCL_LIBRARY=C:/Windows/System32/OpenCL.dll"
```

Wersję można wyłączyć opcją `-DCORRELATION_ENABLE_OPENMP=OFF` (podobnie `MPI`, `OPENCL`).

## Uruchomienie

Na Windowsie programy mają rozszerzenie `.exe`. Każdy program opisuje opcje po `--help`.

```sh
build/generate_events --history history.csv --queries queries.csv --count 1000 --query-count 10
build/main --history history.csv --queries queries.csv --mode top-k --k 5
build/main --backend openmp --threads 4 --history history.csv --queries queries.csv --mode threshold --threshold 0.8
mpiexec -n 4 build/main --backend mpi --history history.csv --queries queries.csv
build/main --backend opencl --history history.csv --queries queries.csv
```

Wynik to CSV na standardowym wyjściu, błędy trafiają na stderr. Niedostępna wersja kończy
program błędem.

| Opcja `main` | Znaczenie |
| --- | --- |
| `--backend` | `sequential` (domyślnie), `openmp`, `mpi`, `opencl` |
| `--mode`, `--k`, `--threshold` | `top-k` (domyślnie k = 10) albo `threshold` (domyślnie 0,8) |
| `--window` | Okno historii w sekundach, domyślnie 3600 |
| `--weight-operation`, `-device`, `-account`, `-source`, `-destination`, `-numeric` | Wagi, domyślnie 1 |
| `--threads` | Liczba wątków OpenMP; 0 = domyślna |
| `--cl-query-tile`, `--cl-history-tile`, `--cl-work-group` | Kafle i grupa robocza OpenCL; 0 = automatycznie. Zmieniają tylko czas |
| `--preselect` | Wstępny wybór kandydatów w wersji sekwencyjnej: `time` albo pola, np. `operation+device` |
| `--timing 1` | Wypisuje na stderr czas obliczeń i całego programu |

Niektóre wersje `mpiexec` mieszają stderr ze stdout, dlatego w MPI nie łącz `--timing 1`
z zapisem wyników do pliku.

## Dane

```csv
id,timestamp,operation_id,device_id,account_id,source_id,destination_id,f0,f1
1,1700000000,2,1,3,10,20,0.25,0.75
```

- `id`: unikalne w zbiorze; `timestamp`: sekundy Unix.
- Pięć pól kategorycznych to kody porównywane tylko na równość.
- `f0`, `f1`, ...: dowolna liczba cech, już znormalizowanych do [0,1].

Generator tworzy dane syntetyczne; te same parametry i seed (domyślnie 1337) dają te same
dane. Z opcją `--labels labels.csv` ukrywa w tle serie powiązanych zdarzeń i zapisuje
etykiety `event_id,series_id` (0 = tło). Etykiety wynikają ze scenariusza i nie są widoczne
dla wyszukiwania. Trafne dla zapytania są zdarzenia tej samej serii mieszczące się w oknie.

## Miara podobieństwa i wyniki

```text
N(a,b) = 1 - średnia |a.f[j] - b.f[j]|
S(a,b) = (suma wag zgodnych pól kategorycznych + waga_cech * N(a,b)) / suma wag
```

Bez cech pomijamy `N` i jego wagę. Kandydat musi mieć inne ID niż zapytanie, nie być od niego
późniejszy i mieścić się w oknie (oba końce włącznie). Wyniki są uporządkowane według
podobieństwa malejąco, czasu malejąco i ID rosnąco. Próg jest włączny.

Wszystkie wersje liczą w `double` w tej samej kolejności, więc wyniki są identyczne co do bitu.

## Struktura projektu

| Katalog | Zawartość |
| --- | --- |
| `include/correlation/`, `src/` | Biblioteka z całą logiką programu (moduły poniżej) |
| `apps/` | Programy `main` i `generate_events` |
| `benchmarks/` | Programy pomiarowe |
| `tests/` | Testy poprawności |
| `scripts/` | Uruchamianie eksperymentów, tabele i wykresy |
| `results/` | Surowe wyniki (`windows/`, `wsl/`), wykresy i [tabele](results/summary.md) |
| `docs/` | [Raport](docs/raport.md) |

| Moduł w `src/` | Zawartość |
| --- | --- |
| `common.cpp`, `csv.cpp` | Walidacja, podobieństwo, kolejność wyników, CSV |
| `sequential.cpp` | Wersja sekwencyjna |
| `openmp.cpp` | Podział zapytań między wątki, historia tylko do odczytu |
| `mpi.cpp` | Cykliczny podział historii między procesy i scalanie wyników na randze 0 |
| `opencl.cpp`, `kernels.cl` | Obsługa kafli zapytania × historia i kernele |
| `preselection.cpp` | Wstępny wybór kandydatów i pomiar utraconych dopasowań |
| `generator.cpp`, `labeled.cpp` | Dane syntetyczne i etykiety |
| `search.cpp`, `session.cpp` | Wybór wersji i obsługa sesji MPI |

## Pomiary

| Program | Co mierzy |
| --- | --- |
| `benchmark` | Czas całego zbioru zapytań, zapytania/s, pamięć |
| `latency` | Opóźnienie pojedynczych zapytań: mediana, P95, P99 (nearest-rank) |
| `quality` | Precision i recall na danych z etykietami |
| `preselection_benchmark` | Zysk czasu i utracone dopasowania preselekcji |

Każdy zapisuje surowy CSV (`--output`) i konfigurację w `<output>.meta.txt`.

```sh
build/benchmark --backends sequential,openmp --threads 1,2,4,8 --output openmp.csv --note "CPU, system"
mpiexec -n 4 build/benchmark --backends mpi --output mpi_4.csv
python scripts/plot_results.py --prefix wykresy openmp.csv
```

Najważniejsze kolumny `benchmark`:

| Kolumna | Zakres |
| --- | --- |
| `core_s` | Jedno wywołanie dla wszystkich zapytań, z walidacją; w MPI z komunikacją, w OpenCL z transferami |
| `read_s`, `write_s` | Odczyt i zapis CSV w pamięci; odczyt mierzony raz na uruchomienie |
| `setup_s` | OpenCL: utworzenie kontekstu i kompilacja kerneli |
| `total_s` | `setup_s + read_s + core_s + write_s` |
| `pack_s`, `upload_s`, `kernel_s`, `download_s`, `select_s` | Części `core_s` w OpenCL |
| `peak_memory_bytes` | Szczytowa pamięć; w MPI suma procesów. Do porównań użyj `--verify 0` |
| `equal_to_reference` | 1, gdy wynik jest identyczny z sekwencyjnym |

### Powtórzenie eksperymentów z raportu

Zamknij inne programy. Skrypty działają w Linuksie, WSL i Git Bash, a wykresy wymagają
`matplotlib`.

```sh
bash scripts/run_experiments.sh build results/windows "CPU, GPU, system"
bash scripts/run_experiments.sh build-mpi results/wsl "CPU, system"
bash scripts/mpi_balance.sh build-mpi results/wsl/mpi_balance.csv
bash scripts/full_time.sh build results/windows/full_time.csv
bash scripts/full_time.sh build-mpi results/wsl/full_time.csv
bash scripts/plot_experiments.sh results
```
