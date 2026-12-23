# CUTE Prolog

**C++ Unification & Tail-call Engine**

CUTE Prolog — компилятор и движок Prolog для Windows, Linux и macOS. Компилятор генерирует C++20 для статических предикатов. Он превращает подходящие хвостовые самовызовы в циклы, специализирует сопоставление термов и индексирует таблицы фактов. Движок также может загружать `.pl` во время исполнения и выполнять динамические клаузы.

## Установка и запуск

Скачайте архив для своей системы из [Releases](https://github.com/imcelery/cute_prolog/releases) или из артефактов [Portable builds](https://github.com/imcelery/cute_prolog/actions/workflows/portable.yml). Распакуйте его и перейдите в корень распакованного каталога. В `bin` лежат `cutepl` и генератор C++ `cutepl-codegen`. В `share/cute-prolog/examples` лежит пример программы.

| Система | Архитектура | Формат |
|---|---|---|
| Windows | x64 | ZIP |
| Linux | x64, сборка на Ubuntu 22.04 | tar.gz |
| macOS 13.3 и новее | Apple Silicon и Intel, отдельные архивы | tar.gz |

На Linux и macOS:

```sh
./bin/cutepl --version
./bin/cutepl share/cute-prolog/examples/routes.pl --query 'route(moscow, X).'
```

На Windows:

```powershell
./bin/cutepl.exe --version
./bin/cutepl.exe share/cute-prolog/examples/routes.pl --query "route(moscow, X)."
```

В ответ придут `kazan`, `tver` и `samara`. Чтобы запускать команду из любой папки, добавьте распакованный `bin` в `PATH`. Запуск без `--query` открывает интерактивный режим, в том числе после загрузки файла. Вводите по одной цели на строку с точкой в конце. Чтобы закончить сеанс, введите `halt.`.

```prolog
?- append(A, B, [1,2]).
?- assertz(edge(a,b)).
?- edge(a,X).
```

Перед запросом можно загрузить несколько файлов с помощью повторяющегося `--load FILE`. Пути разрешаются относительно рабочей папки. `--query` печатает все решения, возвращает код 0 при успехе и 1 при неуспехе или ошибке. `halt(N)` возвращает указанный код.

## Сборка из исходников

Нужны Git, CMake 3.21 и компилятор C++20. Для Windows используйте Visual Studio 2022 или [Build Tools](https://visualstudio.microsoft.com/downloads/#build-tools-for-visual-studio) с MSVC x64 и Windows SDK. Для Linux подойдёт GCC 11 или новее. Для macOS нужен актуальный Apple Clang из Xcode или Command Line Tools.

```sh
git clone https://github.com/imcelery/cute_prolog.git
cd cute_prolog
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
cmake --install build --config Release --prefix ./install
```

Команды работают и в Windows. Если установлено несколько генераторов, укажите `-G "Visual Studio 17 2022" -A x64` при первом запуске CMake. Готовая команда появится в `install/bin`.

```sh
./install/bin/cutepl examples/routes.pl --query 'route(moscow, X).'
```

Для предварительной компиляции передайте `-DCUTE_PROLOG_SOURCES=examples/routes.pl` при конфигурации CMake. После пересборки `cutepl` уже содержит эти правила и может выполнить `--query "route(moscow, X)."` без загрузки файла. Для нескольких исходников, включая файлы импортов, передайте список через точку с запятой в одном аргументе. Существующий скрипт `bench/build-prolog.ps1 -Source ...` по-прежнему подходит для Windows.

Чтобы собрать локальный архив:

```sh
cpack --config build/CPackConfig.cmake -C Release -B build/dist
```

Документация описывает [архитектуру и покрытие языка](bench/NATIVE.md) и [поддерживаемые возможности и расхождения](bench/NATIVE-SURFACE.md). Совместимость с полным набором ISO и расширениями SWI ещё предстоит проверить.

## Где CUTE быстрее

В последнем локальном сравнении CUTE выиграл по медиане в **31 из 32** нагрузок против SWI, **29 из 32** против GNU и **28 из 32** против обоих. На рекурсии результат составил **7 из 7**, на арифметике, управлении и динамической базе — **10 из 10** против обоих.

| Нагрузка | CUTE, мс | SWI, мс | GNU, мс | Выигрыш над SWI |
|---|---:|---:|---:|---:|
| Разворот списка с перебором элементов | **3,03** | 53,50 | 18,50 | **17,6×** |
| `cut` с перебором справа | **1,96** | 26,00 | 9,50 | **13,3×** |
| Локальные и квалифицированные вызовы | **5,68** | 42,50 | 31,50 | **7,5×** |
| Повторный вызов динамического правила | **4,20** | 15,50 | 15,50 | **3,7×** |
| Сбор и сортировка через `setof/3` | **3,54** | 9,00 | 6,00 | **2,5×** |
| Разбор через `phrase/2` | **8,08** | 16,00 | 11,00 | **2,0×** |

## Где CUTE уступает

| Нагрузка | CUTE, мс | Лучший результат |
|---|---:|---:|
| Связка `reverse/2`, `select/3`, `length/2`, `last/2` | 13,90 | **8,00 мс GNU** |
| Чтение составных термов через `read/1` | 5,35 | **5,00 мс SWI** |
| Открытие, запись, дозапись и чтение файла | 218,22 | **214,50 мс GNU** |
| Бинарный поток с возвратом позиции | 38,09 | **37,00 мс GNU** |

Разброс повторов пересекался на чтении термов и обоих файловых тестах. В отдельном сценарии длинной унификации динамически созданных термов CUTE занял примерно **270 мс**, SWI — **207 мс**. Этот замер включал запуск процесса и имел большой разброс.

Стенд основных замеров: Windows x64, Intel Core i7-12650H, SWI-Prolog 11.0.3 и GNU Prolog 1.5.0. Таблицы показывают медианы шести повторов после прогрева. Замеры исполнения исключают компиляцию. Для GNU модульный сценарий разворачивает имена в префиксы. Скорость зависит от запроса, данных и оборудования.

Полные таблицы с медианой и диапазоном повторов: [рекурсия](bench/reference/recursive.csv), [арифметика, управление и динамическая база](bench/reference/features.csv), [модули, списки и ввод-вывод](bench/reference/surface.csv).

## Как повторить сравнение

Установите [SWI-Prolog](https://www.swi-prolog.org/download/stable) и [GNU Prolog](https://www.gprolog.org/#download) для Windows x64. Скрипты принимают пути к установленным `swipl.exe` и `gplc.exe`. По умолчанию они ищут их в `.tools/swi/bin` и `.tools/gnu/bin`.

```powershell
$swi = 'C:/Program Files/swipl/bin/swipl.exe'
$gnu = 'C:/Program Files/GNU Prolog/bin/gplc.exe'
./bench/run-native-surface.ps1 -Swi $swi -GnuCompiler $gnu
./bench/run-native-features.ps1 -Swi $swi -GnuCompiler $gnu
./bench/run-recursive.ps1 -Native -Swi $swi -GnuCompiler $gnu
```

Укажите свои пути установки. Для фиксации логического процессора можно передать `-LogicalCpu 2` каждому скрипту, если этот процессор доступен. Текущие результаты сохраняются в `bench/out/*-summary.csv`.

## CI/CD

[Portable builds](.github/workflows/portable.yml) собирает CUTE для четырёх платформ, проверяет CLI, загрузку файлов и предварительно скомпилированные правила, затем распаковывает каждый архив и запускает запрос из установленного примера. На тегах вида `v0.1.0` все четыре проверенных архива публикуются в GitHub Releases.

[Windows CI](.github/workflows/windows.yml) дополнительно прогоняет проверки движка и четыре контрольных бенчмарка. Лимит **250 мс на нагрузку** ловит крупные регрессии на GitHub-hosted runner. Для сравнения со SWI и GNU используются скрипты выше.

Ту же проверку можно запустить локально из среды MSVC:

```powershell
./bench/ci.ps1
```

Полный отчёт по совместимости, бенчмарки прикладных программ и команда `cutepl --profile profile.csv` описаны в [руководстве по проверкам и профилированию](bench/QUALITY.md).

## Графика

Модуль `library(cute_graphics)` открывает окно, выводит текстуры и рисует простые 3D-сцены с камерой. Он использует raylib 5.5 и включается при сборке.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCUTE_PROLOG_GRAPHICS=ON
cmake --build build --config Release --parallel
./build/cutepl examples/graphics.pl --query 'start.'
```

Для генератора Visual Studio исполняемый файл находится в `build/Release/cutepl.exe`. На Linux для сборки raylib нужны библиотеки разработки X11 и OpenGL. Если CMake не находит установленную raylib, он загружает исходники версии 5.5. Escape закрывает окно демо.

Файл [examples/graphics.pl](examples/graphics.pl) показывает порядок вызовов. Между `begin_frame/3` и `end_frame/0` можно открыть 3D-режим через `begin_3d/6`, нарисовать `cube/7` и `grid/2` и вернуться в 2D через `end_3d/0`. Для PNG и других форматов raylib вызовите `load_texture(Path, Texture)` между кадрами, `draw_texture(Texture, X, Y)` внутри 2D-кадра и `unload_texture(Texture)` после использования. Закрытие окна освобождает оставшиеся текстуры. Операции окна и отрисовки сохраняют эффект при откате Prolog. Подключайте модуль через `use_module(library(cute_graphics))` при загрузке исходников во время исполнения. [API raylib 5.5](https://www.raylib.com/cheatsheet/raylib_cheatsheet_v5.5.pdf)
