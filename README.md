# KangarooGUI — Pollard's kangaroo for secp256k1 (Windows GUI, CUDA + CPU)

A Win32 GUI implementation of Pollard's kangaroo method for **secp256k1**
(the same idea as the `webKang.html` page): the **GPU computes the jumps**,
the **CPU builds the distinguished-point (DP) maps and verifies collisions**,
so the private key is recovered on the fly and checked with `GetPub(x) == Q`.

![KangarooGUI](docs/screenshot_en.png)

## Features

* **Input modes** — private `x`, compressed `Q` (02/03 + 64 hex), `Q.X`/`Q.Y`
  (Y may be empty → even Y), automatic range from `x` (`[2^(b-1), 2^b)`).
* **Two engines** — CUDA (batch inversion, DP filter on the device) and a CPU
  fallback/benchmark path; both are covered by the self-test.
* **Jump table** — 7 shapes (`2^i`, geometric, permutation, inversion, random
  `2^e`, uniform scalars, capped `2^i`), 8 position-selection rules
  (`x mod K`, `clz`, `hash64(x)`, alternating halves, bits 32..63, limb fold,
  popcount, golden-ratio multiply), plus a **table editor** for arbitrary
  scalars (jumps do not have to be powers of two).
* **Herd placement** — Tame window (`k/8` of the range) with its own start
  (`s/8`), symmetric Wild offsets `0, ±d, ±2d…` (`d = W/ceil(Wild/2)` or a
  narrowed `W/524288 … W/1024`), or fully random starts.
* **Random source** — `auto` (RDRAND when the CPU supports it, else the OS
  CSPRNG), `RDRAND`, `BCryptGenRandom`, `Mersenne Twister`; a fresh seed per run.
* **Visualisation** — scalar circle (Tame/Wild/x, points outside the range are
  pinned to the seam, counter of out-of-range kangaroos) and the whole group
  order `[1, N)` in `2^k` sectors, colour log, progress/ETA/speed, `found.txt`.
* **Bilingual UI** — English (default) and Russian, switchable on the fly;
  the whole report is localised. `About` window shows the version and the
  BTC donation address (with a copy button).
* **Self-test** — `--selftest` runs 35+ cases: CPU R/L/dp0/random, GPU and
  GPU-DP herds up to 32768+32768, jump-table/rule consistency, Tame-window and
  Wild-step variants, three auto-tuned ranges, RNG sanity.

| Scalar circle + report (EN) | Russian UI | Jump table editor |
|---|---|---|
| ![](docs/screenshot_en.png) | ![](docs/screenshot_ru.png) | ![](docs/table_editor.png) |

## Requirements

* Windows 10/11 x64
* Visual Studio 2022 (C++ tools) — `build.bat` finds `vcvars64.bat` itself
* NVIDIA GPU + CUDA Toolkit 11/12/13 (`nvcc`); CPU-only mode works without a GPU
  (uncheck *Use GPU*)

## Build

```bat
build.bat            :: -> bin\KangarooGUI.exe
build.bat test       :: build + run --selftest and print the report
```

or with CMake:

```bat
cmake -B build -DCMAKE_CUDA_ARCHITECTURES=75
cmake --build build --config Release
```

(`75` = Turing; use `86`/`89`/`120` for newer cards or set `CMAKE_CUDA_ARCHITECTURES`.)

## Run

```bat
KangarooGUI.exe              :: GUI
KangarooGUI.exe --selftest   :: self-test, writes bin\selftest_report.txt
KangarooGUI.exe --gpu-bench  :: engine throughput benchmark
KangarooGUI.exe --ksweep     :: K sweep over herd sizes (research)
```

In the GUI: fill `x` (or `Q`), press **Auto-parameters**, press **Start**.
The log shows the full report (input, range, parameters, expectation, result,
comparison with theory); the found key is appended to `bin\found.txt`.

## How it works (short)

All kangaroos jump using one shared table; the table position is a
deterministic function of the point (`x mod K`, `clz`, `hash64(x)`, …), so two
walks that meet in the same point continue together. Every DP (low `dpBit`
bits of X are zero) is stored in the Tame or Wild map; when the same X appears
in both maps, the key candidate is `±(tameTrack − wildTrack) − wildOffset` and
is verified with `GetPub(candidate) == Q`. Expected work ≈ `2·√W` jumps with
sane `K` and `dpBit` (`W = max − min`).

## Performance (GTX 1660 SUPER, 22 SM)

| range | herd | K | dp | jumps | time | work / `2·√W` |
|---|---|---|---|---|---|---|
| 2^30 | 8192 | 32 | 2 | 98 K | **8 ms** | 1.5 |
| 2^34 | 8192 | 35 | 5 | 3.2 M | **51 ms** | 12 |
| 2^40 | 8192 | 38 | 8 | 10.6 M | **84 ms** | 5 |

Raw engine throughput: ~430 M jumps/s (GPU-DP, batch `G≥4`), ~3 M/s on the CPU.

## Notes

* Use it only for keys you are allowed to search (own wallets, CTF, research).
* The tool is a solver, not a wallet: it never signs or broadcasts anything.
* Memory grows with the number of DP entries (`E[memory]` is printed in the log).

## Credits & license

* GPLv3 — see [LICENSE](LICENSE). The program links GPLv3 code, so the whole
  project is GPLv3.
* `lib/` (Int/IntMod/IntGroup/Random/Timer/SerialPort, `GPU/GPUMath.h`) comes
  from **VanitySearch** by Jean Luc PONS (GPLv3).
* The jump-table idea, Tame/Wild placement and the circle/histogram
  visualisation follow the original **webKang.html** page; the herd-size
  scaling was inspired by **RCKangaroo**.

**Donations (BTC):** `1Eifq7WGfTjLUF6jbdoK9BMqYJ69nEfo7m`

---

# Русская версия

## KangarooGUI — метод Полларда («кенгуру») для secp256k1 (Windows GUI, CUDA + CPU)

Win32-приложение с графическим интерфейсом: **видеокарта быстро считает
точки (прыжки)**, **CPU строит карты выделенных точек (DP), ищет коллизии и
восстанавливает ключ**, проверяя его через `GetPub(x) == Q`. Идея и раскладка —
как в веб-версии `webKang.html`.

![KangarooGUI](docs/screenshot_ru.png)

## Возможности

* **Три режима ввода** — приватный `x`, compressed `Q` (02/03 + 64 hex),
  `Q.X`/`Q.Y` (Y можно оставить пустым → чётный Y); диапазон `[2^(b-1), 2^b)`
  подставляется автоматически из `x`.
* **Два движка** — CUDA (групповая инверсия, DP-фильтр на карте) и CPU
  (batch-инверсия, используется как запасной и для отладки); оба проверяются
  в самотесте.
* **Таблица прыжков** — 7 форм (`2^i`, геом., перестановка, инверсия, случайные
  `2^e`, равномерные скаляры, `2^i` с потолком) и 8 правил выбора позиции
  (`x mod K`, `clz`, `hash64(x)`, чередование половин, биты 32..63, свёртка,
  popcount, золотое умножение) + **редактор таблицы** с произвольными
  скалярами (прыжок не обязан быть степенью двойки).
* **Раскладка стада** — окно Tame (`k/8` диапазона) и его старт (`s/8`),
  симметричные смещения Wild `0, ±d, ±2d…` (`d = W/ceil(Wild/2)` или суженное
  `W/524288 … W/1024`), либо полностью случайные старты.
* **Источник случайности** — `авто` (RDRAND, если процессор умеет, иначе ОС),
  `RDRAND`, `BCryptGenRandom`, `Mersenne Twister`; новый seed на каждый запуск.
* **Визуализация** — круг скаляров (Tame/Wild/x, точки вне диапазона
  прижимаются к шву + счётчик «вне»), полоса `[1, N)` по секторам `2^k`,
  цветной лог, прогресс/ETA/скорость, `found.txt` с найденным ключом.
* **Два языка** — английский (по умолчанию) и русский, переключение на лету,
  отчёт тоже переводится. Окно `О программе` — версия и BTC-адрес для доната
  (с кнопкой копирования в буфер).
* **Самотест** — `--selftest`: 35+ кейсов (CPU R/L/dp0/random, GPU и GPU-DP
  стада до 32768+32768, согласованность таблиц/правил, варианты окна Tame и
  шага Wild, три авто-прогона, проверка ГСЧ).

## Требования

* Windows 10/11 x64
* Visual Studio 2022 (C++ tools) — `build.bat` сам находит `vcvars64.bat`
* NVIDIA GPU + CUDA Toolkit 11/12/13 (`nvcc`); можно работать без GPU
  (снять галочку «Использовать GPU»)

## Сборка

```bat
build.bat            :: -> bin\KangarooGUI.exe
build.bat test       :: сборка + --selftest с печатью отчёта
```

или через CMake:

```bat
cmake -B build -DCMAKE_CUDA_ARCHITECTURES=75
cmake --build build --config Release
```

## Запуск

```bat
KangarooGUI.exe              :: интерфейс
KangarooGUI.exe --selftest   :: самотест, пишет bin\selftest_report.txt
KangarooGUI.exe --gpu-bench  :: замер скорости движков
KangarooGUI.exe --ksweep     :: перебор K по размерам стада (исследование)
```

В интерфейсе: введите `x` (или `Q`), нажмите **Auto-параметры**, затем
**Старт**. В логе появится полный отчёт (данные, диапазон, параметры,
ожидание, результат, сравнение с теорией); найденный ключ дописывается в
`bin\found.txt`.

## Как это работает (коротко)

Все кенгуру прыгают по общей таблице, позиция выбирается из точки
детерминированно — встретившись в одной точке, они дальше идут одинаково.
Каждая DP-точка (младшие `dpBit` бит X нулевые) попадает в карту Tame или
Wild; при совпадении X в обеих картах кандидат ключа
`±(трек Tame − трек Wild) − смещение Wild` проверяется через
`GetPub(candidate) == Q`. Ожидаемая работа ≈ `2·√W` прыжков при разумных
`K` и `dpBit`.

## Производительность (GTX 1660 SUPER, 22 SM)

| диапазон | стадо | K | dp | прыжков | время | работа / `2·√W` |
|---|---|---|---|---|---|---|
| 2^30 | 8192 | 32 | 2 | 98 тыс | **8 мс** | 1.5 |
| 2^34 | 8192 | 35 | 5 | 3.2 млн | **51 мс** | 12 |
| 2^40 | 8192 | 38 | 8 | 10.6 млн | **84 мс** | 5 |

Чистая скорость движка: ~430 млн прыжков/с (GPU-DP, batch `G≥4`), ~3 млн/с на CPU.

## Примечания

* Используйте только для ключей, которые вам разрешено искать (свои кошельки,
  CTF, исследования).
* Это решатель, а не кошелёк: он ничего не подписывает и не отправляет.
* Память растёт с числом DP-записей (`E[memory]` печатается в логе).

## Благодарности и лицензия

* GPLv3 — см. [LICENSE](LICENSE) (проект линкует GPLv3-код, поэтому целиком GPLv3).
* `lib/` (Int/IntMod/IntGroup/Random/Timer, `GPU/GPUMath.h`) — из
  **VanitySearch** (Jean Luc PONS, GPLv3).
* Идея таблицы прыжков, раскладка Tame/Wild и визуализация (круг/гистограмма) —
  из оригинальной страницы **webKang.html**; масштабирование стада —
  по мотивам **RCKangaroo**.

**Донат (BTC):** `1Eifq7WGfTjLUF6jbdoK9BMqYJ69nEfo7m`

