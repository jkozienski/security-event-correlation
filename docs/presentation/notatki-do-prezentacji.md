# Notatki do prezentacji

Korelacja podobnych zdarzeń bezpieczeństwa. Czytane spokojnie zajmują około 9–10 minut.

## Slajd 1. Tytuł

Dzień dobry. Nazywam się Mateusz Kierepka i wraz ze mną jest Jakub Kozieński. Zrealizowaliśmy projekt „Korelacja podobnych zdarzeń bezpieczeństwa” z przedmiotu Programowanie równoległe i rozproszone.

## Slajd 2. Cel projektu

Celem projektu było przyspieszenie korelacji, czyli wyszukiwania w historii zdarzeń podobnych do nowego zdarzenia. Zdarzeniem może być na przykład logowanie albo operacja na koncie.

Program bierze nowe zdarzenie i sprawdza historię w zadanym oknie czasu. Zdarzenia późniejsze od zapytania pomijamy, bo w chwili analizy jeszcze nie istniały.

Wynik zwracamy na dwa sposoby: k najbardziej podobnych zdarzeń albo wszystkie, których podobieństwo osiąga próg.

Porównanie każdego zapytania z całą historią jest kosztowne: 1000 zapytań i 200 tysięcy zdarzeń to 200 milionów porównań. Dlatego przygotowaliśmy wersję sekwencyjną jako punkt odniesienia oraz trzy równoległe: OpenMP, MPI i OpenCL.

## Slajd 3. Miara podobieństwa

Zdarzenie opisuje pięć pól kategorycznych oraz wektor cech liczbowych z zakresu od 0 do 1.

Pola kategoryczne porównujemy tylko na równość. Numer urządzenia 7 nie jest bliższy numerowi 8 niż numerowi 100, więc nie wolno liczyć różnicy między kodami.

Cechy liczbowe dają jedną wartość: jeden minus średnia różnica. Podobieństwo to średnia ważona, domyślnie z równymi wagami.

W przykładzie na slajdzie zgadzają się cztery pola z pięciu, a podobieństwo cech wynosi 0,9. Razem daje to 4,9 podzielone przez 6, czyli około 0,82. Przy progu 0,8 to zdarzenie trafia do wyniku.

## Slajd 4. Podział obliczeń

Każdy prostokąt na slajdzie to wszystkie pary: zapytania w wierszach, historia w kolumnach. Wersje różnią się tym, jak dzielą ten prostokąt.

OpenMP dzieli zapytania między wątki. Historia jest wspólna i tylko do odczytu, a każdy wątek zapisuje wynik w osobnym miejscu, więc blokady nie są potrzebne.

MPI dzieli historię między procesy. Każdy proces dostaje co p-te zdarzenie i wszystkie zapytania, a ranga 0 scala częściowe rankingi.

OpenCL liczy kaflami, czyli fragmentami zapytania razy historia. Wybór najlepszych wyników odbywa się na karcie, dlatego nigdy nie przechowujemy pełnej macierzy podobieństw.

## Slajd 5. Poprawność i metodyka

Zanim zaczęliśmy mierzyć czas, sprawdziliśmy poprawność. Każdą wersję porównujemy z sekwencyjną: identyfikatory, kolejność i dokładne wartości podobieństwa. Wszystkie 693 porównane pomiary dały wyniki identyczne co do bitu.

Samą wersję sekwencyjną sprawdza osobna, prosta implementacja wzoru z pełnym sortowaniem.

Na GPU trzeba było wyłączyć łączenie mnożenia z dodawaniem w jedną operację, bo zmieniało zaokrąglenia i test to wykrył.

Główne pomiary to rozgrzewka i siedem powtórzeń, podajemy medianę. OpenCL działał na Windowsie, a MPI w WSL, dlatego przyspieszenie zawsze liczymy względem wersji sekwencyjnej z tego samego środowiska. MPI działało na jednym komputerze, więc nie jest to pomiar klastra.

## Slajd 6. Wydajność

To główny wynik: 200 tysięcy zdarzeń, 1000 zapytań, po 10 najlepszych dopasowań.

Na Windowsie wersja sekwencyjna liczy 4,27 sekundy. OpenMP na 12 wątkach skraca to do 0,56 sekundy, czyli 7,6 raza.

Karta graficzna ma dwa wyniki. W pracy ciągłej liczy 0,15 sekundy, czyli 28,5 raza szybciej. Po okresie bezczynności obniża zegar i przyspieszenie spada do 10 razy.

W WSL OpenMP i MPI na 12 wątkach lub procesach dają po 6,5 raza.

## Slajd 7. Skalowanie

Tutaj punktem odniesienia jest ta sama wersja na jednym wątku lub procesie.

Do czterech wątków OpenMP na Windowsie skaluje się prawie idealnie. Przy sześciu wątkach przyspieszenie wynosi 5,35, a efektywność 0,89.

Powyżej sześciu przyrost jest wolniejszy, bo procesor ma sześć fizycznych rdzeni, a kolejne wątki dzielą ich zasoby. Na dwunastu wątkach OpenMP osiąga 7,47, a lokalne MPI 6,98, przy efektywności około 0,6.

## Slajd 8. Podział historii w MPI

Pierwsza wersja MPI dzieliła historię na ciągłe bloki. Historia jest uporządkowana według czasu, więc przy krótkim oknie prawie wszyscy kandydaci trafiali do ostatniego procesu, a pozostałe czekały.

Potwierdziliśmy to, mieszając kolejność historii: wyniki pozostały takie same, a skalowanie się poprawiło.

Teraz każdy proces dostaje co p-te zdarzenie, a ranga 0 scala gotowe, posortowane listy zamiast sortować wszystko od nowa. Obie zmiany razem podniosły przyspieszenie na sześciu procesach z 1,08 do 3,00.

## Slajd 9. Kiedy GPU nie wygrywa

GPU nie zawsze jest najlepszym wyborem.

W trybie progu, z oknem 36 tysięcy sekund, wynik ma 4,4 miliona dopasowań. Ich uporządkowanie na procesorze zajmuje więcej czasu niż obliczenia na karcie, więc OpenCL przyspiesza tylko 2 razy, a OpenMP 6,6 raza.

Drugi przypadek to pojedyncze zapytanie. OpenMP dzieli zapytania, więc przy jednym nie ma czego dzielić. OpenCL za każdym razem przesyła całą historię i ma medianę 67 milisekund wobec 24 w wersji sekwencyjnej. P95 wynosi odpowiednio 70 i 26 milisekund.

Wersje równoległe opłacają się przy wielu zapytaniach naraz.

## Slajd 10. Pełny czas programu

Do tej pory mówiliśmy o samych obliczeniach. Tutaj jest czas całego programu, z odczytem plików i zapisem wyników.

Na Windowsie poza obliczeniami mijają około 3 sekundy, głównie na wczytywaniu CSV. Tej części nie zrównolegliliśmy, dlatego cały program przyspiesza tylko około 2 razy, także na GPU.

W WSL odczyt jest dużo szybszy i OpenMP skraca cały program 4,3 raza. MPI osiąga 2,9 raza, bo dochodzi uruchomienie i komunikacja procesów.

## Slajd 11. Wstępny wybór kandydatów

Zespół dwuosobowy miał dodatkowo przygotować tani etap wyboru kandydatów. Nasz indeks wybiera z okna czasu tylko zdarzenia, które mają z zapytaniem wspólną operację lub urządzenie.

Przy progu 0,8 nic nie tracimy. Pominięte zdarzenie różni się w obu polach, więc jego podobieństwo to najwyżej 4 z 6, czyli 0,67.

Przy oknie jednej godziny jeden wątek z indeksem był szybszy niż OpenMP na 12 wątkach: 0,056 wobec 0,094 sekundy. Gdy okno obejmuje całą historię, oba rozwiązania są zbliżone.

W trybie top-10 gwarancji nie ma: tracimy 10,7% dopasowań.

## Slajd 12. Jakość wyników

Sprawdziliśmy też, czy znalezione zdarzenia są naprawdę powiązane. Generator ukrywa w tle serie powiązanych zdarzeń i zapisuje etykiety, których wyszukiwanie nie widzi.

Precision mówi, jaka część znalezionych zdarzeń jest trafna, a recall, jaką część trafnych znaleźliśmy.

Domyślny próg 0,8 okazał się dla tych danych za wysoki: recall wynosi 0,35. Przy progu 0,4 rośnie do 0,94, a precision do 0,37.

Precision jest niskie, bo połowa zapytań pochodzi z tła i nie ma żadnych trafnych zdarzeń. Wszystkie wersje zwracają te same wyniki, więc mają taką samą jakość.

## Slajd 13. Wnioski

Wszystkie cztery wersje dają identyczne wyniki, więc porównujemy wyłącznie czas.

Przy wielu zapytaniach i krótkiej liście wyników najszybsze jest GPU. Gdy wyników są miliony, wygrywa OpenMP.

O skalowaniu MPI zdecydował sposób podziału danych, a przy krótkim oknie prosty indeks na jednym wątku okazał się szybszy niż 12 wątków.

Dalsze prace to szybszy odczyt danych na Windowsie, połączenie indeksu z OpenMP oraz pomiar na prawdziwym zbiorze i na kilku komputerach.

Dziękujemy za uwagę.
