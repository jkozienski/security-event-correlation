# Przygotowanie do obrony

Materiał dla obu osób: każda powinna umieć wyjaśnić cały projekt. Liczby i wykresy są
w [raporcie](raport.md).

## Gdzie co jest w kodzie

| Temat | Miejsce |
| --- | --- |
| Miara podobieństwa, okno czasu, kolejność wyników | `common/src/common.cpp`: `similarity`, `in_history_window`, `better_match` |
| Wyszukiwanie dla jednego zapytania (kopiec top-k) | `sequential/src/sequential.cpp`: `search_unchecked` |
| Walidacja przed częścią równoległą | `sequential/src/sequential.cpp`: `validate_batch` |
| OpenMP | `openmp/src/openmp.cpp`: `search_batch_openmp` |
| MPI | `mpi/src/mpi.cpp`: `search_batch_mpi` |
| OpenCL | `opencl/src/kernels.cl` (GPU), `opencl/src/opencl.cpp` (CPU) |
| Preselekcja | `preselection/src/preselection.cpp`: `CandidateIndex` |
| Generator z etykietami | `generator/src/labeled.cpp` |

## Prawdopodobne pytania

**Dlaczego w OpenMP nie ma blokad?**
Wątki tylko czytają historię, a każde zapytanie zapisuje wynik do własnego miejsca.
Sekcja krytyczna służy wyłącznie do przekazania wyjątku.

**Dlaczego `schedule(dynamic)`?**
Koszt zapytań się różni, zwłaszcza w trybie progu, gdzie zmienia się liczba wyników.
Wątek, który skończył, bierze następne zapytanie.

**Dlaczego efektywność spada po 6 wątkach?**
Procesor ma 6 rdzeni. Wątki 7–12 dzielą z innymi te same jednostki obliczeniowe.

**Skąd wiadomo, że scalanie top-k w MPI jest poprawne?**
Zdarzenie z globalnej najlepszej k-tki musi być też w najlepszej k-tce swojego fragmentu.
Wystarczy więc zebrać po k wyników z każdego procesu. W trybie progu zbieramy wszystkie.

**Dlaczego MPI dzieli historię cyklicznie, a nie na bloki?**
Historia jest uporządkowana według czasu, a okno obejmuje jej koniec. Ciągłe bloki dawały
prawie całą pracę ostatniemu procesowi. Przyczynę potwierdziło przetasowanie historii.
Po zmianie podziału i scalania S(6) wzrosło z 1,08 do 3,00.

**Dlaczego MPI jest w tym teście wolniejsze od OpenMP (3,0× wobec 4,5×)?**
Procesy nie mają wspólnej pamięci, więc historię i wszystkie dopasowania trzeba przesłać.
W OpenMP wątki korzystają z tych samych danych.

**Czy to był test klastra?**
Nie. Wszystkie procesy działały na jednym komputerze, bez kosztów prawdziwej sieci.

**Jak GPU wybiera top-k?**
Każdy work-item przegląda część historii i trzyma własny kopiec k wyników. Drugi kernel
scala kopce jednego zapytania. Na CPU wraca najwyżej k wyników na zapytanie.

**Co się dzieje, gdy na GPU braknie miejsca na dopasowania?**
Licznik zlicza też te, które się nie zmieściły. Program dzieli wtedy kafel na pół i liczy
ponownie, więc nic nie ginie.

**Jak uzyskano identyczne wyniki na CPU i GPU?**
Liczymy w `double`, w tej samej kolejności, z wyłączonym łączeniem mnożenia i dodawania.

**Dlaczego nie podajecie efektywności GPU?**
Work-item nie jest odpowiednikiem rdzenia procesora, więc taki iloraz nic by nie znaczył.

**Dlaczego GPU ma dwa wyniki: 10× i 28,5×?**
Po bezczynności karta działa z niższym zegarem. Pierwszy wynik dotyczy pracy
z przerwami, drugi ciągłej.

**Skąd wiadomo, które zdarzenia są naprawdę powiązane?**
Generator tworzy serie według scenariusza i zapisuje etykiety w osobnym pliku.
Wyszukiwanie ich nie widzi.

**Dlaczego precision jest niskie?**
Połowa zapytań pochodzi z tła i nie ma trafnych zdarzeń, a tło celowo przypomina serie.

**Kiedy preselekcja na pewno nic nie gubi?**
Gdy próg jest wyższy od największego podobieństwa pominiętego zdarzenia. Dla dwóch pól
i równych wag to 4/6.

**Jak liczony jest P95?**
Z 1000 osobnych zapytań, metodą nearest-rank: wartość na pozycji 950 po posortowaniu.

## Co można by poprawić

- Jednorazowa walidacja i wysłanie historii przy wielu kolejnych wywołaniach.
- Połączenie preselekcji z OpenMP.
- Szybszy odczyt CSV na Windowsie.
- Pomiar na prawdziwym zbiorze danych i na kilku komputerach.
