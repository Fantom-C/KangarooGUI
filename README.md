# KangarooGUI — Pollard's kangaroo for secp256k1 (Windows GUI, CUDA + CPU)

**Version 1.1** · A Win32 GUI implementation of Pollard's kangaroo method for
**secp256k1** (the same idea as the `webKang.html` page): the **GPU computes the
jumps**, the **CPU builds the distinguished-point (DP) maps and verifies
collisions**, so the private key is recovered on the fly and checked with
`GetPub(x) == Q`.

![KangarooGUI](docs/screenshot_en.png)

## Quick start (prebuilt, no toolchain needed)

`bin/KangarooGUI.exe` is a self-contained build: **static CUDA runtime**
(no `cudart64_*.dll` next to it) and a **fat binary** for every GPU generation
the CUDA 13 toolchain can target:

| SASS / PTX | GPUs |
|---|---|
| `sm_75` | Turing — GTX 16xx, RTX 20xx, T4 |
| `sm_80` | Ampere — A100, A30 |
| `sm_86` | Ampere — RTX 30xx, A10, A40, RTX A-series |
| `sm_89` | Ada — RTX 40xx, L4, L40 |
| `sm_90` | Hopper — H100 / H200 |
| `sm_100` | Blackwell — B100 / B200 (data centre) |
| `sm_120` + `compute_120` PTX | Blackwell — RTX 50xx (and future revisions via JIT) |

Maxwell / Pascal / Volta are **not** in that list because CUDA 13 itself dropped
them; build from source with CUDA 11/12 if you need a `sm_50…sm_70` binary
(the sources have no architecture-specific code).

Just run `bin\KangarooGUI.exe` — it needs only an NVIDIA driver (any recent one).
Without a GPU, uncheck *Use GPU* and the CPU engine takes over.

## Changelog

### 1.1
* **EC arithmetic rewritten** (Jacobian coordinates + a precomputed `d·16^w·G`
  table): `GetPub()` **572 µs → 16.5 µs (×35)**, so a herd of 200 000 + 200 000
  starts in seconds instead of minutes. New `--ec-bench` prints the numbers
  (`ec_bench.txt`).
* Wild start points are now **walked with EC additions** (one `k*G` per herd
  instead of one per kangaroo).
* **Custom Wild step** field: full-width row under *Sym. Wild step*, takes the
  step `d` itself (decimal or `0x…`, up to 256 bits) — x = 100 with d = 2 gives
  100, 98, 102, 96, 104…; presets extended to `W/4194304 … W/256`.
* **Circle settings** (points sampled per herd, dot size) applied live, and the
  double-thinning bug that made the ring look randomly sparse is fixed.
* Jump-table exponents beyond `2^64` (up to `2^255`) work as intended; a jump
  larger than the search range is reported in the log.
* `lib/` cleaned: only Int/IntMod/IntGroup + `GPU/GPUMath.h` remain (Random/MT,
  Timer, SerialPort, Base58, Bloom, Point, SECP256k1, the GPU copy and the
  KeyHunt front-end were unused and are gone). `Int` is zero-initialised in its
  default constructor; dead `Rand()` / `IsProbablePrime()` / `Check()` removed.
* **Fat binary** (sm_75/80/86/89/90/100/120) + static CUDA runtime, shipped in
  `bin/`; build is warning-free.

### 1.0
* First release.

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
* **Herd size** — no 65 536 cap any more: up to **2 000 000** Tame and
  **2 000 000** Wild (4 000 000 in total is the only guard; memory is the
  real limit). **jumps/step** accepts any value up to 2·10⁹ and is used
  exactly as entered — nothing is reduced. The **split J** checkbox (next to
  *Use GPU*, on by default) splits a huge step into several kernel launches to
  avoid the driver watchdog (TDR); uncheck it to run the whole step in one
  launch (the log then warns about the estimated launch time).
* **Herd placement** — Tame window (`k/8` of the range) with its own start
  (`s/8`), symmetric Wild offsets `0, ±d, ±2d…` (`d = W/ceil(Wild/2)`, a preset
  `d = W/N` with `N = 4194304 … 256`, or the last list item *custom step*: the
  field under the list takes an absolute `d` — decimal or 0x…, up to 256 bits —
  so x = 100 with d = 2 starts the herd at 100, 98, 102, 96, 104…), or fully
  random starts.
* **Random source** — `auto` (RDRAND when the CPU supports it, else the OS
  CSPRNG), `RDRAND`, `BCryptGenRandom`, `Mersenne Twister`; a fresh seed per run.
* **Visualisation** — scalar circle (Tame/Wild/x, points outside the range are
  pinned to the seam, counter of out-of-range kangaroos; the strip under the
  circle tunes the sample density per herd — auto 2000 or 500…32000 — and the
  dot size 1–4 px, both applied live during a search) and the whole group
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

About window (version 1.1): ![](docs/about.png)

## Requirements

* **Prebuilt `bin/KangarooGUI.exe`**: Windows 10/11 x64 + an NVIDIA driver.
  Nothing else — the CUDA runtime is linked statically.
* **Building from source**: Visual Studio 2022 (C++ tools; `build.bat` locates
  `vcvars64.bat` itself) and the NVIDIA CUDA Toolkit. CUDA **13** is needed for
  the full fat binary (`sm_100` / `sm_120`); with CUDA 11/12 trim the
  `-gencode` lines in `build.bat` to the architectures you have
  (e.g. `sm_61` for Pascal, `sm_75`, `sm_86`).
* No GPU at all? Uncheck *Use GPU* — the CPU engine takes over.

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
KangarooGUI.exe --ec-bench   :: EC arithmetic benchmark (GetPub/Add/ModInv), ec_bench.txt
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

Raw engine throughput (`--gpu-bench`, fat binary v1.1):

| herd (total) | GPU-DP, best G | CPU |
|---|---|---|
| 8 192 | 179 M jumps/s (G=4) | 6.1 M/s |
| 16 384 | 219 M jumps/s (G=4) | |
| 32 768 | 286 M jumps/s (G=8) | |
| 65 536 | **391 M jumps/s** (G=8) | |

CPU-side EC arithmetic (`--ec-bench`): `GetPub` 16.4 µs, `Add` 1.45 µs,
`Double` 1.50 µs, `ModInv` 1.34 µs — a herd of 200 000 + 200 000 initialises in
about a second (it used to take tens of seconds with the old affine `GetPub`).

## Notes

* Use it only for keys you are allowed to search (own wallets, CTF, research).
* The tool is a solver, not a wallet: it never signs or broadcasts anything.
* Memory grows with the number of DP entries (`E[memory]` is printed in the log).

## Credits & license

* GPLv3 — see [LICENSE](LICENSE). The program links GPLv3 code, so the whole
  project is GPLv3.
* `lib/` (only what is actually used: Int/IntMod/IntGroup + `GPU/GPUMath.h`)
  comes from **VanitySearch** by Jean Luc PONS (GPLv3). The unused parts of the
  upstream library (Random/Mersenne-Twister, Timer, SerialPort, Base58, Bloom,
  Point, SECP256k1, the GPU engine copy and the KeyHunt front-end) were removed;
  `Int` is zero-initialised in its default constructor and its dead `Rand()` /
  `IsProbablePrime()` / `Check()` code was dropped.
* The jump-table idea, Tame/Wild placement and the circle/histogram
  visualisation follow the original **webKang.html** page; the herd-size
  scaling was inspired by **RCKangaroo**.

**Donations (BTC):** `1Eifq7WGfTjLUF6jbdoK9BMqYJ69nEfo7m`

---

# Русская версия

## KangarooGUI — метод Полларда («кенгуру») для secp256k1 (Windows GUI, CUDA + CPU)

**Версия 1.1.** Win32-приложение с графическим интерфейсом: **видеокарта быстро
считает точки (прыжки)**, **CPU строит карты выделенных точек (DP), ищет
коллизии и восстанавливает ключ**, проверяя его через `GetPub(x) == Q`. Идея и
раскладка — как в веб-версии `webKang.html`.

![KangarooGUI](docs/screenshot_ru.png)

## Быстрый старт (готовый бинарник, без сборки)

`bin/KangarooGUI.exe` — самодостаточная сборка: **статический CUDA-рантайм**
(рядом не нужен `cudart64_*.dll`) и **fat-бинарь** под все поколения карт,
которые поддерживает тулчейн CUDA 13:

| SASS / PTX | Видеокарты |
|---|---|
| `sm_75` | Turing — GTX 16xx, RTX 20xx, T4 |
| `sm_80` | Ampere — A100, A30 |
| `sm_86` | Ampere — RTX 30xx, A10, A40, RTX A-серия |
| `sm_89` | Ada — RTX 40xx, L4, L40 |
| `sm_90` | Hopper — H100 / H200 |
| `sm_100` | Blackwell — B100 / B200 (дата-центр) |
| `sm_120` + `compute_120` PTX | Blackwell — RTX 50xx (и будущие ревизии через JIT) |

Maxwell / Pascal / Volta в списке отсутствуют, потому что CUDA 13 их больше не
поддерживает — для `sm_50…sm_70` соберите из исходников с CUDA 11/12
(в коде нет ничего архитектурно-зависимого).

Запуск: `bin\KangarooGUI.exe`, нужен только драйвер NVIDIA. Без видеокарты
снимите галочку *Использовать GPU* — заработает CPU-движок.

## История версий

### 1.1
* **Переписана EC-арифметика** (якобианы + предвычисленная таблица `d·16^w·G`):
  `GetPub()` **572 µs → 16.5 µs (×35)**, стадо 200 000 + 200 000 стартует за
  секунды, а не за минуты. Добавлен `--ec-bench` (пишет `ec_bench.txt`).
* Стартовые точки Wild теперь **идут сложениями** (один `k*G` на стадо, а не на
  каждого кенгуру).
* **Поле своего шага Wild**: отдельная строка во всю ширину под *Шаг симм. Wild*,
  принимает сам шаг `d` (десятичное или `0x…`, до 256 бит) — при x = 100 и d = 2
  старты будут 100, 98, 102, 96, 104…; пресеты расширены до `W/4194304 … W/256`.
* **Настройки круга** (точек на стадо, размер точки) применяются на лету;
  исправлено двойное прореживание, из-за которого кольцо казалось разреженным.
* Показатели таблицы прыжков больше `2^64` (до `2^255`) работают корректно;
  прыжок больше диапазона теперь отмечается в логе.
* `lib/` вычищена: остались только Int/IntMod/IntGroup + `GPU/GPUMath.h`
  (Random/MT, Timer, SerialPort, Base58, Bloom, Point, SECP256k1, копия
  GPU-движка и фронтенд KeyHunt не использовались и удалены). `Int` зануляется
  в конструкторе, мёртвые `Rand()` / `IsProbablePrime()` / `Check()` вырезаны.
* **Fat-бинарь** (sm_75/80/86/89/90/100/120) + статический CUDA-рантайм в
  `bin/`; сборка без предупреждений.

### 1.0
* Первый релиз.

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
  скалярами (прыжок не обязан быть степенью двойки). Степень двойки —
  полноценное 256-битное значение: `K > 64` продолжается как `2^64 … 2^(K-1)`
  (до `2^255`), а не упирается в младший лимб; если `2^K` больше диапазона,
  в лог идёт предупреждение (`K ≈ bits/2 − 1`).
* **Раскладка стада** — окно Tame (`k/8` диапазона) и его старт (`s/8`),
  симметричные смещения Wild `0, ±d, ±2d…` (`d = W/ceil(Wild/2)`, пресет
  `d = W/N` для `N = 4194304 … 256` или пункт **«свой шаг (ниже)»**: поле под
  списком принимает сам шаг `d` в абсолютных единицах — десятичное или `0x…`,
  до 256 бит; при x = 100 и d = 2 стадо встанет в 100, 98, 102, 96, 104…),
  либо полностью случайные старты.
* **Размеры стада и шаг** — потолка `65 536` больше нет: до **2 000 000** Tame
  и **2 000 000** Wild (предохранитель — `4 000 000` всего, реальный предел —
  память). **прыж/шаг** принимает любое значение до 2·10⁹ и используется ровно
  как введено. Галочка **«дробить J»** (рядом с *Use GPU*, включена по
  умолчанию) делит большой шаг на несколько запусков ядра — защита от таймаута
  драйвера (TDR); снимите её, чтобы весь шаг шёл одним запуском (в лог тогда
  пишется предупреждение с оценкой времени запуска).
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

* **Готовый `bin/KangarooGUI.exe`**: Windows 10/11 x64 + драйвер NVIDIA. Больше
  ничего не нужно — CUDA-рантайм влинкован статически.
* **Сборка из исходников**: Visual Studio 2022 (C++ tools; `build.bat` сам
  находит `vcvars64.bat`) и NVIDIA CUDA Toolkit. Полный fat-бинарь
  (`sm_100` / `sm_120`) требует CUDA **13**; с CUDA 11/12 уберите лишние
  `-gencode` из `build.bat`, оставив свои архитектуры (например `sm_61` для
  Pascal, `sm_75`, `sm_86`).
* Совсем без GPU? Снимите галочку «Использовать GPU» — заработает CPU-движок.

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
KangarooGUI.exe --ec-bench   :: замер EC-арифметики (GetPub/Add/ModInv) → ec_bench.txt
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

Чистая скорость движка (`--gpu-bench`, fat-бинарь v1.1):

| стадо (всего) | GPU-DP, лучшее G | CPU |
|---|---|---|
| 8 192 | 179 млн прыжков/с (G=4) | 6.1 млн/с |
| 16 384 | 219 млн/с (G=4) | |
| 32 768 | 286 млн/с (G=8) | |
| 65 536 | **391 млн/с** (G=8) | |

EC-арифметика на CPU (`--ec-bench`): `GetPub` 16.4 µs, `Add` 1.45 µs,
`Double` 1.50 µs, `ModInv` 1.34 µs — стадо 200 000 + 200 000 инициализируется
примерно за секунду (раньше с аффинным `GetPub` это занимало десятки секунд).

## Примечания

* Используйте только для ключей, которые вам разрешено искать (свои кошельки,
  CTF, исследования).
* Это решатель, а не кошелёк: он ничего не подписывает и не отправляет.
* Память растёт с числом DP-записей (`E[memory]` печатается в логе).

## Благодарности и лицензия

* GPLv3 — см. [LICENSE](LICENSE) (проект линкует GPLv3-код, поэтому целиком GPLv3).
* `lib/` (только реально используемое: Int/IntMod/IntGroup + `GPU/GPUMath.h`) —
  из **VanitySearch** (Jean Luc PONS, GPLv3). Неиспользуемые части библиотеки
  (Random/Mersenne-Twister, Timer, SerialPort, Base58, Bloom, Point, SECP256k1,
  копия GPU-движка и фронтенд KeyHunt) удалены; `Int` теперь зануляется в
  конструкторе по умолчанию, а его мёртвый код `Rand()` / `IsProbablePrime()` /
  `Check()` вырезан.
* Идея таблицы прыжков, раскладка Tame/Wild и визуализация (круг/гистограмма) —
  из оригинальной страницы **webKang.html**; масштабирование стада —
  по мотивам **RCKangaroo**.

**Донат (BTC):** `1Eifq7WGfTjLUF6jbdoK9BMqYJ69nEfo7m`

