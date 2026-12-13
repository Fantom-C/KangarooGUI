// Localization tables: English (default) + Russian.
#include "I18n.h"

#include <windows.h>
#include <cstring>
#include <vector>

namespace
{
	struct StrEntry
	{
		int id;
		const char* en;
		const char* ru;
	};

	const StrEntry kStr[] =
	{
		// section titles
		{ S_G1, "1. INPUT MODE", "1. РЕЖИМ ВВОДА" },
		{ S_G2, "2. DATA", "2. ДАННЫЕ" },
		{ S_G3, "3. SEARCH RANGE", "3. ДИАПАЗОН ПОИСКА" },
		{ S_G4, "4. PARAMETERS", "4. ПАРАМЕТРЫ" },
		{ S_G5, "5. CONTROL", "5. УПРАВЛЕНИЕ" },
		{ S_CIRCLE, "SCALAR CIRCLE", "КРУГ СКАЛЯРОВ" },
		{ S_BAR, "GROUP [1, N) · 2^K SECTORS · WHERE THE HERD IS",
			"ГРУППА [1, N) · СЕКТОРА 2^K · ГДЕ СТАДО" },
		// input mode
		{ S_MODE0, "private x", "приватный x" },
		{ S_MODE1, "compressed Q", "compressed Q" },
		{ S_MODE2, "Q.X, Q.Y", "Q.X, Q.Y" },
		{ S_HINT_X, "Example: 11111 or 0x2b67", "Пример: 11111 или 0x2b67" },
		{ S_HINT_COMP, "02 -> even Y, 03 -> odd Y", "02 → чётный Y, 03 → нечётный Y" },
		{ S_HINT_QY, "empty Q.Y = take even Y", "Q.Y пустой = взять чётный Y" },
		// range
		{ S_CHK_POW2, "Powers of 2 (11 -> 2^11)", "Степени 2 (11 → 2^11)" },
		{ S_CHK_AUTOX, "Range from x", "Диапазон из x" },
		{ S_CHK_TDR, "split J", "дробить J" },
		{ S_LBL_MIN_POW2, "min = 2^a", "min = 2^a" },
		{ S_LBL_MAX_POW2, "max = 2^b", "max = 2^b" },
		{ S_LBL_MIN, "min", "min" },
		{ S_LBL_MAX, "max (excl.)", "max (не вкл.)" },
		{ S_HINT_RANGE_POW2, "Example: 11 and 12 -> [2^11, 2^12)",
			"Пример: 11 и 12 → [2^11, 2^12)" },
		{ S_HINT_RANGE_HEX, "Example: 0x800 and 0x4000 -> [2048, 16384)",
			"Пример: 0x800 и 0x4000 → [2048, 16384)" },
		{ S_HINT_RANGE_AUTO, "from x (%d bits): [2^%d, 2^%d) — edit min/max to set it manually",
			"из x (бит %d): [2^%d, 2^%d) — правьте min/max, чтобы задать вручную" },
		// parameter labels
		{ S_LBL_K, "K", "K" },
		{ S_LBL_DP, "dpBit", "dpBit" },
		{ S_LBL_ITER, "MAX_ITER", "MAX_ITER" },
		{ S_LBL_STEP, "jumps/step", "прыж/шаг" },
		{ S_LBL_TAME, "Tame", "Tame" },
		{ S_LBL_WILD, "Wild", "Wild" },
		{ S_LBL_TAME_MODE, "Tame starts:", "Tame старты:" },
		{ S_LBL_WILD_MODE, "Wild starts:", "Wild старты:" },
		{ S_LBL_DIR, "Direction:", "Направление:" },
		{ S_LBL_DPG, "DP:", "DP:" },
		{ S_LBL_GPU, "GPU:", "GPU:" },
		{ S_LBL_TBL, "Table:", "Таблица:" },
		{ S_LBL_RULE, "Rule:", "Выбор:" },
		{ S_LBL_RNG, "RNG:", "ГСЧ:" },
		{ S_LBL_WSTEP, "Sym. Wild step:", "Шаг симм. Wild:" },
		{ S_LBL_TSPAN, "Tame step (window):", "Шаг Tame (окно):" },
		{ S_LBL_TSTART, "Tame start:", "Старт Tame:" },
		// parameter values
		{ S_TAME_MODE0, "evenly", "равномерно" },
		{ S_TAME_MODE1, "random", "случайно" },
		{ S_WILD_MODE0, "symmetric", "симметрично" },
		{ S_WILD_MODE1, "random", "случайно" },
		{ S_DIR0, "R (up)", "R (вверх)" },
		{ S_DIR1, "L (down)", "L (вниз)" },
		{ S_DIR2, "y even ↑ / odd ↓", "y чётный ↑ / нечётный ↓" },
		{ S_DIR3, "y even ↓ / odd ↑", "y чётный ↓ / нечётный ↑" },
		{ S_DPG0, "DP on GPU", "DP на GPU" },
		{ S_DPG1, "DP on CPU", "DP на CPU" },
		{ S_TBL0, "2^i", "2^i" },
		{ S_TBL1, "geom. 2^(base+i)", "геом. 2^(base+i)" },
		{ S_TBL2, "permutation 2^i", "перестановка 2^i" },
		{ S_TBL3, "inversion 2^i", "инверсия 2^i" },
		{ S_TBL4, "random 2^e", "случайные 2^e" },
		{ S_TBL5, "uniform scalars", "равномерные скаляры" },
		{ S_TBL6, "2^i with cap", "2^i с потолком" },
		{ S_RULE0, "x mod K", "x mod K" },
		{ S_RULE1, "clz", "clz" },
		{ S_RULE2, "hash64(x)", "hash64(x)" },
		{ S_RULE3, "alternating", "чередование" },
		{ S_RULE4, "bits 32..63", "биты 32..63" },
		{ S_RULE5, "fold", "свёртка" },
		{ S_RULE6, "popcount", "popcount" },
		{ S_RULE7, "golden mult.", "золотое умн." },
		{ S_RNG0, "auto (RDRAND if present)", "авто (RDRAND, если есть)" },
		{ S_RNG1, "RDRAND — hardware", "RDRAND — аппаратный" },
		{ S_RNG2, "OS (BCrypt)", "ОС (BCrypt)" },
		{ S_RNG3, "Mersenne Twister", "Mersenne Twister" },
		{ S_WSTEP0, "current (W/ceil(Wild/2))", "текущее (W/ceil(Wild/2))" },
		{ S_WSTEP1, "W/4194304", "W/4194304" },
		{ S_WSTEP2, "W/2097152", "W/2097152" },
		{ S_WSTEP3, "W/1048576", "W/1048576" },
		{ S_WSTEP4, "W/524288", "W/524288" },
		{ S_WSTEP5, "W/262144", "W/262144" },
		{ S_WSTEP6, "W/131072", "W/131072" },
		{ S_WSTEP7, "W/65536", "W/65536" },
		{ S_WSTEP8, "W/32768", "W/32768" },
		{ S_WSTEP9, "W/16384", "W/16384" },
		{ S_WSTEP10, "W/8192", "W/8192" },
		{ S_WSTEP11, "W/4096", "W/4096" },
		{ S_WSTEP12, "W/2048", "W/2048" },
		{ S_WSTEP13, "W/1024", "W/1024" },
		{ S_WSTEP14, "W/512", "W/512" },
		{ S_WSTEP15, "W/256", "W/256" },
		{ S_WSTEP_MAN, "custom step (below)", "свой шаг (ниже)" },
		{ S_LBL_WSTEPABS, "Custom Wild step (abs):", "Свой шаг Wild (абс.):" },
		{ S_SPAN0, "current (whole range)", "текущее (весь диапазон)" },
		{ S_SPAN1, "7/8 of range", "7/8 диапазона" },
		{ S_SPAN2, "6/8 of range", "6/8 диапазона" },
		{ S_SPAN3, "5/8 of range", "5/8 диапазона" },
		{ S_SPAN4, "4/8 of range", "4/8 диапазона" },
		{ S_SPAN5, "3/8 of range", "3/8 диапазона" },
		{ S_SPAN6, "2/8 of range", "2/8 диапазона" },
		{ S_SPAN7, "1/8 of range", "1/8 диапазона" },
		{ S_TSTART0, "0 (from min)", "0 (от min)" },
		{ S_TSTART1, "1/8", "1/8" },
		{ S_TSTART2, "2/8", "2/8" },
		{ S_TSTART3, "3/8", "3/8" },
		{ S_TSTART4, "4/8", "4/8" },
		{ S_TSTART5, "5/8", "5/8" },
		{ S_TSTART6, "6/8", "6/8" },
		{ S_TSTART7, "7/8", "7/8" },
		// buttons / windows
		{ S_BTN_GPU, "Use GPU", "Использовать GPU" },
		{ S_BTN_TBLEDIT, "Table editor…", "Редактор таблицы…" },
		{ S_BTN_AUTO, "Auto-parameters", "Auto-параметры" },
		{ S_BTN_START, "▶ Start", "▶ Старт" },
		{ S_BTN_STOP, "⏹ Stop", "⏹ Стоп" },
		{ S_BTN_CLEAR, "Clear log", "Очистить лог" },
		{ S_BTN_COPYLOG, "Copy log", "Копировать лог" },
		{ S_BTN_LEGEND, "Legend / help", "Легенда / справка" },
		{ S_WND_LEGEND, "LEGEND / HELP", "ЛЕГЕНДА / СПРАВКА" },
		{ S_WND_TBLED, "Jump table editor", "Редактор таблицы прыжков" },
		{ S_BTN_CLOSE, "Close", "Закрыть" },
		{ S_BTN_APPLY, "Apply", "Применить" },
		{ S_BTN_RESET, "Reset by mode", "Сброс по режиму" },
		{ S_BTN_ABOUT, "About", "О программе" },
		{ S_WND_ABOUT, "About", "О программе" },
		{ S_ABOUT_P1, "Pollard Kangaroo — CUDA / CPU (Win32 GUI)",
			"Pollard Kangaroo — CUDA / CPU (Win32 GUI)" },
		{ S_ABOUT_VER, "version ", "версия " },
		{ S_ABOUT_P2, "Port of webKang.html — Pollard's kangaroo method for secp256k1.",
			"Порт webKang.html — метод Полларда («кенгуру») для secp256k1." },
		{ S_ABOUT_DONATE, "Bitcoin (BTC) donations:", "Донат в биткойнах (BTC):" },
		{ S_ABOUT_THANKS, "Thank you for supporting the project!",
			"Спасибо за поддержку проекта!" },
		{ S_BTN_COPY, "Copy address", "Копировать адрес" },
		{ S_ABOUT_COPIED, "Copied to clipboard ✓", "Скопировано в буфер ✓" },
		{ S_LBL_VALUE, "value:", "значение:" },
		{ S_LBL_LOG2, "log2: ?", "log2: ?" },
		// table editor
		{ S_TE_POW2, "position %d: exponent %u  →  2^%u = %ls = %ls  (log2 = %.3f)\r\n"
			"shape: %ls   rule: %ls   (K = %d)%ls",
			"позиция %d: степень %u  →  2^%u = %ls = %ls  (log2 = %.3f)\r\n"
			"форма: %ls   выбор: %ls   (K = %d)%ls" },
		{ S_TE_SCALAR, "position %d: scalar %ls = %ls  (log2 = %.3f, bits %d)\r\n"
			"shape: %ls   rule: %ls   (K = %d)%ls",
			"позиция %d: скаляр %ls = %ls  (log2 = %.3f, бит %d)\r\n"
			"форма: %ls   выбор: %ls   (K = %d)%ls" },
		{ S_TE_EDITED, "   [edited manually]", "   [правка вручную]" },
		{ S_TE_LOG2, "log2 = %.3f (bits %d)\r\n= %ls", "log2 = %.3f (бит %d)\r\n= %ls" },
		// statuses / progress
		{ S_ST_READY, "Ready", "Готов" },
		{ S_ST_INIT, "Initializing…", "Инициализация…" },
		{ S_ST_BADINPUT, "Input error", "Ошибка ввода" },
		{ S_ST_FOUND, "✓ Found: x = ", "✓ Найдено: x = " },
		{ S_ST_SET, "Stopped by user", "Остановлено пользователем" },
		{ S_ST_NOTFOUND, "Not found (MAX_ITER reached)", "Не найдено (исчерпан MAX_ITER)" },
		{ S_ST_SETTING, "Applying…", "Устанавливаю…" },
		{ S_ST_ERROR, "Error: ", "Ошибка: " },
		{ S_ST_STOPPING, "Stopping…", "Останавливаю…" },
		{ S_PROGRESS_JUMPS, "  jumps=", "  прыжков=" },
		{ S_PROGRESS_PER_SEC, "/s", "/с" },
		// log lines emitted by the GUI
		{ S_LOG_TITLE, "Pollard Kangaroo — CUDA (port of webKang.html)",
			"Pollard Kangaroo — CUDA (порт webKang.html)" },
		{ S_LOG_SUB, "GPU computes points (jumps); CPU does DP, maps and collisions.",
			"GPU считает точки (прыжки); CPU вычисляет DP, ведёт карты и проверяет коллизии." },
		{ S_LOG_RDRAND_ON, "RNG: RDRAND available — auto uses the hardware generator (fresh seed per run).",
			"ГСЧ: RDRAND доступен — «авто» берёт аппаратный генератор (свежий seed на каждый запуск)." },
		{ S_LOG_RDRAND_OFF, "RNG: RDRAND is not available — auto uses BCryptGenRandom (OS).",
			"ГСЧ: RDRAND недоступен — «авто» использует BCryptGenRandom (ОС)." },
		{ S_LOG_ADVICE, "Tip: the more Tame/Wild, the higher the GPU load.",
			"Совет: чем больше Tame/Wild, тем выше загрузка GPU." },
		{ S_LOG_NO_CUDA, "No CUDA devices found — the CPU will be used.",
			"CUDA-устройства не найдены — будет использован CPU." },
		{ S_LOG_RNG, "RNG: ", "ГСЧ: " },
		{ S_LOG_TBL_SHAPE, "jump table: shape ", "таблица прыжков: форма " },
		{ S_LOG_RULE_SEL, "position rule: ", "выбор позиции таблицы: " },
		{ S_LOG_WSTEP, "sym. Wild step: ", "шаг симм. Wild: " },
		{ S_LOG_TSPAN, "Tame window: ", "окно Tame: " },
		{ S_LOG_TSTART, "Tame start: ", "старт Tame: " },
		{ S_LOG_AUTORANGE, "Auto range from x: [", "Auto-диапазон из x: [" },
		{ S_LOG_AUTOPARAMS, "Auto-parameters: K=", "Auto-параметры: K=" },
		{ S_LOG_SAVED, "result saved: ", "результат сохранён: " },
		{ S_LOG_SAVE_WARN, "⚠ failed to write the result to ", "⚠ не удалось записать результат в " },
		{ S_LOG_SAVE_PARTIAL, "⚠ result record is incomplete: ", "⚠ запись результата неполная: " },
		{ S_LOG_Q_NOT_ON_CURVE, "✗ point Q is not on secp256k1",
			"✗ точка Q не лежит на кривой secp256k1" },
		{ S_LOG_NEED_RANGE, "✗ set the range [min, max) first", "✗ задайте диапазон [min, max)" },
		{ S_LOG_X_OUTSIDE, "✗ private x is outside [min, max)",
			"✗ приватный x вне диапазона [min, max)" },
		{ S_LOG_RANGE_AUTO, "range: automatic from x", "диапазон: автоматически из x" },
		{ S_LOG_RANGE_MANUAL, "range: set manually", "диапазон: задан вручную" },
		{ S_LOG_TBL_EDIT, "table edited manually", "таблица правилась вручную" },
		{ S_LOG_SECTOR, "herd sector [1,N): tame ", "сектор стада [1,N): tame " },
		{ S_LOG_COPIED, "log copied to the clipboard ✓", "лог скопирован в буфер обмена ✓" },
		// circle legend
		{ S_CIRCLE_TAME, "Tame ", "Tame " },
		{ S_CIRCLE_WILD, "Wild ", "Wild " },
		{ S_CIRCLE_OUTSIDE, "outside [min,max): tame %u, wild %u",
			"вне [min,max): tame %u, wild %u" },
		{ S_CIRCLE_NODATA, "no data — start a search", "нет данных — запустите поиск" },
		{ S_CIRCLE_NOX, "x unknown (Q mode)", "x неизвестен (режим Q)" }
	};

	// Scalar-circle panel settings: how many kangaroos are sampled per herd and
	// how big a dot is drawn. Numbers are language neutral.
	const StrEntry kCircleStr[] =
	{
		{ S_CIRCLE_PTS, "Points:", "Точек:" },
		{ S_CIRCLE_DOT, "Dot:", "Точка:" },
		{ S_CPTS0, "auto (2000)", "авто (2000)" },
		{ S_CPTS1, "500", "500" },
		{ S_CPTS2, "1000", "1000" },
		{ S_CPTS3, "2000", "2000" },
		{ S_CPTS4, "4000", "4000" },
		{ S_CPTS5, "8000", "8000" },
		{ S_CPTS6, "16000", "16000" },
		{ S_CPTS7, "32000", "32000" },
		{ S_CDOT0, "1 px", "1 px" },
		{ S_CDOT1, "2 px", "2 px" },
		{ S_CDOT2, "3 px", "3 px" },
		{ S_CDOT3, "4 px", "4 px" }
	};

	int g_lang = LANG_EN;

	// Russian -> English phrases for the solver log (applied in order).
	struct Phrase
	{
		const char* ru;
		const char* en;
	};

	const Phrase kPhrases[] =
	{
		// sections
		{ "1. ВХОДНЫЕ ДАННЫЕ", "1. INPUT DATA" },
		{ "2. ДИАПАЗОН ПОИСКА", "2. SEARCH RANGE" },
		{ "3. ПАРАМЕТРЫ АЛГОРИТМА", "3. ALGORITHM PARAMETERS" },
		{ "4. ОЖИДАНИЕ (теория)", "4. EXPECTATION (theory)" },
		{ "5. РЕЗУЛЬТАТ", "5. RESULT" },
		{ "6. СРАВНЕНИЕ С ТЕОРИЕЙ", "6. COMPARISON WITH THEORY" },
		// long lines first
		{ "симметричные смещения от Q (0, ±d, ±2d…; d = W/ceil(Wild/2))",
			"symmetric offsets from Q (0, ±d, ±2d…; d = W/ceil(Wild/2))" },
		{ "симметрично, свой шаг d = W/", "symmetric, custom step d = W/" },
		{ "симметрично, свой шаг d = ", "symmetric, custom step d = " },
		{ "симметрично, суженный шаг d = W/", "symmetric, narrowed step d = W/" },
		{ "GPU считает прыжки и проверяет DP; на CPU идут только DP-точки, G=auto",
			"GPU does jumps and DP filtering; only DP points go to the CPU, G=auto" },
		{ "CPU выполняет и прыжки, и проверку DP (GPU отключён)",
			"CPU does both the jumps and the DP filtering (GPU is off)" },
		{ "правило clz покрывает только 65 позиций (0…64) — позиции 66…",
			"the clz rule covers only 65 positions (0…64) — positions 66…" },
		{ "не используются (меньше средний прыжок)", "are unused (smaller average jump)" },
		{ ", уменьшено до предела движка)", ", reduced to the engine limit)" },
		{ " (предел движка при ", " (engine limit at " },
		{ " кенгуру и текущем режиме DP)", " kangaroos and the current DP mode)" },
		{ "(иначе слишком много DP-точек на шаг)", "(otherwise too many DP points per step)" },
		{ "движок не поддерживает произвольные скаляры — прыжки будут как 2^e",
			"the engine does not support custom scalars — jumps stay 2^e" },
		{ "движок не поддерживает выборку по таблице — используется low32(x) mod K",
			"the engine does not support table selection — low32(x) mod K is used" },
		{ " движок не умеет выбирать направление на каждом прыжке — направление берётся из таблицы",
			" the engine cannot pick the direction per jump — the direction comes from the table" },
		{ "кенгуру) — может занять несколько секунд…", " kangaroos) — this can take a few seconds…" },
		{ "Инициализация случайных стартов (", "Initializing random starts (" },
		{ "стартовая точка Tame равна бесконечности", "Tame start point is infinity" },
		{ "стартовая точка Wild равна бесконечности", "Wild start point is infinity" },
		{ "некорректный диапазон: требуется max > min", "bad range: max > min is required" },
		{ "приватный ключ вне диапазона [min, max)", "private key is outside [min, max)" },
		{ "K должно быть в диапазоне 2..256", "K must be in 2..256" },
		{ "⚠ GPU недоступен (", "⚠ GPU is not available (" },
		{ "вырожденный прыжок", "degenerate jump" },
		{ "). Используется CPU.", "). Falling back to the CPU." },
		// oversized jump warning (a jump bigger than the whole interval)
		{ " ⚠ прыжок ~2^", " ⚠ jump ~2^" },
		{ " ⚠ прыжок 2^", " ⚠ jump 2^" },
		{ " больше диапазона 2^", " is larger than the range 2^" },
		{ " — кенгуру выпрыгивают из [min,max); K ≈ ",
			" — kangaroos leap out of [min,max); K ≈ " },
		{ " или таблица «2^i с потолком»", " or the '2^i with ceiling' table" },
		// report fields
		{ "Q.Y чётность = ", "Q.Y parity   = " },
		{ "Q на кривой  = ✓", "Q on curve   = yes" },
		{ "x (подсказка)= ", "x (hint)     = " },
		{ "  (не включая)", "  (exclusive)" },
		{ "направление  = ", "direction    = " },
		{ "ср. прыжок   = ", "avg jump     = " },
		{ "  (вероятность DP = 1/", "  (DP probability = 1/" },
		{ "режим Tame   = ", "Tame mode    = " },
		{ "режим Wild   = ", "Wild mode    = " },
		{ "прыжков/шаг  = ", "jumps/step   = " },
		{ "  (введено ", "  (entered " },
		{ "ГСЧ          = ", "RNG          = " },
		{ "ГСЧ tame     = ", "RNG tame     = " },
		{ "ГСЧ wild off = ", "RNG wild off = " },
		{ "таблица      = ", "table        = " },
		{ ", произвольные скаляры", ", custom scalars" },
		{ " (правка вручную)", " (edited manually)" },
		{ " записей (~", " entries (~" },
		{ "Движок: GPU #", "Engine: GPU #" },
		{ "Движок: CPU (batch inversion)", "Engine: CPU (batch inversion)" },
		{ "сектор стада [1,N): tame ", "herd sector [1,N): tame " },
		{ "результат сохранён", "result saved" },
		{ "✓ НАЙДЕНО", "✓ FOUND" },
		{ "НЕ НАЙДЕНО", "NOT FOUND" },
		{ "x == подсказка : ", "x == hint    : " },
		{ "коллизия    = tame #", "collision   = tame #" },
		// table shapes (Solver::tableShapeText); the two track lines are neutral
		{ "геом. 2^(base+i)", "geom. 2^(base+i)" },
		{ "перестановка 2^i (seed)", "permutation 2^i (seed)" },
		{ "инверсия 2^i", "inversion 2^i" },
		{ "случайные 2^e (seed)", "random 2^e (seed)" },
		{ "равномерные скаляры", "uniform scalars" },
		{ "2^i с потолком", "2^i with cap" },
		{ "x в [min,max) : ", "x in [min,max): " },
		{ "итераций    = ", "iterations  = " },
		{ "прыжков     = ", "jumps       = " },
		{ "время       = ", "time        = " },
		{ "скорость    = ", "speed       = " },
		{ "записей", "entries" },
		{ "итерации : ожидалось ", "iterations: expected " },
		{ "прыжки   : ожидалось ", "jumps     : expected " },
		{ ", факт ", ", actual " },
		{ "вердикт: ✓ в пределах ожидаемого", "verdict: ok, within the expected range" },
		{ "вердикт: ⚠ вне ожидаемого диапазона", "verdict: warning, outside the expected range" },
		// modes / misc
		{ "равномерно, окно ", "evenly, window " },
		{ " по всему диапазону", " over the whole range" },
		{ "/8 диапазона от ", "/8 of the range from " },
		{ "равномерно по диапазону", "evenly over the range" },
		{ "случайные старты", "random starts" },
		{ "случайные смещения", "random offsets" },
		{ "Tame: окно [", "Tame: window [" },
		{ "Wild: смещения 0, ±d, ±2d… от Q, d = ", "Wild: offsets 0, ±d, ±2d… from Q, d = " },
		{ ", суженное распределение)", ", narrowed spread)" },
		{ "значения ГСЧ (первые):", "drawn values (first):" },
		{ "прыж/шаг уменьшен с ", "jumps/step reduced from " },
		{ " dpBit поднят до ", " dpBit raised to " },
		{ " для GPU-DP", " for GPU-DP" },
		{ "чётный", "even" },
		{ "нечётный", "odd" },
		{ " (аппаратный)", " (hardware)" },
		{ " (ОС)", " (OS)" },
		{ "R (вверх)", "R (up)" },
		{ "L (вниз)", "L (down)" },
		{ "по чётности y: чётный → вверх, нечётный → вниз", "by y parity: even -> up, odd -> down" },
		{ "по чётности y: чётный → вниз, нечётный → вверх", "by y parity: even -> down, odd -> up" },
		{ "вниз идёт по -(J+G): тот же прыжок плюс 1 — иначе кенгуру может ",
			"down uses -(J+G): the same jump plus 1, otherwise a kangaroo could " },
		{ "вернуться в предыдущую точку (2-цикл)", "jump straight back (2-cycle)" },
		{ "track/x desync: хост и движок разошлись по направлению",
			"track/x desync: host and engine disagree on the direction" },
		// in-log legend block
		{ "═══ ЛЕГЕНДА ═══", "═══ LEGEND ═══" },
		{ "приватный ключ (скаляр), Q = x·G", "private key (scalar), Q = x·G" },
		{ "размер таблицы прыжков, ср. прыжок = 2^K / K", "jump table size, avg jump = 2^K / K" },
		{ "фильтр DP: младшие dpBit бит X должны быть нулевыми",
			"DP filter: the low dpBit bits of X must be zero" },
		{ "«ручные» кенгуру (стартуют из диапазона)", "'tame' kangaroos (start inside the range)" },
		{ "«дикие» кенгуру (стартуют из Q + offset·G)", "'wild' kangaroos (start at Q + offset·G)" },
		{ "считает точки (прыжки), CPU — DP и коллизии", "computes points (jumps), CPU does DP and collisions" },
		// result reasons
		{ "причина: ", "reason: " },
		{ "остановлено пользователем", "stopped by the user" },
		{ "исчерпан MAX_ITER", "MAX_ITER exhausted" },
		{ "что делать: увеличить MAX_ITER, перезапустить, проверить x и [min,max)",
			"what to do: raise MAX_ITER, restart, check x and [min,max)" },
		{ "ОШИБКА: ", "ERROR: " },
		{ "бит: ", "bits: " },
		{ "бит ", "bits " },
		// time units are handled by Solver::fmtTime (language aware)
		// short fallbacks (applied last)
		{ "равномерно", "evenly" },
		{ ", выбор = ", ", rule = " },
		{ ", позиций ", ", positions " },
		{ "итераций", "iterations" },
		{ "итерации", "iterations" },
		{ "прыжков", "jumps" },
		{ "прыжки", "jumps" },
		{ "ожидалось", "expected" },
		{ "факт", "actual" },
		{ "время", "time" },
		{ "скорость", "speed" },
		{ " мкс", " us" },
		{ " мс", " ms" },
		{ " нс", " ns" },
		{ "/с", "/s" },
		{ "записей", "entries" }
	};
}

int I18n::lang()
{
	return g_lang;
}

void I18n::setLang(int lang)
{
	g_lang = (lang == LANG_RU) ? LANG_RU : LANG_EN;
}

const char* I18n::langCode(int lang)
{
	return (lang == LANG_RU) ? "RU" : "EN";
}

const char* I18n::n(int id, int lang)
{
	for (const StrEntry& e : kStr)
		if (e.id == id)
			return (lang == LANG_RU) ? e.ru : e.en;
	for (const StrEntry& e : kCircleStr)
		if (e.id == id)
			return (lang == LANG_RU) ? e.ru : e.en;
	return "?";
}

const char* I18n::n(int id)
{
	return n(id, g_lang);
}

const std::wstring& I18n::w(int id, int lang)
{
	static std::vector<std::wstring> cache((size_t)S_COUNT_ * 2);
	if (id < 0 || id >= (int)S_COUNT_)
	{
		static const std::wstring q = L"?";
		return q;
	}
	std::wstring& slot = cache[(size_t)id * 2 + (size_t)(lang == LANG_RU ? 1 : 0)];
	if (slot.empty())
	{
		const char* s = n(id, lang);
		int len = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
		if (len > 1)
		{
			slot.resize((size_t)(len - 1));
			MultiByteToWideChar(CP_UTF8, 0, s, -1, &slot[0], len);
		}
		else
		{
			slot = L"?";
		}
	}
	return slot;
}

const std::wstring& I18n::w(int id)
{
	return w(id, g_lang);
}

void I18n::ruToEn(std::string& s)
{
	ruToEn(s, g_lang);
}

void I18n::ruToEn(std::string& s, int lang)
{
	if (lang != LANG_EN || s.empty())
		return;
	for (const Phrase& p : kPhrases)
	{
		const size_t rl = strlen(p.ru);
		if (rl == 0)
			continue;
		size_t pos = 0;
		while ((pos = s.find(p.ru, pos)) != std::string::npos)
		{
			s.replace(pos, rl, p.en);
			pos += strlen(p.en);
		}
	}
}

