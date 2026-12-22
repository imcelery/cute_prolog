# CUTE Prolog

**C++ Unification & Tail-call Engine**

CUTE Prolog — компилятор и движок Prolog для Windows x64. Компилятор генерирует C++20 для статических предикатов. Он превращает подходящие хвостовые самовызовы в циклы, специализирует сопоставление термов и индексирует таблицы фактов. Движок также может загружать `.pl` во время исполнения и выполнять динамические клаузы.

## Установка и запуск

Готовый `cutepl.exe` входит в артефакт **cute-prolog-windows-x64** успешной сборки в [Actions](https://github.com/imcelery/cute_prolog/actions). Для версий с тегом архив публикуется в [Releases](https://github.com/imcelery/cute_prolog/releases).

```powershell
./cutepl.exe --query "X is 40+2."
./cutepl.exe
```

В интерактивном режиме вводите по одной цели на строку с точкой в конце. Движок печатает все решения. Чтобы закончить сеанс, введите `halt.`.

```prolog
?- append(A, B, [1,2]).
?- assertz(edge(a,b)).
?- edge(a,X).
```

Можно загрузить программу и задать цель одной командой. Пути разрешаются относительно рабочей папки.

```powershell
./cutepl.exe --query "consult('bench/native-consult-fixture.pl'), loaded_score(X)."
```

## Сборка из исходников

Установите Git, PowerShell 7 и Visual Studio 2022 или [Build Tools](https://visualstudio.microsoft.com/downloads/#build-tools-for-visual-studio) с компонентами **Desktop development with C++**, MSVC x64 и Windows SDK. Откройте **x64 Native Tools Command Prompt for VS 2022** и запустите в нём `pwsh`.

```powershell
git clone https://github.com/imcelery/cute_prolog.git
cd cute_prolog
./bench/build-prolog.ps1
./bench/out/prolog.exe --query "member(X,[1,2,3])."
```

Для предварительной компиляции передайте исходники параметром `-Source`. Скрипт создаёт `bench/out/standalone/program.cpp` и собирает новый `bench/out/prolog.exe`. Модульные зависимости из исходников загружаются при генерации.

```powershell
./bench/build-prolog.ps1 -Source bench/native-ops-client.pl
./bench/out/prolog.exe --query "native_ops_client:client_value(X)."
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

[Windows CI](.github/workflows/windows.yml) собирает автономный и предварительно скомпилированный варианты, проверяет загрузку модулей, ошибки, циклическую унификацию, ответы и контрольные суммы. Он замеряет четыре нагрузки и публикует медианы в отчёте запуска. Лимит **250 мс на нагрузку** ловит крупные регрессии на GitHub-hosted runner. Для прямого сравнения со SWI и GNU используются скрипты выше.

Ту же проверку можно запустить локально из среды MSVC:

```powershell
./bench/ci.ps1
```

На тегах вида `v0.1.0` успешная сборка публикует архив Windows x64. Обычная сборка сохраняет `cutepl.exe` и файл замеров в артефактах Actions. [Артефакты GitHub Actions](https://docs.github.com/en/actions/concepts/workflows-and-actions/workflow-artifacts)
