# TASKS — kto robi co

Ten plik jest jedynym rejestrem właścicieli i statusów zadań. Zakres techniczny
określa [CAPSULE.md](CAPSULE.md), a proces pracy [AGENTS.md](AGENTS.md).

## Właściciele i statusy

Podział ról pochodzi z `project_design.docx`. Dokument nie zawiera nazwisk,
dlatego zachowujemy oznaczenia `Osoba 1` (Mateusz Kierepka) i `Osoba 2`
(jkozienski). Obie osoby powinny rozumieć całość.
Właściciel zadania odpowiada za doprowadzenie go do końca, niezależnie od tego,
kto wcześniej pisał dany fragment kodu.

Statusy: `Do zrobienia`, `W toku`, `Częściowo`, `Gotowe`, `Zablokowane`.
`Zablokowane` wymaga opisanej konkretnej przeszkody. Sama zależność od
wcześniejszego zadania nie oznacza blokady. `Gotowe` wymaga dowodu realizacji.
W kolumnie zależności `—` oznacza brak zależności.

## Rejestr zadań

| ID | Zadanie | Właściciel | Status | Zależności | Dowód lub warunek ukończenia |
| --- | --- | --- | --- | --- | --- |
| T01 | Wspólny model, CSV, walidacja i podobieństwo | Osoba 1, przegląd: Osoba 2 | Gotowe | — | `common/`, testy ręcznych wyników, CSV i danych błędnych w `tests/correlation_tests.cpp` |
| T02 | Powtarzalny generator danych | Osoba 1 | Gotowe | T01 | `generator/`, `apps/generate_events.cpp`; seed 1337, parametry rozmiaru i cech, testy powtarzalności |
| T03 | Sekwencyjna referencja i przypadki brzegowe | Osoba 1 | Gotowe | T01, T02 | `sequential/`; testy zgodności z niezależnym wzorem i pełnym sortowaniem w obu trybach |
| T04 | Jeden program wyszukiwania i wybór implementacji | Osoba 1, przegląd: Osoba 2 | Gotowe | T03 | `apps/main.cpp`, `search/`; `main.exe --backend`, jawne błędy niedostępnych implementacji i testy CLI |
| T05 | Dokumentacja zakresu, procesu i zadań | Osoba 1, przegląd: Osoba 2 | Gotowe | T01–T04 | `AGENTS.md`, `CAPSULE.md`, `TASKS.md`, odnośniki w README; wymagania i propozycje DOCX porównane z kodem |
| T06 | Etykietowane serie powiązań i tło w generatorze | Osoba 1 | Gotowe | T02 | `generator/src/labeled.cpp` (`generate_labeled_dataset`, `relevant_events`, `write_labels_csv`, `read_labels_csv`), `generate_events --labels`; `tests/labels_tests.cpp` (`labels_correctness`) i `tests/cli.cmake`; domyślne wyjście generatora bez zmian (hasze w testach). Sprawdzone na WSL Ubuntu: CTest 6/6, testy etykiet i CLI także z ASan+UBSan |
| T07 | Wspólne API dla wielu zapytań i granice walidacji | Osoba 1, przegląd: Osoba 2 | Gotowe | T03, T04 | `BatchSearchFunction` w `search/`, `validate_batch`, `search_unchecked` i `search_batch_sequential` w `sequential/`; kopiec top-k; `batch_tests` w `tests/correlation_tests.cpp` (2335 sprawdzeń); koszt walidacji opisany w `CAPSULE.md` |
| T08 | Implementacja OpenMP | Osoba 1 | Gotowe | T07 | `openmp/`, `--backend openmp --threads N`, opcjonalne `find_package(OpenMP)`; `tests/openmp_tests.cpp` (bitowa zgodność z referencją: oba tryby, okna, k, 1–64 wątków, przypadki brzegowe) i rozszerzony `tests/cli.cmake`; sprawdzone na g++ 15.2 / WSL Ubuntu, także z ASan+UBSan i bez OpenMP. Pierwszy pomiar przyspieszenia OpenMP: patrz T12 (pełne porównanie czterech wersji dopiero w T14) |
| T09 | Implementacja MPI | Osoba 2 | Gotowe | T07 | `mpi.cpp` zawiera algorytm i komunikację, a `correlation/mpi.hpp` interfejs C++. Opcjonalne wykrywanie biblioteki, `main --backend mpi`; ranga 0 czyta i zapisuje CSV, procesy dzielą historię i scalają wyniki w obu trybach. `tests/mpi.cmake` potwierdził identyczny CSV z referencją i obsługę błędów dla 1, 2 i 4 procesów lokalnie w Ubuntu 22.04 pod WSL (Open MPI 4.1.2, GCC 11.4) i natywnie na Windowsie (MS-MPI 10.1.3, MinGW GCC 13.2). Po poprawieniu integracji nagłówka, CMake i CLI powtórzono testy na MS-MPI (CTest 5/5, oba tryby na 4 procesach, przykład na 50 procesach, test API na dwóch podkomunikatorach). Konfiguracja Windows bez MPI i OpenMP przeszła 2/2 testy. Na MS-MPI porównano też oba tryby na 305 000 zdarzeniach z transferem w porcjach. Pomiary wydajności: T12/T14. |
| T10 | Implementacja OpenCL | Osoba 2 | Gotowe | T07 | `opencl/` (`kernels.cl`, `opencl.cpp`), `--backend opencl`, `--list-opencl-devices`, opcje kafli i grupy roboczej; oba tryby, wybór wyników na urządzeniu, wymagane fp64. `tests/opencl_tests.cpp`: bitowa zgodność z referencją (okna, k, wagi, remisy, granice, różne kafle, przepełnienie bufora) oraz `tests/cli.cmake`. Sprawdzone na GTX 1660 Ti, Windows 11, MinGW GCC 16.2 (CTest 4/4); testy wykryły trzy celowo zepsute wersje kerneli. Budowanie bez OpenCL sprawdzone w WSL (CTest 5/5). Nie sprawdzono innych urządzeń OpenCL. Pomiary: T12/T14 |
| T11 | Tania preselekcja kandydatów | Osoba 1 | Gotowe | T03, T06 | `preselection/` (indeks czasu i pól, granica podobieństwa pominiętych zdarzeń, porównanie z referencją), `main --preselect`, program `benchmarks/preselection.cpp` (czas, kandydaci, utrata, zmienione rankingi, liczniki do precision/recall). `tests/preselection_tests.cpp`: zgodność z niezależną definicją filtra dla 32 zestawów pól, obu trybów i 4 okien; brak strat powyżej granicy. Windows CTest 7/7, WSL z MPI 7/7 (przed dodaniem programu pomiarowego). Właściwy eksperyment: T14 |
| T12 | Narzędzia pomiarowe i zapis surowych wyników | Osoba 2, przegląd: Osoba 1 | Gotowe | T07 | `benchmarks/benchmark.cpp` (`--backends` sequential/openmp/mpi/opencl, rozgrzewka, min. 5 pomiarów w kolejności przeplatanej, `core_s`/`total_s`/`setup_s`, zgodność z referencją, `.meta.txt`), `bench_common.hpp`, `plot_speedup.py` i `plot_results.py`; CTest `benchmark_smoke` (`tests/benchmark.cmake`). Sprawdzone: Windows 11, MinGW GCC 16.2 z OpenMP i OpenCL (CTest 7/7), WSL Ubuntu z OpenMP i Open MPI (CTest 8/8), budowanie bez OpenMP/MPI/OpenCL (CTest 5/5). Nie sprawdzono z MS-MPI. Surowe wyniki wcześniejszego pomiaru: `benchmarks/results/openmp_h200000_q2000.*`; pełne eksperymenty: T14 |
| T13 | Precision/recall, przepustowość, P95 i pamięć | Osoba 2, dane: Osoba 1 | Gotowe | T06, T12 | `benchmarks/metrics.hpp/.cpp` (nearest-rank, precision/recall z jawnymi pustymi przypadkami, pamięć), `latency.cpp` (wiele pojedynczych zapytań), `quality.cpp` (etykiety), kolumny `queries_per_s` i `peak_memory_bytes`; `tests/metrics_tests.cpp` (`metrics_correctness`) i `benchmark_smoke`, w środowiskach jak w T12. Definicje w README. Uruchomiono tylko małe przykłady kontrolne; wyniki eksperymentów należą do T14 |
| T14 | Eksperymenty porównawcze i wykresy | Osoba 2, przegląd: Osoba 1 | Gotowe | T08–T13 | `benchmarks/run_experiments.sh`, `mpi_balance.sh`, `plot_experiments.sh`, `summarize_experiments.py`. Surowe wyniki, tabele i wykresy: `benchmarks/results/t14/` (i5-10400F, GTX 1660 Ti; Windows: sekwencyjna, OpenMP, OpenCL; WSL: sekwencyjna, OpenMP, lokalne MPI). 525 pomiarów porównanych z referencją bitowo, 0 niezgodnych. Zakres: cztery wersje, skala historii, cech, wątków i procesów, kafle i grupa robocza, opóźnienia, pamięć, jakość, preselekcja. Po zmianie MPI na podział cykliczny pomiary w WSL powtórzono; stan przed zmianą: `wsl/mpi_balance_blocks.csv`. Do przeglądu przez Osobę 1 |
| T15 | Raport końcowy i przygotowanie obrony | Obie osoby | Częściowo | T14 | Zrobione: [raport](reports/raport.md) (metoda, poprawność, sprzęt, wyniki, wykresy, ograniczenia, wnioski) i [materiał do obrony](reports/obrona.md), oparte na `benchmarks/results/t14/`. Pozostało: pomiar pełnego czasu i porównanie preselekcji z OpenMP (`benchmarks/full_time.sh`, wymaga nieobciążonego komputera), przegląd treści przez obie osoby i przygotowanie do ustnego wyjaśnienia całości |

Weryfikacja przy utworzeniu rejestru: `cmake --build build` zakończone poprawnie;
`reference_correctness` i `cli_integration` przeszły, a `correlation_tests.exe`
wykonał 2052 sprawdzenia. Sprawdzono lokalne odnośniki w dokumentacji
i unikalność 15 identyfikatorów zadań. Nie wykonywano benchmarków ani testów
niezaimplementowanych wersji równoległych.

## Ustalenia do kolejnych zadań

- **T06:** nie wyznaczaj etykiet wyłącznie przez zastosowanie naszej miary
  podobieństwa i progu. Powiązania mają wynikać z wygenerowanych scenariuszy.
  Etykiety przechowuj poza cechami używanymi do wyszukiwania, aby nie ujawniać
  algorytmowi odpowiedzi. Ustal, które zdarzenia są trafne dla konkretnego
  zapytania po zastosowaniu okna czasu i wykluczeniu własnego ID.
- **T07:** obecny `SearchFunction` przyjmuje jedno zapytanie. Nowy interfejs
  powinien umożliwić OpenMP dzielenie całego zbioru zapytań, zgodnie z DOCX.
  Zapisuj wyniki w kolejności wejściowych zapytań; nie wypisuj CSV z wielu
  wątków jednocześnie. Rozdziel walidację od mierzonego rdzenia w sposób
  jednakowy dla porównywanych implementacji.
- **T08–T10:** dostępność bibliotek i urządzeń wykrywaj w CMake lub przy
  uruchomieniu. Podstawowe budowanie sekwencyjne nadal ma działać bez nich.
  Dla nowej implementacji dodaj testy obu trybów i warunków brzegowych;
  brak środowiska testowego zgłaszaj jawnie, nie jako pozytywny wynik testu.
- **T09:** ustal sposób uruchamiania `main.exe` z procesami MPI i własność
  inicjalizacji/finalizacji. W `threshold` scal wszystkie trafne wyniki,
  a nie tylko lokalne top-k. Dla MPI lokalnego oznacz wyniki jako lokalne.
- **T10:** określ obsługę top-k lub progu na urządzeniu, rozmiary kafelków
  i format przesyłania zmiennej liczby cech. Nie kopiuj obiektów `Event`
  z `std::vector` bezpośrednio jako reprezentacji na urządzeniu.
- **T11:** wykonaj dodatek przewidziany w DOCX dla zespołu dwuosobowego.
  Porównuj też zbiór wyników z pełną referencją, niezależnie od jakości
  mierzonej przez etykiety. W trybie `top-k` uwzględnij wpływ zmiany rankingu.
- **T12–T14:** zapisuj koszty transferów i komunikacji, definicję czasu
  całkowitego oraz bazę do przyspieszenia. Nie licz efektywności GPU względem
  liczby work-itemów. Do P95 potrzebna jest próbka wielu zapytań.
- **Opcjonalny CIC IDS2017:** nie jest zaplanowany jako obowiązkowe zadanie.
  Jeśli zespół go wybierze, dodaj osobne zadanie z właścicielem, sprawdzeniem
  licencji, cytowaniem, mapowaniem danych i zasadami etykietowania.

## Aktualizacja rejestru

Przy rozpoczęciu zadania zmień jego status na `W toku`. Przy zakończeniu
zastąp warunek ukończenia konkretnym dowodem, np. ścieżkami implementacji,
nazwami testów lub plikami wyników. W razie zmiany zakresu dopisz zadanie
z nowym ID, zamiast ukrywać pracę w innym wierszu. Nie zapisuj drugiej listy
statusów w README lub CAPSULE.
