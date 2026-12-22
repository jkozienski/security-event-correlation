# C11: Korelacja podobnych zdarzeń bezpieczeństwa — raport

## 1. Najważniejsze wyniki

Program znajduje dla każdego nowego zdarzenia najbardziej podobne wcześniejsze zdarzenia.
Porównaliśmy wersję sekwencyjną z OpenMP, MPI i OpenCL na jednym komputerze.

| Wersja (200 000 zdarzeń, 1000 zapytań, top-10) | Czas obliczeń [s] | Przyspieszenie |
| --- | --- | --- |
| Sekwencyjna (Windows / WSL) | 4,269 / 3,550 | 1 |
| OpenMP, 12 wątków (Windows / WSL) | 0,564 / 0,516 | 7,6 / 6,9 |
| MPI lokalne, 12 procesów (WSL) | 0,569 | 6,2 |
| OpenCL, GTX 1660 Ti, praca ciągła (Windows) | 0,150 | 28,5 |
| OpenCL, GTX 1660 Ti, po bezczynności GPU (Windows) | 0,427 | 10,0 |

- **Poprawność:** wszystkie 525 pomiarów porównanych z wersją sekwencyjną dało wyniki
  identyczne co do bitu.
- **Czas całkowity zmienia obraz:** na Windowsie samo wczytanie CSV trwa ok. 3,3 s, więc
  GPU skraca cały program z 7,66 s tylko do 3,62 s.
- **Najtańsze przyspieszenie to lepszy algorytm:** indeks po czasie i dwóch polach
  przyspiesza jednowątkowe wyszukiwanie 17 razy bez utraty dopasowań (próg 0,8, okno 1 h).
- **Równoległość nie zawsze pomaga:** pojedynczego zapytania nie przyspiesza żadna
  wersja, a MPI przy krótkim oknie czasu prawie nic nie daje (sekcja 5.3).

## 2. Zadanie i metoda

**Dane.** Zdarzenie ma ID, czas, pięć pól kategorycznych (operacja, urządzenie, konto,
źródło, cel) i wektor cech liczbowych z zakresu [0,1].

**Warunek czasu.** Kandydat ma inne ID niż zapytanie, nie jest od niego późniejszy
i mieści się w oknie historii.

**Podobieństwo.** Średnia ważona zgodności pól (0 lub 1) i podobieństwa cech
`1 − średnia |a − b|`. Domyślnie wszystkie wagi są równe 1. Kody kategorii porównujemy
tylko na równość, bo ich kolejność nic nie znaczy.

**Wynik.** `top-k` zwraca k najlepszych zdarzeń, `threshold` wszystkie powyżej progu.
Remisy rozstrzyga czas (nowsze pierwsze), potem ID.

| Wersja | Podział pracy | Synchronizacja i komunikacja |
| --- | --- | --- |
| Sekwencyjna | Każde zapytanie z całą historią | Brak; punkt odniesienia |
| OpenMP | Zapytania między wątki, `schedule(dynamic)` | Historia tylko do odczytu, każdy wątek pisze do własnego wyniku, bez blokad |
| MPI | Historia między procesy w ciągłych blokach | Rozgłoszenie zapytań, rozesłanie bloków, scalenie wyników na randze 0 |
| OpenCL | Kafle zapytania × historia na GPU | Osobny kopiec na work-item i scalanie na GPU; w trybie progu wspólny bufor z licznikiem atomowym |

Pełnej macierzy podobieństw nie przechowuje żadna wersja. Szczegóły techniczne są
w [CAPSULE.md](../CAPSULE.md).

## 3. Poprawność

- Każdą wersję porównujemy z sekwencyjną: ID, kolejność, czasy i dokładne wartości
  podobieństwa, w obu trybach.
- Testy obejmują puste zbiory, remisy, granice okna i progu, `k = 0`, `k` większe od
  liczby kandydatów, zero cech i błędne dane.
- Referencję sprawdza niezależna implementacja wzoru z pełnym sortowaniem. Tolerancja
  tego porównania wynosi 1e-12.
- **Zmienny przecinek na GPU:** domyślnie OpenCL może połączyć mnożenie z dodawaniem
  w jedną operację z jednym zaokrągleniem. Po usunięciu wyłączającej to dyrektywy
  `FP_CONTRACT OFF` nasz test wykrył inne wartości niż na CPU.

## 4. Metodyka pomiarów

| Element | Ustawienie |
| --- | --- |
| Procesor | Intel Core i5-10400F, 6 rdzeni, 12 wątków |
| Karta graficzna | NVIDIA GeForce GTX 1660 Ti, sterownik 621.24 |
| Windows 11 | MinGW GCC 16.2: sekwencyjna, OpenMP, OpenCL |
| WSL2 Ubuntu | GCC 15.2, Open MPI 5.0.10: sekwencyjna, OpenMP, MPI |
| Budowanie | Release |
| Dane | Generator, seed 1337, 4 cechy, o ile nie podano inaczej |
| Powtórzenia | Rozgrzewka i 7 pomiarów (5 przy skali historii, cech, pamięci i preselekcji); mediana i min–max |

- **Czas obliczeń (`core_s`)** to jedno wywołanie dla wszystkich zapytań, z walidacją
  danych. W MPI zawiera komunikację, w OpenCL transfery. Nie zawiera uruchomienia MPI
  ani przygotowania GPU (0,13 s).
- **Czas całkowity (`total_s`)** dodaje odczyt i zapis CSV w pamięci oraz przygotowanie GPU.
- **Dwa środowiska:** OpenCL nie działa na naszej karcie w WSL, a MPI zmierzyliśmy
  właśnie tam. Przyspieszenie liczymy więc zawsze względem wersji sekwencyjnej z tego
  samego środowiska.
- **MPI jest lokalne:** wszystkie procesy działały na jednym komputerze. To nie jest
  pomiar klastra.
- Podczas pomiarów w tle działały zwykłe programy użytkownika.

Wszystkie tabele z rozrzutem: [summary.md](../benchmarks/results/t14/summary.md).

## 5. Wyniki wydajności

### 5.1. Skalowanie na CPU

| p | OpenMP Windows S / E | OpenMP WSL S / E | MPI WSL S / E |
| --- | --- | --- | --- |
| 2 | 2,04 / 1,02 | 1,76 / 0,88 | 1,82 / 0,91 |
| 4 | 3,89 / 0,97 | 3,31 / 0,83 | 3,01 / 0,75 |
| 6 | 5,42 / 0,90 | 4,44 / 0,74 | 4,08 / 0,68 |
| 8 | 6,37 / 0,80 | 5,47 / 0,68 | 5,01 / 0,63 |
| 12 | 7,57 / 0,63 | 6,88 / 0,57 | 6,24 / 0,52 |

S(p) to przyspieszenie względem wersji sekwencyjnej, E(p) = S(p)/p. Efektywność spada
wyraźniej powyżej 6 wątków, bo procesor ma 6 fizycznych rdzeni, a kolejne wątki dzielą
ich zasoby. Wartość nieco powyżej 1 dla dwóch wątków mieści się w rozrzucie pomiarów.

![Skalowanie OpenMP](../benchmarks/results/t14/plots/windows_skalowanie_openmp.png)
![Skalowanie MPI](../benchmarks/results/t14/plots/wsl_skalowanie_mpi.png)

### 5.2. OpenCL

- **Transfery nie są wąskim gardłem:** ze 150 ms kernele zajmują 120 ms, a wysłanie
  i odbiór danych razem poniżej 4 ms.
- **Grupa robocza:** rozmiar 1 daje 6,43 s, a 64 tylko 0,25 s. Przy małych grupach
  większość jednostek GPU czeka bezczynnie.
- **Kafel zapytań** ma znaczenie: 16 zapytań daje 0,69 s, 1024 zapytania 0,27 s. Kafel
  historii od 16 384 zdarzeń wzwyż prawie nic nie zmienia.
- **Taktowanie:** po bezczynności GPU obniża zegar, przez co ten sam pomiar trwa 0,43 s
  zamiast 0,15 s. Dlatego podajemy obie wartości.
- **Więcej cech zmniejsza przewagę GPU:** od 12,8× przy jednej cesze do 6,5× przy 64,
  gdzie OpenMP osiąga 8,1×. Prawdopodobna przyczyna to wolne obliczenia `double` na
  kartach konsumenckich; nie mierzyliśmy tego osobno.

![Grupa robocza](../benchmarks/results/t14/plots/opencl_grupy.png)
![Podział czasu OpenCL](../benchmarks/results/t14/plots/opencl_czas.png)

### 5.3. Kiedy MPI nie przyspiesza

W trybie progu z oknem 36 000 s sześć procesów dało przyspieszenie 1,01. Historia jest
uporządkowana według czasu i dzielona na ciągłe bloki, więc prawie wszyscy kandydaci
trafiają do ostatniego procesu. Sprawdziliśmy to, tasując wiersze historii. Wyniki
wyszukiwania pozostały identyczne:

| Kolejność historii | T(1) [s] | T(6) [s] | S(6) |
| --- | --- | --- | --- |
| Według czasu | 1,472 | 1,368 | 1,08 |
| Przetasowana | 2,018 | 0,942 | 2,14 |

Naturalnym ulepszeniem jest podział cykliczny (co p-te zdarzenie). Nie zaimplementowaliśmy
go. W tym samym teście OpenMP z 6 wątkami osiąga 4,8×, bo dzieli zapytania.

### 5.4. Skala historii

Czas rośnie w przybliżeniu proporcjonalnie do historii, a przyspieszenie CPU jest stabilne
od 25 000 do 400 000 zdarzeń: OpenMP 6,2–7,2×, MPI z 6 procesami 3,7–4,0×. Wynik GPU
waha się między 7,9 a 13,6×, głównie przez zmiany taktowania opisane wyżej.

![Skala historii](../benchmarks/results/t14/plots/historia.png)

### 5.5. Opóźnienie pojedynczego zapytania

1000 osobnych wywołań po jednym zapytaniu, historia 200 000 zdarzeń:

| Wersja | Mediana [ms] | P95 [ms] |
| --- | --- | --- |
| Sekwencyjna, samo wyszukiwanie (Windows) | 4,9 | 5,1 |
| Sekwencyjna, całe wywołanie (Windows) | 24,1 | 25,8 |
| OpenMP, 12 wątków (Windows) | 24,4 | 26,0 |
| OpenCL (Windows) | 66,7 | 69,6 |
| Sekwencyjna, całe wywołanie (WSL) | 18,8 | 19,4 |
| MPI, 6 procesów (WSL) | 23,4 | 28,6 |

Większość czasu wywołania to walidacja całej historii. OpenMP dzieli zapytania, więc przy
jednym nie ma czego dzielić. OpenCL i MPI za każdym razem przesyłają całą historię.
Wersje równoległe opłacają się dopiero przy przetwarzaniu wielu zapytań naraz.

### 5.6. Pamięć

| Historia | Sekwencyjna i OpenMP | MPI, 6 procesów (suma) | OpenCL |
| --- | --- | --- | --- |
| 100 000 | 65–67 MiB | 196 MiB | 177 MiB + 8 MiB na GPU |
| 400 000 | 236–237 MiB | 412 MiB | 348 MiB + 28 MiB na GPU |

To szczytowa pamięć procesu pomiarowego, razem z tekstem CSV. Pamięć rośnie liniowo
z historią. OpenMP nie kopiuje historii, a MPI i OpenCL płacą stały koszt bibliotek oraz
przechowują kopie danych.

## 6. Jakość wyników

Generator tworzy serie powiązanych zdarzeń ukryte w tle. Etykiety wynikają ze scenariusza,
a nie z naszej miary. Wyniki to średnia z 5 seedów, okno 1 h, 20 000 zdarzeń i 400 zapytań,
z których połowa należy do tła.

| Ustawienie | Precision | Recall | F1 |
| --- | --- | --- | --- |
| k = 5 | 0,44 | 0,47 | 0,45 |
| k = 10 | 0,36 | 0,79 | 0,50 |
| k = 20 | 0,23 | 0,99 | 0,37 |
| próg 0,4 | 0,37 | 0,94 | 0,53 |
| próg 0,6 | 0,41 | 0,73 | 0,52 |
| próg 0,8 (domyślny) | 0,34 | 0,35 | 0,34 |

- Domyślny próg 0,8 jest za wysoki dla tych danych; najlepsze F1 dają progi 0,4–0,6.
- Progi 0,5 i 0,6 dają ten sam wynik, podobnie 0,7 i 0,8. Zgodność każdego pola zmienia
  podobieństwo o 1/6, więc wartości skupiają się w kilku grupach.
- Precision obniżają zapytania z tła: nie mają trafnych zdarzeń, ale program i tak zwraca
  dla nich podobne zdarzenia.
- Wszystkie wersje zwracają te same wyniki, więc mają identyczną jakość.

![Jakość a próg](../benchmarks/results/t14/plots/jakosc_prog.png)

## 7. Wstępny wybór kandydatów

Zamiast liczyć podobieństwo do całej historii, indeks wybiera zdarzenia z okna czasu,
które zgadzają się z zapytaniem w co najmniej jednym wybranym polu. Czas obejmuje budowę
indeksu (1 wątek, 200 000 zdarzeń, okno 1 h).

| Wariant | Przyspieszenie: top-10 / próg 0,8 | Utracone dopasowania: top-10 / próg 0,8 |
| --- | --- | --- |
| Sam czas | 5,4 / 8,1 | 0% / 0% |
| Operacja | 16,3 / 18,7 | 43,1% / 33,2% |
| Źródło | 20,5 / 21,5 | 35,7% / 9,8% |
| Operacja lub urządzenie | 15,0 / 17,0 | 10,7% / **0%** |
| Operacja, urządzenie lub konto | 13,4 / 15,6 | 2,1% / 0% |

**Dlaczego dwa pola nic nie gubią przy progu 0,8.** Pominięte zdarzenie różni się w obu
polach, więc jego podobieństwo wynosi najwyżej 4/6 ≈ 0,67. Próg powyżej tej granicy
gwarantuje brak strat. W `top-k` takiej gwarancji nie ma.

Zysk zależy od okna: gdy obejmuje całą historię, sam indeks czasu nie pomaga
(0,7× w top-10), a operacja lub urządzenie daje 6,9× przy progu 0,8.

![Preselekcja](../benchmarks/results/t14/plots/preselekcja.png)

## 8. Ograniczenia

- Dane są syntetyczne. Nie użyliśmy opcjonalnego zbioru CIC IDS2017.
- Jeden komputer i jedna karta graficzna; MPI bez sieci.
- OpenCL i MPI pochodzą z różnych środowisk, więc ich czasów nie należy porównywać wprost.
- Powolnego odczytu CSV na Windowsie (3,3 s wobec 0,4 s w WSL) nie badaliśmy.
- Historia w OpenCL musi zmieścić się w pamięci karty.

## 9. Wnioski

1. Przy wielu zapytaniach i niewielu cechach GPU jest najszybsze, a największą przewagę
   ma w pracy ciągłej. Przy 64 cechach wygrywa OpenMP z 12 wątkami. OpenMP daje ok. 7× przy znacznie mniejszym nakładzie pracy.
2. Sposób podziału danych decyduje o skalowaniu: ciągłe bloki w MPI zawodzą przy krótkim
   oknie czasu, a podział zapytań w OpenMP nie.
3. Ograniczenie liczby porównań przyspiesza jeden wątek bardziej (17×) niż 12 wątków pełne
   przeszukiwanie (7,6×), i to bez strat, jeśli próg jest odpowiednio wysoki.
4. Po przyspieszeniu obliczeń wąskim gardłem staje się wczytywanie danych.

## 10. Jak powtórzyć

Polecenia są w [README.md](../README.md), w części „Powtórzenie eksperymentów z raportu”.
Surowe pliki CSV z konfiguracją każdego pomiaru: `benchmarks/results/t14/`.
