// Win32 GUI for the CUDA/CPU Pollard kangaroo solver.
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <richedit.h>
#include <commctrl.h>
#include <cmath>
#include <cstdio>
#include <cerrno>
#include <cstring>
#include <cwchar>
#include <cwctype>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "Solver.h"
#include "GpuInfo.h"
#include "I18n.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "comctl32.lib")

// ---------------------------------------------------------------------------
// Constants / IDs
// ---------------------------------------------------------------------------

#define WM_APP_LOG   (WM_APP + 1)
#define WM_APP_STATS (WM_APP + 2)
#define WM_APP_DONE  (WM_APP + 3)

enum
{
	IDC_MODE_BTN = 100,
	IDC_EDIT_X,
	IDC_EDIT_COMP,
	IDC_EDIT_QX,
	IDC_EDIT_QY,
	IDC_CHK_POW2,
	IDC_EDIT_RMIN,
	IDC_EDIT_RMAX,
	IDC_EDIT_K,
	IDC_EDIT_DP,
	IDC_EDIT_MAXITER,
	IDC_EDIT_JUMPS,
	IDC_EDIT_TAME,
	IDC_EDIT_WILD,
	IDC_BTN_DIR,
	IDC_CHK_GPU,
	IDC_BTN_DEV,
	IDC_BTN_TAME_MODE,
	IDC_BTN_WILD_MODE,
	IDC_BTN_AUTO,
	IDC_BTN_START,
	IDC_BTN_STOP,
	IDC_BTN_CLEAR,
	IDC_LOG,
	IDC_STATUS,
	IDC_HINT_DATA,
	IDC_HINT_RANGE,
	IDC_LABEL_MIN,
	IDC_LABEL_MAX,
	IDC_LABEL_K,
	IDC_LABEL_DP,
	IDC_LABEL_ITER,
	IDC_LABEL_STEP,
	IDC_LABEL_TAME,
	IDC_LABEL_WILD,
	IDC_BTN_DP,
	IDC_BTN_TABLE_MODE,
	IDC_BTN_TABLE_RULE,
	IDC_BTN_TABLE_EDIT,
	IDC_CHK_AUTOX,
	IDC_BTN_LEGEND,
	IDC_BTN_RNG,
	IDC_HINT_RNG,
	IDC_BTN_WSTEP,
	IDC_BTN_TSPAN,
	IDC_BTN_TSTART,
	IDC_BTN_LANG_EN,
	IDC_BTN_LANG_RU,
	IDC_BTN_ABOUT,
	IDC_ABOUT_CLOSE,
	IDC_ABOUT_COPY,
	IDC_ABOUT_STATUS,
	IDC_ABOUT_ADDR,
	IDC_CHK_TDR,
	IDC_BTN_CPTS,      // circle: kangaroos sampled per herd
	IDC_BTN_CDOT,      // circle: dot size
	IDC_LBL_CPTS,
	IDC_LBL_CDOT,
	IDC_ED_WSTEPABS,   // custom symmetric Wild step, absolute value
	IDC_LBL_WSTEPABS,  // caption in front of it
	IDC_BTN_RESTART,   // "Auto": restart the search after MAX_ITER
	IDC_BTN_COPYLOG,   // copy the whole log to the clipboard
	IDC_LAST
};

// jump table editor window (separate top-level window)
enum
{
	IDC_TE_LIST = 300,
	IDC_TE_EXP,
	IDC_TE_APPLY,
	IDC_TE_INC,
	IDC_TE_DEC,
	IDC_TE_RESET,
	IDC_TE_CLOSE,
	IDC_TE_INFO,
	IDC_TE_PAT,      // "fill by pattern" input (1 -> 1, 11, 111...)
	IDC_TE_FILL,     // auto-fill the whole table with the pattern
	IDC_TE_RMIN,     // random exponents: from 2^a
	IDC_TE_RMAX,     // ...to 2^b (inclusive)
	IDC_TE_RAND      // random fill button
};

static const COLORREF COL_BG = RGB(13, 13, 13);
static const COLORREF COL_PANEL = RGB(10, 10, 10);
static const COLORREF COL_EDIT_BG = RGB(26, 26, 26);
static const COLORREF COL_BORDER = RGB(68, 68, 68);
static const COLORREF COL_TEXT = RGB(238, 238, 238);
static const COLORREF COL_DIM = RGB(136, 136, 136);
static const COLORREF COL_HINT = RGB(85, 85, 85);
static const COLORREF COL_GREEN = RGB(0, 230, 118);
static const COLORREF COL_RED = RGB(255, 82, 82);
static const COLORREF COL_YELLOW = RGB(255, 213, 79);
static const COLORREF COL_CYAN = RGB(64, 196, 255);
static const COLORREF COL_VIOLET = RGB(179, 136, 255);

// ---------------------------------------------------------------------------
// Messages payload
// ---------------------------------------------------------------------------

struct LogMsg
{
	std::wstring text;
	int cls;
};

struct StatsMsg
{
	SolverStats st;
};

struct DoneMsg
{
	SolverResult res;
};

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

static std::wstring toW(const std::string& s)
{
	if (s.empty())
		return std::wstring();
	int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
	std::wstring w((size_t)n, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
	return w;
}

static std::string toU8(const std::wstring& s)
{
	if (s.empty())
		return std::string();
	int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0, nullptr, nullptr);
	std::string r((size_t)n, '\0');
	WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), &r[0], n, nullptr, nullptr);
	return r;
}

static std::wstring trimW(const std::wstring& s)
{
	size_t a = 0, b = s.size();
	while (a < b && iswspace(s[a])) a++;
	while (b > a && iswspace(s[b - 1])) b--;
	return s.substr(a, b - a);
}

static bool readIntW(const std::wstring& s, long long& v, long long lo, long long hi)
{
	std::wstring t = trimW(s);
	if (t.empty())
		return false;
	wchar_t* end = nullptr;
	errno = 0;
	long long r = wcstoll(t.c_str(), &end, 10);
	if (errno != 0 || end == t.c_str() || *end != 0)
		return false;
	if (r < lo || r > hi)
		return false;
	v = r;
	return true;
}

// Accepts decimal or hex (0x... or a-fA-F present)
static bool readNum(const std::wstring& s, Int& out)
{
	std::wstring t = trimW(s);
	if (t.empty())
		return false;
	bool hex = false;
	size_t i = 0;
	if (t.size() > 2 && t[0] == L'0' && (t[1] == L'x' || t[1] == L'X'))
	{
		hex = true;
		i = 2;
	}
	else
	{
		for (wchar_t c : t)
		{
			if ((c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F'))
			{
				hex = true;
				break;
			}
		}
	}
	if (hex)
	{
		std::string h;
		for (; i < t.size(); i++)
		{
			wchar_t c = t[i];
			if (!((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F')))
				return false;
			h.push_back((char)c);
		}
		if (h.empty() || h.size() > 64)
			return false;
		out.SetBase16(h.c_str());
	}
	else
	{
		std::string d;
		for (; i < t.size(); i++)
		{
			wchar_t c = t[i];
			if (c < L'0' || c > L'9')
				return false;
			d.push_back((char)c);
		}
		if (d.empty() || d.size() > 78)
			return false;
		out.SetBase10(d.c_str());
	}
	return true;
}

static bool readHexW(const std::wstring& s, Int& out)
{
	std::wstring t = trimW(s);
	if (t.empty())
		return false;
	if (t.size() > 2 && t[0] == L'0' && (t[1] == L'x' || t[1] == L'X'))
		t = t.substr(2);
	if (t.empty() || t.size() > 64)
		return false;
	std::string h;
	for (wchar_t c : t)
	{
		if (!((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F')))
			return false;
		h.push_back((char)c);
	}
	out.SetBase16(h.c_str());
	return true;
}

static std::wstring fmtNumW(double n)
{
	wchar_t b[64];
	if (!std::isfinite(n)) return L"∞";
	if (n < 10000) swprintf(b, 64, L"%.0f", n);
	else if (n < 1e6) swprintf(b, 64, L"%.1fK", n / 1e3);
	else if (n < 1e9) swprintf(b, 64, L"%.1fM", n / 1e6);
	else if (n < 1e12) swprintf(b, 64, L"%.1fB", n / 1e9);
	else if (n < 1e15) swprintf(b, 64, L"%.1fT", n / 1e12);
	else swprintf(b, 64, L"%.2e", n);
	return b;
}

static std::wstring fmtTimeW(double s)
{
	wchar_t b[64];
	if (!(s >= 0.0) || !std::isfinite(s)) return L"∞";
	if (s < 1e-3) swprintf(b, 64, L"%.0f мкс", s * 1e6);
	else if (s < 1.0) swprintf(b, 64, L"%.0f мс", s * 1e3);
	else if (s < 60) swprintf(b, 64, L"%.1f с", s);
	else if (s < 3600) swprintf(b, 64, L"%.1f мин", s / 60);
	else if (s < 86400) swprintf(b, 64, L"%.1f ч", s / 3600);
	else swprintf(b, 64, L"%.1f д", s / 86400);
	return b;
}

// ---------------------------------------------------------------------------
// Application state
// ---------------------------------------------------------------------------

struct App
{
	HWND hwnd = nullptr;
	int dpi = 96;

	HFONT fontUI = nullptr;
	HFONT fontMono = nullptr;
	HFONT fontBold = nullptr;
	HBRUSH brBg = nullptr;
	HBRUSH brPanel = nullptr;
	HBRUSH brEdit = nullptr;

	HWND status = nullptr;
	HWND hintData = nullptr;
	HWND hintRange = nullptr;
	HWND editX = nullptr;
	HWND editComp = nullptr;
	HWND editQx = nullptr;
	HWND editQy = nullptr;
	HWND chkPow2 = nullptr;
	HWND editRmin = nullptr;
	HWND editRmax = nullptr;
	HWND editK = nullptr;
	HWND editDp = nullptr;
	HWND editMaxIter = nullptr;
	HWND editJumps = nullptr;
	HWND editTame = nullptr;
	HWND editWild = nullptr;
	HWND btnMode = nullptr;
	HWND btnDir = nullptr;
	HWND chkGpu = nullptr;
	HWND chkTdr = nullptr;          // split a huge step into several launches (anti-TDR)
	HWND btnDev = nullptr;
	HWND btnTameMode = nullptr;
	HWND btnWildMode = nullptr;
	HWND btnDp = nullptr;
	HWND btnAuto = nullptr;
	HWND btnAutoRestart = nullptr;  // "Auto": restart after MAX_ITER
	bool autoRestart = false;
	HWND btnStart = nullptr;
	HWND btnStop = nullptr;
	HWND btnClear = nullptr;
	HWND btnCopyLog = nullptr;      // "copy log": whole log -> clipboard (above the log)
	HWND btnLegend = nullptr;
	HWND legendWnd = nullptr;
	HWND btnRng = nullptr;          // random source dropdown
	HWND btnWildStep = nullptr;     // symmetric Wild step dropdown (W/div or custom)
	HWND editWStepAbs = nullptr;    // custom step, absolute value (dec or 0x…)
	HWND lblWStepAbs = nullptr;     // caption of that field
	bool wildStepManual = false;    // dropdown is on the "custom step" item
	Int wildStepAbs = Int((int64_t)0);   // parsed custom step (0 = not set)
	RECT wildStepCell = { 0, 0, 0, 0 };   // where the step dropdown lives
	HWND btnTameSpan = nullptr;     // Tame window width (n/8 of the range)
	HWND btnTameStart = nullptr;    // Tame window start (n/8 of the range)
	HWND btnEn = nullptr;           // language switch EN
	HWND btnRu = nullptr;           // language switch RU
	HWND btnAbout = nullptr;        // About / donations
	HWND aboutWnd = nullptr;
	HWND labels[20] = {};
	// scalar-circle panel settings (sample density + dot size)
	HWND btnCirclePts = nullptr;
	HWND btnCircleDot = nullptr;
	HWND lblCirclePts = nullptr;
	HWND lblCircleDot = nullptr;
	int circleSamples = 0;   // kangaroos sampled per herd (0 = auto 2000)
	int circleDot = 2;       // dot radius in device pixels (1..4)

	int inputMode = 0;      // 0 private, 1 compressed, 2 public
	bool pow2 = true;
	// range from x: derive [2^(b-1), 2^b) while typing the private key
	bool autoRangeX = true;
	bool updateRangeActive = false;   // guard: programmatic range update
	bool rangeTouched = false;        // user edited min/max by hand
	HWND chkAutoX = nullptr;
	int dirMode = 0;        // 0 R, 1 L, 2 even->up/odd->down, 3 even->down/odd->up
	int tameMode = 0;       // 0 evenly, 1 random
	int wildMode = 0;
	bool dpGpu = true;      // DP filter on GPU (only DP hits to CPU)
	bool useGpu = true;
	bool tdrSplit = true;   // split a huge GPU step into launches (avoid TDR)
	int deviceIdx = 0;
	int rngMode = RNG_AUTO; // 0 auto (RDRAND if present), 1 RDRAND, 2 OS, 3 MT
	int wildStepDiv = 0;    // 0 = auto W/ceil(Wild/2), else symmetric step = W/div
	int tameSpan = 8;       // Tame window width in eighths of the range (8 = all)
	int tameStart = 0;      // Tame window start in eighths of the range (0 = min)
	int lang = LANG_EN;     // UI language: English by default

	std::vector<std::wstring> deviceNames;
	std::vector<int> deviceSms;
	int deviceCount = 0;

	std::unique_ptr<Solver> solver;
	bool running = false;

	SolverStats stats;
	bool haveStats = false;
	std::vector<float> tamePos;
	std::vector<float> wildPos;
	float xPos = -1.0f;

	// custom-drawn log
	std::vector<std::wstring> logLines;
	std::vector<int> logCls;
	int logScroll = 0;
	int logVisLines = 20;
	RECT logRect = { 0,0,0,0 };
	RECT logThumb = { 0,0,0,0 };
	bool logDragging = false;
	int logDragOffset = 0;

	RECT progressRect = { 0,0,0,0 };
	RECT groups[5] = {};
	RECT circleRect = { 0,0,0,0 };
	RECT rangeBarRect = { 0,0,0,0 };

	// double buffer for flicker-free repainting
	HDC memDC = nullptr;
	HBITMAP memBmp = nullptr;
	int memW = 0, memH = 0;

	// [1, N) power-of-two sector histogram of kangaroo positions
	std::vector<uint32_t> gTame;
	std::vector<uint32_t> gWild;
	int hintBits = -1;         // sector of the private-key hint (if known)
	int foundBits = -1;        // sector of the found key (if found)
	SolverConfig lastCfg;      // config of the last solve (for found.txt)
	bool hasLastCfg = false;

	// jump table: construction shape + bucket selection rule (both configurable)
	int tableShape = 0;                   // 0 = 2^i, 1 = geometric, 2 = permutation,
	                                      // 3 = inversion, 4 = random exponents,
	                                      // 5 = uniform scalars, 6 = 2^i with ceiling
	int bucketRule = 0;                   // 0 = x mod K, 1 = clz, 2 = hash64,
	                                      // 3 = alternating halves, 4 = bits 32..63,
	                                      // 5 = limb fold, 6 = popcount, 7 = golden mult
	std::vector<uint32_t> tableExps;      // exponent per position (0xFFFFFFFF = not 2^e)
	std::vector<uint64_t> tableScalars;   // 4 limbs per position (size 4*K)
	bool tableCustom = false;
	HWND btnTableMode = nullptr;
	HWND btnTableRule = nullptr;
	HWND btnTableEdit = nullptr;

	// table editor window
	struct TableEditor
	{
		HWND hwnd = nullptr;
		HWND list = nullptr;
		HWND editExp = nullptr;
		HWND info = nullptr;
		HWND logInfo = nullptr;      // live log2 of the value being typed
		HWND pat = nullptr;          // pattern for the auto-fill (1 -> 1, 11, 111…)
		HWND rmin = nullptr;         // random fill: 2^rmin
		HWND rmax = nullptr;         // random fill: 2^rmax
		int sel = 0;
	} tblEd;
};

static App* g_app = nullptr;
static bool g_alive = true;

// Symmetric Wild step ("Шаг симм. Wild"): 0 = the classic W/ceil(Wild/2)
// layout, otherwise the step is d = W / divisor, which narrows (small divisor
// region) or widens the herd around Q (offsets 0, ±d, ±2d… still). The last
// dropdown item is a manual divisor typed into the edit box next to the list.
const int kWildStepCount = 16;
const int kWildStepDivs[kWildStepCount] = {
	0, 4194304, 2097152, 1048576, 524288, 262144, 131072,
	65536, 32768, 16384, 8192, 4096, 2048, 1024, 512, 256
};
const int kWildStepManualIdx = kWildStepCount;    // extra item after the presets

// Tame window ("Шаг Tame" + "Старт Tame"): the herd starts inside
// [min + s/8*W, min + (s+k)/8*W), slid left when it would leave the range.
const int kTameSpanCount = 8;
const int kTameSpanEighths[kTameSpanCount] = { 8, 7, 6, 5, 4, 3, 2, 1 };
const wchar_t* const kTameSpanNames[kTameSpanCount] = {
	L"текущее (весь диапазон)", L"7/8 диапазона", L"6/8 диапазона",
	L"5/8 диапазона", L"4/8 диапазона", L"3/8 диапазона",
	L"2/8 диапазона", L"1/8 диапазона"
};

const int kTameStartCount = 8;
const int kTameStartEighths[kTameStartCount] = { 0, 1, 2, 3, 4, 5, 6, 7 };
const wchar_t* const kTameStartNames[kTameStartCount] = {
	L"0 (от min)", L"1/8", L"2/8", L"3/8", L"4/8", L"5/8", L"6/8", L"7/8"
};

// Scalar-circle settings: how many kangaroos are sampled per herd (0 = auto,
// i.e. kCircleAutoSamples) and how big the dots are drawn (device pixels).
const int kCirclePtsCount = 8;
const int kCirclePtsValues[kCirclePtsCount] = { 0, 500, 1000, 2000, 4000, 8000, 16000, 32000 };
const int kCircleDotCount = 4;
const int kCircleDotValues[kCircleDotCount] = { 1, 2, 3, 4 };

static COLORREF btnAccent(int id)
{
	switch (id)
	{
	case IDC_BTN_START: return COL_GREEN;
	case IDC_BTN_STOP: return COL_RED;
	case IDC_BTN_AUTO: return COL_YELLOW;
	case IDC_MODE_BTN:
	case IDC_BTN_DIR:
	case IDC_BTN_DEV:
	case IDC_BTN_TAME_MODE:
	case IDC_BTN_WILD_MODE:
	case IDC_BTN_DP: return COL_CYAN;
	case IDC_BTN_COPYLOG: return COL_CYAN;
	default: return COL_DIM;
	}
}

static int S(int v)
{
	int dpi = g_app ? g_app->dpi : 96;
	return MulDiv(v, dpi, 96);
}

// Height of the settings strip reserved at the bottom of the scalar-circle panel.
static int circleStripH()
{
	return S(36);
}

// Off-screen buffer used by WM_PAINT (created once per client size).
static void ensureBackBuffer(App& a, HDC ref, int w, int h)
{
	if (a.memDC && a.memW == w && a.memH == h)
		return;
	if (a.memBmp) { DeleteObject(a.memBmp); a.memBmp = nullptr; }
	if (a.memDC) { DeleteDC(a.memDC); a.memDC = nullptr; }
	a.memW = a.memH = 0;
	a.memDC = CreateCompatibleDC(ref);
	if (!a.memDC)
		return;
	a.memBmp = CreateCompatibleBitmap(ref, w, h);
	if (!a.memBmp)
	{
		DeleteDC(a.memDC);
		a.memDC = nullptr;
		return;
	}
	SelectObject(a.memDC, a.memBmp);
	a.memW = w;
	a.memH = h;
}

static COLORREF logColor(int cls)
{
	switch (cls)
	{
	case SLOG_OK: return COL_GREEN;
	case SLOG_WARN: return COL_YELLOW;
	case SLOG_ERR: return COL_RED;
	case SLOG_FOUND: return COL_GREEN;
	case SLOG_HEAD: return COL_GREEN;
	case SLOG_SEP: return RGB(51, 51, 51);
	case SLOG_LINE: return RGB(200, 200, 200);
	case SLOG_PROGRESS: return COL_CYAN;
	case SLOG_BOX: return COL_GREEN;
	case SLOG_LEGEND: return COL_VIOLET;
	default: return COL_DIM;
	}
}

// ---------------------------------------------------------------------------
// Log / status helpers
// ---------------------------------------------------------------------------

static void logClear(App& a)
{
	a.logLines.clear();
	a.logCls.clear();
	a.logScroll = 0;
	if (a.hwnd)
		InvalidateRect(a.hwnd, &a.logRect, FALSE);
}

static void logAppend(App& a, const std::wstring& text, int cls)
{
	if (!g_alive)
		return;

	size_t start = 0;
	while (true)
	{
		size_t pos = text.find(L'\n', start);
		std::wstring line = (pos == std::wstring::npos) ? text.substr(start)
			: text.substr(start, pos - start);
		if (!line.empty() && line.back() == L'\r')
			line.pop_back();
		a.logLines.push_back(line);
		a.logCls.push_back(cls);
		if (pos == std::wstring::npos)
			break;
		start = pos + 1;
	}

	const size_t MAXL = 4000;
	if (a.logLines.size() > MAXL)
	{
		size_t drop = a.logLines.size() - MAXL;
		a.logLines.erase(a.logLines.begin(), a.logLines.begin() + (ptrdiff_t)drop);
		a.logCls.erase(a.logCls.begin(), a.logCls.begin() + (ptrdiff_t)drop);
		a.logScroll = 0x7FFFFFFF;   // clamped in drawLog -> bottom
	}
	else
	{
		a.logScroll = 0x7FFFFFFF;
	}
	if (a.hwnd)
		InvalidateRect(a.hwnd, &a.logRect, FALSE);
}

static void setStatus(App& a, const std::wstring& text)
{
	if (a.status)
		SetWindowTextW(a.status, text.c_str());
}

static void updateStatsViews(App& a)
{
	if (!a.haveStats)
		return;
	const SolverStats& s = a.stats;
	std::wstring line1 = L"iter=" + fmtNumW((double)s.iterations) +
		I18n::w(S_PROGRESS_JUMPS) + fmtNumW((double)s.jumps) +
		L"  " + fmtNumW(s.speed) + I18n::w(S_PROGRESS_PER_SEC);
	std::wstring line2 = L"ETA=" + fmtTimeW(s.etaSec) +
		L"  tame=" + fmtNumW((double)s.tameEntries) +
		L"  wild=" + fmtNumW((double)s.wildEntries) +
		L"  dpX=" + fmtNumW((double)s.dpCollisions) +
		L"  (" + std::wstring(s.gpu ? L"GPU" : L"CPU") + L")";
	setStatus(a, line1 + L"\r\n" + line2);
	InvalidateRect(a.hwnd, &a.progressRect, FALSE);
}

// ---------------------------------------------------------------------------
// Control creation / layout
// ---------------------------------------------------------------------------

static void move(HWND h, int x, int y, int w, int hgt)
{
	if (!h)
		return;
	// Drop-down lists need a tall window, otherwise the list has no room to open
	// (the closed box height is set by the font).
	wchar_t cls[32] = { 0 };
	GetClassNameW(h, cls, 32);
	if (wcscmp(cls, L"ComboBox") == 0)
		hgt = S(300);
	MoveWindow(h, x, y, w > 3 ? w : 3, hgt > 3 ? hgt : 3, TRUE);
}

static HWND makeEdit(App& a, int id, const wchar_t* text)
{
	HWND h = CreateWindowExW(0, L"EDIT", text,
		WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | WS_BORDER,
		0, 0, 10, 10, a.hwnd, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
	SendMessageW(h, WM_SETFONT, (WPARAM)a.fontMono, TRUE);
	return h;
}

static HWND makeLabel(App& a, int id, const wchar_t* text)
{
	HWND h = CreateWindowExW(0, L"STATIC", text,
		WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
		0, 0, 10, 10, a.hwnd, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
	SendMessageW(h, WM_SETFONT, (WPARAM)a.fontUI, TRUE);
	return h;
}

static HWND makeBtn(App& a, int id, const wchar_t* text)
{
	HWND h = CreateWindowExW(0, L"BUTTON", text,
		WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
		0, 0, 10, 10, a.hwnd, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
	SendMessageW(h, WM_SETFONT, (WPARAM)a.fontUI, TRUE);
	return h;
}

// Drop-down list (replaces the cycling buttons).
static HWND makeCombo(App& a, int id, std::initializer_list<const wchar_t*> items)
{
	HWND h = CreateWindowExW(0, L"COMBOBOX", L"",
		WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
		0, 0, S(160), S(280), a.hwnd, (HMENU)(INT_PTR)id,
		GetModuleHandleW(nullptr), nullptr);
	if (!h)
		return nullptr;
	SendMessageW(h, WM_SETFONT, (WPARAM)a.fontUI, TRUE);
	for (const wchar_t* it : items)
		SendMessageW(h, CB_ADDSTRING, 0, (LPARAM)it);
	SendMessageW(h, CB_SETCURSEL, 0, 0);
	return h;
}

static HWND makeStaticMulti(App& a, int id)
{
	HWND h = CreateWindowExW(0, L"STATIC", L"",
		WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
		0, 0, 10, 10, a.hwnd, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
	SendMessageW(h, WM_SETFONT, (WPARAM)a.fontMono, TRUE);
	return h;
}

// Parses the custom Wild step from the full-width field below the dropdown
// (decimal or 0x…, up to 256 bits). Empty / invalid text clears the step.
static bool readWildStepAbs(App& a)
{
	a.wildStepAbs.SetInt32(0);
	if (!a.editWStepAbs)
		return false;
	wchar_t b[120] = {};
	GetWindowTextW(a.editWStepAbs, b, 120);
	std::wstring s(b);
	const size_t p0 = s.find_first_not_of(L" \t");
	if (p0 == std::wstring::npos)
		return false;
	const size_t p1 = s.find_last_not_of(L" \t");
	s = s.substr(p0, p1 - p0 + 1);
	Int v;
	if (!readNum(s, v) || v.IsZero() || !v.IsLower(&secp::N))
		return false;
	a.wildStepAbs.Set(&v);
	return true;
}

// Places the Wild-step dropdown (always full width of its cell).
static void layoutWildStep(App& a)
{
	const RECT c = a.wildStepCell;
	if (!a.btnWildStep || c.right <= c.left || c.bottom <= c.top)
		return;
	move(a.btnWildStep, c.left, c.top, c.right - c.left, c.bottom - c.top);
}

static void updateModeVisibility(App& a)
{
	bool priv = (a.inputMode == 0);
	bool comp = (a.inputMode == 1);
	bool pub = (a.inputMode == 2);
	ShowWindow(a.editX, priv ? SW_SHOW : SW_HIDE);
	ShowWindow(a.editComp, comp ? SW_SHOW : SW_HIDE);
	ShowWindow(a.editQx, pub ? SW_SHOW : SW_HIDE);
	ShowWindow(a.editQy, pub ? SW_SHOW : SW_HIDE);
	if (a.chkAutoX)
		ShowWindow(a.chkAutoX, priv ? SW_SHOW : SW_HIDE);

	const wchar_t* hint = priv ? I18n::w(S_HINT_X).c_str() :
		(comp ? I18n::w(S_HINT_COMP).c_str() : I18n::w(S_HINT_QY).c_str());
	SetWindowTextW(a.hintData, hint);

	SendMessageW(a.btnMode, CB_SETCURSEL, (WPARAM)a.inputMode, 0);
}

static void updateRangeLabels(App& a)
{
	SetWindowTextW(a.labels[0], a.pow2 ? I18n::w(S_LBL_MIN_POW2).c_str()
		: I18n::w(S_LBL_MIN).c_str());
	SetWindowTextW(a.labels[1], a.pow2 ? I18n::w(S_LBL_MAX_POW2).c_str()
		: I18n::w(S_LBL_MAX).c_str());
	SetWindowTextW(a.hintRange, a.pow2 ? I18n::w(S_HINT_RANGE_POW2).c_str()
		: I18n::w(S_HINT_RANGE_HEX).c_str());
	SetWindowTextW(a.chkPow2, I18n::w(S_CHK_POW2).c_str());
}

// Fills a drop-down from a contiguous run of localized ids and keeps the choice.
static void fillCombo(HWND h, int firstId, int count, int sel)
{
	if (!h)
		return;
	SendMessageW(h, CB_RESETCONTENT, 0, 0);
	for (int i = 0; i < count; i++)
		SendMessageW(h, CB_ADDSTRING, 0, (LPARAM)I18n::w(firstId + i).c_str());
	if (sel < 0 || sel >= count)
		sel = 0;
	SendMessageW(h, CB_SETCURSEL, (WPARAM)sel, 0);
}

static bool g_rdrandHw = false;

// Re-applies every localized text (called on start and on the EN/RU switch).
static const wchar_t* bucketRuleName(int rule);
static void applyLanguage(App& a)
{
	I18n::setLang(a.lang);

	// labels
	SetWindowTextW(a.labels[2], I18n::w(S_LBL_K).c_str());
	SetWindowTextW(a.labels[3], I18n::w(S_LBL_DP).c_str());
	SetWindowTextW(a.labels[4], I18n::w(S_LBL_ITER).c_str());
	SetWindowTextW(a.labels[5], I18n::w(S_LBL_STEP).c_str());
	SetWindowTextW(a.labels[6], I18n::w(S_LBL_TAME).c_str());
	SetWindowTextW(a.labels[7], I18n::w(S_LBL_WILD).c_str());
	SetWindowTextW(a.labels[8], I18n::w(S_LBL_TAME_MODE).c_str());
	SetWindowTextW(a.labels[9], I18n::w(S_LBL_WILD_MODE).c_str());
	SetWindowTextW(a.labels[10], I18n::w(S_LBL_DIR).c_str());
	SetWindowTextW(a.labels[11], I18n::w(S_LBL_DPG).c_str());
	SetWindowTextW(a.labels[12], I18n::w(S_LBL_GPU).c_str());
	SetWindowTextW(a.labels[13], I18n::w(S_LBL_TBL).c_str());
	SetWindowTextW(a.labels[14], I18n::w(S_LBL_RULE).c_str());
	SetWindowTextW(a.labels[16], I18n::w(S_LBL_WSTEP).c_str());
	SetWindowTextW(a.labels[17], I18n::w(S_LBL_TSPAN).c_str());
	SetWindowTextW(a.labels[18], I18n::w(S_LBL_TSTART).c_str());
	{
		std::wstring rngLabel = I18n::w(S_LBL_RNG);
		if (g_rdrandHw)
			rngLabel += L" (RDRAND ✓)";
		SetWindowTextW(a.labels[15], rngLabel.c_str());
	}

	// buttons / checkboxes
	SetWindowTextW(a.btnAuto, I18n::w(S_BTN_AUTO).c_str());
	SetWindowTextW(a.btnStart, I18n::w(S_BTN_START).c_str());
	SetWindowTextW(a.btnStop, I18n::w(S_BTN_STOP).c_str());
	SetWindowTextW(a.btnClear, I18n::w(S_BTN_CLEAR).c_str());
	SetWindowTextW(a.btnCopyLog, I18n::w(S_BTN_COPYLOG).c_str());
	SetWindowTextW(a.btnLegend, I18n::w(S_BTN_LEGEND).c_str());
	SetWindowTextW(a.btnTableEdit, I18n::w(S_BTN_TBLEDIT).c_str());
	SetWindowTextW(a.chkGpu, I18n::w(S_BTN_GPU).c_str());
	SetWindowTextW(a.chkTdr, I18n::w(S_CHK_TDR).c_str());
	SetWindowTextW(a.chkAutoX, I18n::w(S_CHK_AUTOX).c_str());
	SetWindowTextW(a.btnAbout, I18n::w(S_BTN_ABOUT).c_str());

	// scalar-circle settings
	if (a.lblCirclePts)
		SetWindowTextW(a.lblCirclePts, I18n::w(S_CIRCLE_PTS).c_str());
	if (a.lblCircleDot)
		SetWindowTextW(a.lblCircleDot, I18n::w(S_CIRCLE_DOT).c_str());
	{
		int sel = 0;
		for (int i = 0; i < kCirclePtsCount; i++)
			if (kCirclePtsValues[i] == a.circleSamples) sel = i;
		fillCombo(a.btnCirclePts, S_CPTS0, kCirclePtsCount, sel);
		sel = 0;
		for (int i = 0; i < kCircleDotCount; i++)
			if (kCircleDotValues[i] == a.circleDot) sel = i;
		fillCombo(a.btnCircleDot, S_CDOT0, kCircleDotCount, sel);
	}

	// drop-downs (items are localized too)
	fillCombo(a.btnMode, S_MODE0, 3, a.inputMode);
	fillCombo(a.btnTameMode, S_TAME_MODE0, 2, a.tameMode);
	fillCombo(a.btnWildMode, S_WILD_MODE0, 2, a.wildMode);
	fillCombo(a.btnDp, S_DPG0, 2, a.dpGpu ? 0 : 1);
	fillCombo(a.btnDir, S_DIR0, 4, a.dirMode);
	fillCombo(a.btnTableMode, S_TBL0, 7, a.tableShape);
	fillCombo(a.btnTableRule, S_RULE0, 8, a.bucketRule);
	if (a.btnTableRule)          // rules 8..30 are generated names
	{
		for (int i = 8; i <= 30; i++)
			SendMessageW(a.btnTableRule, CB_ADDSTRING, 0,
				(LPARAM)bucketRuleName(i));
		SendMessageW(a.btnTableRule, CB_SETCURSEL, (WPARAM)a.bucketRule, 0);
	}
	fillCombo(a.btnRng, S_RNG0, 4, a.rngMode);
	{
		int sel = 0;
		if (a.wildStepManual)
			sel = kWildStepManualIdx;
		else
			for (int i = 0; i < kWildStepCount; i++)
				if (kWildStepDivs[i] == a.wildStepDiv) sel = i;
		// presets + the trailing "custom step" item
		fillCombo(a.btnWildStep, S_WSTEP0, kWildStepCount + 1, sel);
		if (a.lblWStepAbs)
			SetWindowTextW(a.lblWStepAbs, I18n::w(S_LBL_WSTEPABS).c_str());
		layoutWildStep(a);
		sel = 0;
		for (int i = 0; i < kTameSpanCount; i++)
			if (kTameSpanEighths[i] == a.tameSpan) sel = i;
		fillCombo(a.btnTameSpan, S_SPAN0, kTameSpanCount, sel);
		sel = 0;
		for (int i = 0; i < kTameStartCount; i++)
			if (kTameStartEighths[i] == a.tameStart) sel = i;
		fillCombo(a.btnTameStart, S_TSTART0, kTameStartCount, sel);
	}

	// state-dependent labels
	updateModeVisibility(a);
	updateRangeLabels(a);
	if (!a.running && !a.haveStats)
		setStatus(a, I18n::w(S_ST_READY).c_str());

	// the legend text is language dependent: close it, it reopens translated
	if (a.legendWnd)
	{
		DestroyWindow(a.legendWnd);
		a.legendWnd = nullptr;
	}
	if (a.aboutWnd)
	{
		DestroyWindow(a.aboutWnd);
		a.aboutWnd = nullptr;
	}
	// owner-draw buttons keep their last picture until invalidated, so repaint
	// the language tabs (the active one is highlighted) and the About button
	if (a.btnEn)
		InvalidateRect(a.btnEn, nullptr, TRUE);
	if (a.btnRu)
		InvalidateRect(a.btnRu, nullptr, TRUE);
	if (a.btnAbout)
		InvalidateRect(a.btnAbout, nullptr, TRUE);
	if (a.hwnd)
		InvalidateRect(a.hwnd, nullptr, FALSE);
}


static void layoutControls(App& a)
{
	if (!a.hwnd)
		return;

	RECT rc;
	GetClientRect(a.hwnd, &rc);
	const int W = rc.right, H = rc.bottom;

	const int leftW = std::min(S(520), W - S(160));
	const int x0 = S(12);
	const int inner = leftW - S(24);

	int y = S(46);

	// 1. Input mode
	int gy = y;
	a.groups[0] = { x0, gy, x0 + leftW, gy + S(64) };
	move(a.btnMode, x0 + S(8), gy + S(22), inner - S(16), S(28));
	y = gy + S(68);

	// 2. Data
	gy = y;
	a.groups[1] = { x0, gy, x0 + leftW, gy + S(76) };
	{
		int ex = x0 + S(8), ey = gy + S(22), ew = inner - S(16), eh = S(28);
		move(a.editX, ex, ey, ew, eh);
		move(a.editComp, ex, ey, ew, eh);
		move(a.editQx, ex, ey, (ew - S(8)) / 2, eh);
		move(a.editQy, ex + (ew - S(8)) / 2 + S(8), ey, (ew - S(8)) / 2, eh);
		move(a.hintData, ex, ey + S(32), ew, S(20));
	}
	y = gy + S(80);

	// 3. Range
	gy = y;
	a.groups[2] = { x0, gy, x0 + leftW, gy + S(104) };
	{
		int ex = x0 + S(8);
		move(a.chkPow2, ex, gy + S(22), (inner - S(24)) / 2, S(22));
		move(a.chkAutoX, ex + (inner - S(24)) / 2 + S(8), gy + S(22), (inner - S(24)) / 2, S(22));
		int rowY = gy + S(48);
		move(a.labels[0], ex, rowY + S(6), S(74), S(18));
		move(a.editRmin, ex + S(78), rowY, S(150), S(28));
		move(a.labels[1], ex + S(238), rowY + S(6), S(84), S(18));
		move(a.editRmax, ex + S(326), rowY, S(150), S(28));
		move(a.hintRange, ex, rowY + S(30), inner - S(16), S(20));
	}
	y = gy + S(108);

	// 4. Parameters: 3-column grid, numeric fields of equal width and aligned,
	// combos grouped by meaning (RNG -> Tame starts+window -> Wild -> GPU/DP)
	gy = y;
	a.groups[3] = { x0, gy, x0 + leftW, gy + S(450) };
	{
		const int ex = x0 + S(8);
		const int gap = S(8);
		const int colW = (inner - S(16) - gap * 2) / 3;   // three equal columns
		const int twoW = (inner - S(16) - gap) / 2;       // two equal columns
		const int cx0 = ex;
		const int cx1 = ex + colW + gap;
		const int cx2 = cx1 + colW + gap;
		const int dx1 = ex + twoW + gap;
		auto lblAbove = [&](HWND lbl, HWND fld, int lx, int ry, int w)
		{
			move(lbl, lx, ry, w, S(16));
			move(fld, lx, ry + S(18), w, S(28));
		};
		auto lblInline = [&](HWND lbl, HWND fld, int lx, int ry, int w, int lblW)
		{
			move(lbl, lx, ry + S(6), lblW, S(18));
			move(fld, lx + lblW, ry, w - lblW, S(28));
		};

		// K | dpBit | MAX_ITER
		lblAbove(a.labels[2], a.editK, cx0, gy + S(20), colW);
		lblAbove(a.labels[3], a.editDp, cx1, gy + S(20), colW);
		lblAbove(a.labels[4], a.editMaxIter, cx2, gy + S(20), colW);
		// Tame | Wild | jumps per step
		lblAbove(a.labels[6], a.editTame, cx0, gy + S(70), colW);
		lblAbove(a.labels[7], a.editWild, cx1, gy + S(70), colW);
		lblAbove(a.labels[5], a.editJumps, cx2, gy + S(70), colW);
		// RNG (above the herd menus)
		lblInline(a.labels[15], a.btnRng, ex, gy + S(120), inner - S(16), S(150));
		// Tame starts, and its window/start menus right under it
		lblInline(a.labels[8], a.btnTameMode, ex, gy + S(152), inner - S(16), S(150));
		lblAbove(a.labels[17], a.btnTameSpan, cx0, gy + S(184), twoW);
		lblAbove(a.labels[18], a.btnTameStart, dx1, gy + S(184), twoW);
		// Wild settings on their own row
		lblAbove(a.labels[9], a.btnWildMode, cx0, gy + S(234), twoW);
		move(a.labels[16], dx1, gy + S(234), twoW, S(16));
		a.wildStepCell.left = dx1;
		a.wildStepCell.top = gy + S(252);
		a.wildStepCell.right = dx1 + twoW;
		a.wildStepCell.bottom = gy + S(252) + S(28);
		layoutWildStep(a);
		// custom step, absolute value: full-width row under the dropdown
		{
			const int ry = gy + S(282);
			move(a.lblWStepAbs, ex, ry + S(5), S(170), S(18));
			move(a.editWStepAbs, ex + S(174), ry, inner - S(16) - S(174), S(26));
		}
		// Direction | DP | Use GPU, then the device menu under the checkbox
		lblAbove(a.labels[10], a.btnDir, cx0, gy + S(314), colW);
		lblAbove(a.labels[11], a.btnDp, cx1, gy + S(314), colW);
		move(a.chkGpu, cx2, gy + S(336), colW, S(28));
		move(a.chkTdr, cx2, gy + S(310), colW, S(24));   // anti-TDR split on/off
		ShowWindow(a.labels[12], SW_HIDE);          // no separate "GPU:" caption
		// full-width device list: the card name must be visible as a whole
		move(a.btnDev, ex, gy + S(364), inner - S(16), S(28));
		// table shape | rule | editor
		move(a.labels[13], cx0, gy + S(396), colW, S(16));
		move(a.labels[14], cx1, gy + S(396), colW, S(16));
		move(a.btnTableMode, cx0, gy + S(414), colW, S(28));
		move(a.btnTableRule, cx1, gy + S(414), colW, S(28));
		move(a.btnTableEdit, cx2, gy + S(414), colW, S(28));
	}
	y = gy + S(456);

	// 5. Control
	gy = y;
	a.groups[4] = { x0, gy, x0 + leftW, gy + S(128) };
	{
		int ex = x0 + S(8);
		move(a.btnAuto, ex, gy + S(22), S(150), S(28));
		move(a.btnStart, ex + S(160), gy + S(22), S(150), S(28));
		move(a.btnStop, ex + S(320), gy + S(22), inner - S(336), S(28));
		const int bw = (inner - S(32)) / 3;
		move(a.btnClear, ex, gy + S(56), bw, S(26));
		move(a.btnAutoRestart, ex + bw + S(8), gy + S(56), bw, S(26));
		move(a.btnLegend, ex + 2 * (bw + S(8)), gy + S(56), bw, S(26));
		move(a.status, ex, gy + S(84), inner - S(16), S(34));
		a.progressRect.left = ex;
		a.progressRect.top = gy + S(120);
		a.progressRect.right = ex + inner - S(16);
		a.progressRect.bottom = a.progressRect.top + S(8);
	}

	// language switch + about (top-right, in the header strip)
	move(a.btnAbout, W - S(196), S(10), S(76), S(24));
	move(a.btnEn, W - S(114), S(10), S(46), S(24));
	move(a.btnRu, W - S(64), S(10), S(46), S(24));

	// Log panel + circle panel; the "copy log" button sits in the strip right
	// above the log (the log itself starts one row lower)
	const int circleW = S(300);
	int logX = leftW + S(8);
	const int logTop = S(40);
	const int copyRow = S(24);
	int circleX = W - circleW - S(12);
	move(a.btnCopyLog, logX + S(4), logTop, S(150), copyRow);
	int logY = logTop + copyRow + S(6);

	// Bottom strip: whole group order [1, N) in power-of-two sectors
	const int barH = S(92);
	int barTop = H - S(12) - barH;
	if (barTop < S(886))
		barTop = S(886);                       // keep clear of the left column
	a.rangeBarRect.left = S(12);
	a.rangeBarRect.top = barTop;
	a.rangeBarRect.right = W - S(12);
	a.rangeBarRect.bottom = H - S(12);

	int panelsBottom = barTop - S(8);
	a.logRect.left = logX;
	a.logRect.top = logY;
	a.logRect.right = circleX - S(8);
	a.logRect.bottom = panelsBottom;
	a.circleRect.left = circleX;
	a.circleRect.top = logY;
	a.circleRect.right = W - S(12);
	a.circleRect.bottom = logY + S(342) + circleStripH();
	if (a.circleRect.bottom > panelsBottom)
		a.circleRect.bottom = panelsBottom;

	// Scalar-circle settings strip (points sampled per herd + dot size),
	// bottom-anchored inside the circle box
	{
		RECT r = a.circleRect;
		const int rowH = S(24);
		const int ry = r.bottom - rowH - S(8);
		const int rx = r.left + S(14);
		const int avail = (r.right - S(14)) - rx;
		const int ptsLblW = S(46), dotLblW = S(40);
		int ptsW = S(88), dotW = S(60);
		if (ptsLblW + ptsW + S(10) + dotLblW + dotW > avail)
		{
			ptsW = S(70);
			dotW = S(50);
		}
		move(a.lblCirclePts, rx, ry + S(5), ptsLblW, S(18));
		move(a.btnCirclePts, rx + ptsLblW, ry, ptsW, rowH);
		const int x2 = rx + ptsLblW + ptsW + S(10);
		move(a.lblCircleDot, x2, ry + S(5), dotLblW, S(18));
		move(a.btnCircleDot, x2 + dotLblW, ry, dotW, rowH);
	}
}

// ---------------------------------------------------------------------------
// Painting
// ---------------------------------------------------------------------------

static void drawGroup(HDC dc, const RECT& r, const wchar_t* title)
{
	HPEN pen = CreatePen(PS_SOLID, 1, RGB(51, 51, 51));
	HBRUSH br = CreateSolidBrush(COL_PANEL);
	HGDIOBJ oldPen = SelectObject(dc, pen);
	HGDIOBJ oldBr = SelectObject(dc, br);
	RoundRect(dc, r.left, r.top, r.right, r.bottom, S(10), S(10));
	SelectObject(dc, oldBr);
	SelectObject(dc, oldPen);
	DeleteObject(pen);
	DeleteObject(br);

	SetBkMode(dc, TRANSPARENT);
	SetTextColor(dc, COL_DIM);
	SelectObject(dc, g_app->fontUI);
	RECT tr = r;
	tr.left += S(10);
	tr.top += S(5);
	DrawTextW(dc, title, -1, &tr, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
}

static void drawCirclePanel(App& a, HDC dc)
{
	RECT r = a.circleRect;
	if (r.right <= r.left || r.bottom <= r.top)
		return;

	drawGroup(dc, r, I18n::w(S_CIRCLE).c_str());

	int innerL = r.left + S(14);
	int innerR = r.right - S(14);
	int top = r.top + S(32);
	int R = (innerR - innerL) / 2 - S(8);
	// bottom room: legend (2 rows) + "outside" line + the "no data" hint, all
	// above the settings strip
	int maxR = (r.bottom - circleStripH() - top - S(112)) / 2;
	if (R > maxR) R = maxR;
	if (R < S(20))
		return;
	int cx = (innerL + innerR) / 2;
	int cy = top + R + S(16);

	// circle outline
	HPEN pen = CreatePen(PS_SOLID, 1, RGB(70, 70, 70));
	HGDIOBJ op = SelectObject(dc, pen);
	HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
	Ellipse(dc, cx - R, cy - R, cx + R, cy + R);
	SelectObject(dc, ob);
	SelectObject(dc, op);
	DeleteObject(pen);

	// separator above the settings strip
	{
		HPEN sp = CreatePen(PS_SOLID, 1, RGB(45, 45, 45));
		HGDIOBJ o = SelectObject(dc, sp);
		MoveToEx(dc, r.left + S(10), r.bottom - circleStripH(), nullptr);
		LineTo(dc, r.right - S(10), r.bottom - circleStripH());
		SelectObject(dc, o);
		DeleteObject(sp);
	}

	// ticks
	for (int m = 0; m < 64; m++)
	{
		double ang = (double)m / 64.0 * 6.283185307179586;
		double sn = sin(ang);
		double cs = cos(ang);
		bool major = (m % 8 == 0);
		int len = major ? S(9) : S(4);
		COLORREF col = major ? RGB(140, 140, 140) : RGB(70, 70, 70);
		HPEN tp = CreatePen(PS_SOLID, major ? 2 : 1, col);
		HGDIOBJ o = SelectObject(dc, tp);
		MoveToEx(dc, cx + (int)(R * sn), cy - (int)(R * cs), nullptr);
		LineTo(dc, cx + (int)((R - len) * sn), cy - (int)((R - len) * cs));
		SelectObject(dc, o);
		DeleteObject(tp);
	}

	SetBkMode(dc, TRANSPARENT);
	SelectObject(dc, a.fontUI);
	SetTextColor(dc, RGB(200, 200, 200));
	RECT tr = { cx - S(40), cy - R - S(24), cx + S(40), cy - R - S(4) };
	DrawTextW(dc, L"min", -1, &tr, DT_CENTER | DT_BOTTOM | DT_SINGLELINE | DT_NOPREFIX);
	tr.top = cy + R + S(4);
	tr.bottom = cy + R + S(24);
	DrawTextW(dc, L"max", -1, &tr, DT_CENTER | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);

	auto plot = [&](float p, HBRUSH br, int rad)
	{
		if (!(p >= 0.0f) || p > 1.0f)
			return;
		// 0 / 1 = the point is outside [min,max) (Solver pins it to the seam):
		// draw it a bit to the side of the seam and smaller, so both wings of the
		// herd stay visible instead of piling up on the same pixel at 12 o'clock.
		bool outside = (p <= 0.0f) || (p >= 1.0f);
		double ang = outside
			? (p <= 0.0f ? -0.055 : 0.055)
			: (double)p * 6.283185307179586;
		int rr = outside ? (rad > S(2) ? S(2) : rad) : rad;
		int px = cx + (int)(R * sin(ang));
		int py = cy - (int)(R * cos(ang));
		HGDIOBJ obb = SelectObject(dc, br);
		Ellipse(dc, px - rr, py - rr, px + rr, py + rr);
		SelectObject(dc, obb);
	};

	// Dot radius: user setting (1..4 px). The solver already limits how many
	// points it samples ("Points:" dropdown), so the circle draws all of them —
	// no second thinning pass, which used to make the ring look randomly sparse.
	const int dotR = std::max(1, S(std::min(4, std::max(1, a.circleDot))));

	int stride = 1;
	{
		// safety valve for extreme budgets: keep the repaint fast and the ring
		// symmetric (an odd stride keeps the ±Wild wings alternating)
		const int maxDrawn = 16000;
		int totalPts = (int)(a.tamePos.size() + a.wildPos.size());
		if (totalPts > maxDrawn)
		{
			stride = totalPts / maxDrawn + 1;
			if ((stride & 1) == 0)
				stride++;
		}
	}
	{
		HBRUSH brTame = CreateSolidBrush(COL_CYAN);
		HBRUSH brWild = CreateSolidBrush(COL_YELLOW);
		HBRUSH brX = CreateSolidBrush(COL_GREEN);
		HGDIOBJ op = SelectObject(dc, GetStockObject(NULL_PEN));
		for (size_t i = 0; i < a.tamePos.size(); i += (size_t)stride)
			plot(a.tamePos[i], brTame, dotR);
		for (size_t i = 0; i < a.wildPos.size(); i += (size_t)stride)
			plot(a.wildPos[i], brWild, dotR);
		if (a.xPos >= 0.0f)
			plot(a.xPos, brX, S(5));
		SelectObject(dc, op);
		DeleteObject(brTame);
		DeleteObject(brWild);
		DeleteObject(brX);
	}

	// legend under the circle
	int ly = cy + R + S(30);
	wchar_t buf[128];
	auto legend = [&](COLORREF col, const wchar_t* text, int& x)
	{
		HBRUSH br = CreateSolidBrush(col);
		RECT mr = { x, ly + S(3), x + S(9), ly + S(12) };
		FillRect(dc, &mr, br);
		DeleteObject(br);
		SetTextColor(dc, RGB(160, 160, 160));
		RECT t2 = { x + S(14), ly, x + S(150), ly + S(18) };
		DrawTextW(dc, text, -1, &t2, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
		x += S(26) + (int)wcslen(text) * S(7);
	};
	int lx = innerL;
	swprintf(buf, 128, L"%s%d", I18n::w(S_CIRCLE_TAME).c_str(), (int)a.tamePos.size());
	legend(COL_CYAN, buf, lx);
	swprintf(buf, 128, L"%s%d", I18n::w(S_CIRCLE_WILD).c_str(), (int)a.wildPos.size());
	legend(COL_YELLOW, buf, lx);

	// How much of the herd walked out of [min,max) right now (pinned to the seam)
	if (a.haveStats)
	{
		SetTextColor(dc, RGB(125, 125, 125));
		RECT t4 = { innerL, ly + S(20), innerR, ly + S(36) };
		swprintf(buf, 128, I18n::w(S_CIRCLE_OUTSIDE).c_str(),
			(unsigned)a.stats.tameOutside, (unsigned)a.stats.wildOutside);
		DrawTextW(dc, buf, -1, &t4, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
	}

	if (!a.haveStats)
	{
		SetTextColor(dc, RGB(85, 85, 85));
		RECT t3 = { innerL, ly + S(40), innerR, ly + S(62) };
		DrawTextW(dc, I18n::w(S_CIRCLE_NODATA).c_str(), -1, &t3,
			DT_CENTER | DT_TOP | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
	}
	else if (a.xPos < 0.0f)
	{
		SetTextColor(dc, RGB(85, 85, 85));
		RECT t3 = { innerL, ly + S(40), innerR, ly + S(62) };
		DrawTextW(dc, I18n::w(S_CIRCLE_NOX).c_str(), -1, &t3,
			DT_CENTER | DT_TOP | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
	}
}

static void drawLog(App& a, HDC dc)
{
	RECT r = a.logRect;
	if (r.right <= r.left || r.bottom <= r.top)
		return;

	HBRUSH bg = CreateSolidBrush(RGB(0, 0, 0));
	FillRect(dc, &r, bg);
	DeleteObject(bg);

	HPEN pen = CreatePen(PS_SOLID, 1, RGB(51, 51, 51));
	HGDIOBJ op = SelectObject(dc, pen);
	HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
	Rectangle(dc, r.left, r.top, r.right, r.bottom);
	SelectObject(dc, ob);
	SelectObject(dc, op);
	DeleteObject(pen);

	const int lh = S(17);
	const int sbW = S(12);
	const int padL = S(8);
	const int padT = S(8);
	const int padR = S(8);
	const int textW = (r.right - sbW - padR) - (r.left + padL);
	int vis = (r.bottom - r.top - 2 * padT) / lh;
	if (vis < 1) vis = 1;
	a.logVisLines = vis;

	const int total = (int)a.logLines.size();
	if (a.logScroll > total - vis) a.logScroll = total - vis;
	if (a.logScroll < 0) a.logScroll = 0;
	if (total <= vis) a.logScroll = 0;

	SetBkMode(dc, TRANSPARENT);
	SelectObject(dc, a.fontMono);
	for (int i = 0; i < vis; i++)
	{
		int idx = a.logScroll + i;
		if (idx >= total)
			break;
		if (a.logLines[idx].empty())
			continue;
		SetTextColor(dc, logColor(a.logCls[idx]));
		RECT tr = { r.left + padL, r.top + padT + i * lh,
			r.left + padL + textW, r.top + padT + (i + 1) * lh };
		DrawTextW(dc, a.logLines[idx].c_str(), -1, &tr,
			DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
	}

	// scrollbar
	if (total > vis)
	{
		int trackTop = r.top + S(4);
		int trackBot = r.bottom - S(4);
		int trackH = trackBot - trackTop;
		int maxScroll = total - vis;
		int thumbH = (int)((double)vis / total * trackH);
		if (thumbH < S(16)) thumbH = S(16);
		if (thumbH > trackH) thumbH = trackH;
		int maxY = trackH - thumbH;
		int thumbTop = trackTop + (maxY > 0 ? (int)((double)a.logScroll / maxScroll * maxY) : 0);
		a.logThumb.left = r.right - sbW - S(2);
		a.logThumb.right = r.right - S(4);
		a.logThumb.top = thumbTop;
		a.logThumb.bottom = thumbTop + thumbH;

		HBRUSH tb = CreateSolidBrush(RGB(30, 30, 30));
		RECT tr2 = { a.logThumb.left, trackTop, a.logThumb.right, trackBot };
		FillRect(dc, &tr2, tb);
		DeleteObject(tb);
		HBRUSH th = CreateSolidBrush(RGB(110, 110, 110));
		FillRect(dc, &a.logThumb, th);
		DeleteObject(th);
	}
	else
	{
		a.logThumb = { 0, 0, 0, 0 };
	}
}

static void drawProgress(App& a, HDC dc)
{
	RECT r = a.progressRect;
	if (r.right <= r.left)
		return;

	HBRUSH brBg2 = CreateSolidBrush(RGB(26, 26, 26));
	FillRect(dc, &r, brBg2);
	DeleteObject(brBg2);

	double pct = a.haveStats ? a.stats.percent : 0.0;
	if (pct < 0) pct = 0;
	if (pct > 100) pct = 100;
	RECT fill = r;
	fill.right = r.left + (LONG)((r.right - r.left) * pct / 100.0);
	if (a.haveStats)
	{
		HBRUSH br = CreateSolidBrush(COL_GREEN);
		FillRect(dc, &fill, br);
		DeleteObject(br);
	}
	HPEN pen = CreatePen(PS_SOLID, 1, RGB(51, 51, 51));
	HGDIOBJ op = SelectObject(dc, pen);
	HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
	Rectangle(dc, r.left, r.top, r.right, r.bottom);
	SelectObject(dc, ob);
	SelectObject(dc, op);
	DeleteObject(pen);

	if (a.haveStats)
	{
		wchar_t b[64];
		swprintf(b, 64, L"%.1f%%", pct);
		SetBkMode(dc, TRANSPARENT);
		SetTextColor(dc, COL_DIM);
		SelectObject(dc, a.fontUI);
		RECT tr = r;
		tr.top -= S(16);
		tr.bottom = r.top - S(2);
		DrawTextW(dc, b, -1, &tr, DT_RIGHT | DT_BOTTOM | DT_SINGLELINE | DT_NOPREFIX);
	}
}


// ---------------------------------------------------------------------------
// Control creation
// ---------------------------------------------------------------------------

static std::wstring getText(HWND h)
{
	if (!h)
		return std::wstring();
	int n = GetWindowTextLengthW(h);
	if (n <= 0)
		return std::wstring();
	std::wstring s((size_t)n + 1, L'\0');
	GetWindowTextW(h, &s[0], n + 1);
	s.resize((size_t)n);
	return s;
}

static void enumerateDevices(App& a)
{
	a.deviceNames.clear();
	a.deviceSms.clear();
	a.deviceCount = kgpu_device_count();
	for (int i = 0; i < a.deviceCount; i++)
	{
		char name[256] = { 0 };
		int sms = 0, maj = 0, min = 0;
		if (kgpu_device_info(i, name, 256, &sms, &maj, &min) == 0)
		{
			std::wstring n = toW(name);
			wchar_t buf[512];
			swprintf(buf, 512, L"GPU #%d: %s (%d SM, CC %d.%d)", i, n.c_str(), sms, maj, min);
			a.deviceNames.push_back(buf);
			a.deviceSms.push_back(sms);
		}
		else
		{
			wchar_t buf[64];
			swprintf(buf, 64, L"GPU #%d", i);
			a.deviceNames.push_back(buf);
			a.deviceSms.push_back(0);
		}
	}
	if (a.deviceCount > 0)
	{
		if (a.btnDev)
		{
			SendMessageW(a.btnDev, CB_RESETCONTENT, 0, 0);
			for (size_t i = 0; i < a.deviceNames.size(); i++)
				SendMessageW(a.btnDev, CB_ADDSTRING, 0, (LPARAM)a.deviceNames[i].c_str());
			SendMessageW(a.btnDev, CB_SETCURSEL, 0, 0);
		}
		a.deviceIdx = 0;

		// Default herd size: fill the SMs (one GPU thread per kangaroo).
		int sms = a.deviceSms.empty() ? 0 : a.deviceSms[0];
		if (sms > 0)
		{
			int herd = sms * 192;
			if (herd < 64) herd = 64;
			if (herd > 4096) herd = 4096;
			SetWindowTextW(a.editTame, std::to_wstring(herd).c_str());
			SetWindowTextW(a.editWild, std::to_wstring(herd).c_str());
		}
	}
	else
	{
		if (a.btnDev)
			SendMessageW(a.btnDev, CB_ADDSTRING, 0, (LPARAM)L"GPU не найден (CPU)");
		a.useGpu = false;
	}
}

static void createControls(App& a)
{
	a.btnMode = makeCombo(a, IDC_MODE_BTN,
		{ L"приватный x", L"compressed Q", L"Q.X, Q.Y" });

	a.editX = makeEdit(a, IDC_EDIT_X, L"11111");
	a.editComp = makeEdit(a, IDC_EDIT_COMP, L"");
	a.editQx = makeEdit(a, IDC_EDIT_QX, L"");
	a.editQy = makeEdit(a, IDC_EDIT_QY, L"");

	a.chkPow2 = makeBtn(a, IDC_CHK_POW2, L"Степени 2 (11 → 2^11)");
	a.chkAutoX = makeBtn(a, IDC_CHK_AUTOX, L"Диапазон из x");
	a.editRmin = makeEdit(a, IDC_EDIT_RMIN, L"");
	a.editRmax = makeEdit(a, IDC_EDIT_RMAX, L"");

	a.editK = makeEdit(a, IDC_EDIT_K, L"");
	a.editDp = makeEdit(a, IDC_EDIT_DP, L"");
	a.editMaxIter = makeEdit(a, IDC_EDIT_MAXITER, L"");
	a.editJumps = makeEdit(a, IDC_EDIT_JUMPS, L"");
	a.editTame = makeEdit(a, IDC_EDIT_TAME, L"256");
	a.editWild = makeEdit(a, IDC_EDIT_WILD, L"256");

	a.btnTameMode = makeCombo(a, IDC_BTN_TAME_MODE, { L"равномерно", L"случайно" });
	a.btnWildMode = makeCombo(a, IDC_BTN_WILD_MODE, { L"симметрично", L"случайно" });
	a.btnDp = makeCombo(a, IDC_BTN_DP, { L"DP на GPU", L"DP на CPU" });

	a.btnDir = makeCombo(a, IDC_BTN_DIR,
		{ L"R (вверх)", L"L (вниз)", L"y чётный ↑ / нечётный ↓", L"y чётный ↓ / нечётный ↑" });
	a.chkGpu = makeBtn(a, IDC_CHK_GPU, L"Использовать GPU");
	a.chkTdr = makeBtn(a, IDC_CHK_TDR, L"дробить J");
	a.btnDev = makeCombo(a, IDC_BTN_DEV, {});
	a.btnTableMode = makeCombo(a, IDC_BTN_TABLE_MODE,
		{ L"2^i", L"геом. 2^(base+i)", L"перестановка 2^i", L"инверсия 2^i",
		  L"случайные 2^e", L"равномерные скаляры", L"2^i с потолком" });
	a.btnTableRule = makeCombo(a, IDC_BTN_TABLE_RULE,
		{ L"x mod K", L"clz", L"hash64(x)", L"чередование", L"биты 32..63",
		  L"свёртка", L"popcount", L"золотое умн." });
	a.btnTableEdit = makeBtn(a, IDC_BTN_TABLE_EDIT, L"Редактор таблицы…");
	a.btnRng = makeCombo(a, IDC_BTN_RNG,
		{ L"авто (RDRAND, если есть)", L"RDRAND — аппаратный",
		  L"ОС (BCrypt)", L"Mersenne Twister" });
	a.btnWildStep = makeCombo(a, IDC_BTN_WSTEP, {});   // items: applyLanguage
	a.lblWStepAbs = makeLabel(a, IDC_LBL_WSTEPABS, L"");
	a.editWStepAbs = makeEdit(a, IDC_ED_WSTEPABS, L"");

	a.btnTameSpan = makeCombo(a, IDC_BTN_TSPAN, {});
	for (int i = 0; i < kTameSpanCount; i++)
		SendMessageW(a.btnTameSpan, CB_ADDSTRING, 0, (LPARAM)kTameSpanNames[i]);
	SendMessageW(a.btnTameSpan, CB_SETCURSEL, 0, 0);

	a.btnTameStart = makeCombo(a, IDC_BTN_TSTART, {});
	for (int i = 0; i < kTameStartCount; i++)
		SendMessageW(a.btnTameStart, CB_ADDSTRING, 0, (LPARAM)kTameStartNames[i]);
	SendMessageW(a.btnTameStart, CB_SETCURSEL, 0, 0);
	a.btnAuto = makeBtn(a, IDC_BTN_AUTO, L"Auto-параметры");
	a.btnStart = makeBtn(a, IDC_BTN_START, L"▶ Старт");
	a.btnStop = makeBtn(a, IDC_BTN_STOP, L"⏹ Стоп");
	a.btnClear = makeBtn(a, IDC_BTN_CLEAR, L"Очистить лог");
	a.btnCopyLog = makeBtn(a, IDC_BTN_COPYLOG, L"Копировать лог");
	a.btnLegend = makeBtn(a, IDC_BTN_LEGEND, L"Легенда / справка");
	a.btnAutoRestart = makeBtn(a, IDC_BTN_RESTART, L"Auto");
	a.btnEn = makeBtn(a, IDC_BTN_LANG_EN, L"EN");
	a.btnRu = makeBtn(a, IDC_BTN_LANG_RU, L"RU");
	a.btnAbout = makeBtn(a, IDC_BTN_ABOUT, L"About");

	// scalar-circle panel: sample density + dot size (created empty, the items
	// are filled by applyLanguage so they follow the language switch)
	a.btnCirclePts = makeCombo(a, IDC_BTN_CPTS, {});
	a.btnCircleDot = makeCombo(a, IDC_BTN_CDOT, {});
	a.lblCirclePts = makeLabel(a, IDC_LBL_CPTS, L"");
	a.lblCircleDot = makeLabel(a, IDC_LBL_CDOT, L"");

	a.labels[0] = makeLabel(a, IDC_LABEL_MIN, L"min = 2^a");
	a.labels[1] = makeLabel(a, IDC_LABEL_MAX, L"max = 2^b");
	a.labels[2] = makeLabel(a, IDC_LABEL_K, L"K");
	a.labels[3] = makeLabel(a, IDC_LABEL_DP, L"dpBit");
	a.labels[4] = makeLabel(a, IDC_LABEL_ITER, L"MAX_ITER");
	a.labels[5] = makeLabel(a, IDC_LABEL_STEP, L"прыж/шаг");
	a.labels[6] = makeLabel(a, IDC_LABEL_TAME, L"Tame");
	a.labels[7] = makeLabel(a, IDC_LABEL_WILD, L"Wild");
	a.labels[8] = makeLabel(a, 0, L"Tame старты:");
	a.labels[9] = makeLabel(a, 0, L"Wild старты:");
	a.labels[10] = makeLabel(a, 0, L"Направление:");
	a.labels[11] = makeLabel(a, 0, L"DP:");
	a.labels[12] = makeLabel(a, 0, L"GPU:");
	a.labels[13] = makeLabel(a, 0, L"Таблица:");
	a.labels[14] = makeLabel(a, 0, L"Выбор:");
	a.labels[15] = makeLabel(a, 0, L"ГСЧ:");
	a.labels[16] = makeLabel(a, 0, L"Шаг симм. Wild:");
	a.labels[17] = makeLabel(a, 0, L"Шаг Tame (окно):");
	a.labels[18] = makeLabel(a, 0, L"Старт Tame:");

	a.hintData = makeLabel(a, IDC_HINT_DATA, L"");
	a.hintRange = makeLabel(a, IDC_HINT_RANGE, L"");
	a.status = makeStaticMulti(a, IDC_STATUS);

	EnableWindow(a.btnStop, FALSE);
	updateModeVisibility(a);
	updateRangeLabels(a);
}

// ---------------------------------------------------------------------------
// Auto parameters
// ---------------------------------------------------------------------------

static bool getRange(App& a, Int& mn, Int& mx)
{
	std::wstring s1 = trimW(getText(a.editRmin));
	std::wstring s2 = trimW(getText(a.editRmax));
	if (s1.empty() || s2.empty())
		return false;
	if (a.pow2)
	{
		long long e1 = 0, e2 = 0;
		if (!readIntW(s1, e1, 0, 255) || !readIntW(s2, e2, 0, 255) || e1 >= e2)
			return false;
		mn.SetInt32(1);
		mn.ShiftL((uint32_t)e1);
		mx.SetInt32(1);
		mx.ShiftL((uint32_t)e2);
		return true;
	}
	if (!readNum(s1, mn) || !readNum(s2, mx))
		return false;
	if (!mx.IsStrictPositive() || mn.IsGreaterOrEqual(&mx))
		return false;
	return true;
}

// Derives [2^(b-1), 2^b) from the private key x and fills the range fields when
// the "Диапазон из x" option is on and the user has not edited min/max by hand.
static void autoRangeFromX(App& a)
{
	if (!a.autoRangeX || a.updateRangeActive || a.rangeTouched || a.inputMode != 0)
		return;
	Int x;
	if (!readNum(getText(a.editX), x) || x.IsZero() || x.IsGreaterOrEqual(&secp::N))
		return;
	int bits = x.GetBitLength();
	if (bits < 2) bits = 2;
	if (bits > 255) bits = 255;

	a.updateRangeActive = true;
	if (a.pow2)
	{
		SetWindowTextW(a.editRmin, std::to_wstring(bits - 1).c_str());
		SetWindowTextW(a.editRmax, std::to_wstring(bits).c_str());
	}
	else
	{
		Int lo, hi;
		lo.SetInt32(1);
		lo.ShiftL((uint32_t)(bits - 1));
		hi.SetInt32(1);
		hi.ShiftL((uint32_t)bits);
		SetWindowTextW(a.editRmin, (L"0x" + toW(lo.GetBase16())).c_str());
		SetWindowTextW(a.editRmax, (L"0x" + toW(hi.GetBase16())).c_str());
	}
	a.updateRangeActive = false;
	updateRangeLabels(a);

	wchar_t hb[192];
	swprintf(hb, 192, I18n::w(S_HINT_RANGE_AUTO).c_str(), bits, bits - 1, bits);
	SetWindowTextW(a.hintRange, hb);
}

static void computeAuto(App& a, int& K, int& dp, uint64_t& maxIter, int& jumps)
{
	Int mn, mx;
	if (!getRange(a, mn, mx))
	{
		K = 18;
		dp = 8;
		maxIter = 1000000;
		jumps = 256;
		return;
	}
	Int W;
	W.Sub(&mx, &mn);
	int bits = W.GetBitLength();
	long long nc = 2;
	readIntW(getText(a.editTame), nc, 1, 2000000);
	long long nw = 2;
	readIntW(getText(a.editWild), nw, 1, 2000000);
	AutoTuneParams(bits, nc + nw, K, dp, jumps, maxIter);
}

// ---------------------------------------------------------------------------
// Jump table: mode selection + manual editor
// ---------------------------------------------------------------------------

static const wchar_t* tableShapeName(int shape)
{
	if (shape < 0 || shape > 6)
		shape = 0;
	return I18n::w(S_TBL0 + shape).c_str();
}

static const wchar_t* bucketRuleName(int rule)
{
	// rules 8..30 are generated: clz x[0..7], clz x[w][w+1], x[0..7] mod K
	static std::wstring dyn[31];
	if (rule >= 8 && rule <= 30)
	{
		if (dyn[rule].empty())
		{
			if (rule < 16)
				dyn[rule] = L"clz x[" + std::to_wstring(rule - 8) + L"] (32 bits)";
			else if (rule < 23)
				dyn[rule] = L"clz x[" + std::to_wstring(rule - 16) + L"][" +
					std::to_wstring(rule - 15) + L"] (64 bits)";
			else
				dyn[rule] = L"x[" + std::to_wstring(rule - 23) + L"] mod K";
		}
		return dyn[rule].c_str();
	}
	if (rule < 0 || rule > 7)
		rule = 0;
	return I18n::w(S_RULE0 + rule).c_str();
}

// Effective K: the value from the edit box, otherwise the auto value.
static int effectiveK(App& a)
{
	int K = 18, dp = 8, j = 256;
	uint64_t mi = 0;
	computeAuto(a, K, dp, mi, j);
	long long v = 0;
	if (readIntW(getText(a.editK), v, 2, 256))
		K = (int)v;
	if (K < 2) K = 2;
	if (K > 256) K = 256;
	return K;
}

// Table helpers: is the 4-limb scalar a power of two? (sets the exponent)
static bool scalarPow2Exp(const uint64_t* s, uint32_t& exp)
{
	// 4-limb scan: 2^e may live in any limb (e = 0..255)
	int limb = -1;
	for (int l = 0; l < 4; l++)
	{
		uint64_t v = s[l];
		if (!v)
			continue;
		if (v & (v - 1))
			return false;                 // more than one bit in this limb
		if (limb >= 0)
			return false;                 // bits in two different limbs
		limb = l;
	}
	if (limb < 0)
		return false;                     // zero
	uint64_t v = s[limb];
	uint32_t b = 0;
	while (!(v & 1))
	{
		v >>= 1;
		b++;
	}
	exp = (uint32_t)limb * 64u + b;
	return true;
}

static std::wstring scalarHex(const uint64_t* s)
{
	int top = 3;
	while (top > 0 && s[top] == 0)
		top--;
	std::wstring out = L"0x";
	wchar_t part[32];
	swprintf(part, 32, L"%llx", (unsigned long long)s[top]);
	out += part;
	for (int i = top - 1; i >= 0; i--)
	{
		swprintf(part, 32, L"%016llx", (unsigned long long)s[i]);
		out += part;
	}
	return out;
}

// decimal representation of a 4-limb scalar
static std::wstring scalarDec(const uint64_t* s)
{
	Int v;
	memcpy(v.bits64, s, 32);
	v.bits64[4] = 0;
	if (v.IsZero())
		return L"0";
	return toW(v.GetBase10());
}

// keeps very long strings readable and of a fixed width (first … last)
static std::wstring clipStr(const std::wstring& s, size_t limit = 44)
{
	if (s.size() <= limit)
		return s;
	size_t head = (limit > 14) ? (limit - 13) : (limit / 2);
	return s.substr(0, head) + L"…" + s.substr(s.size() - 12);
}

// log2 of a 4-limb scalar (52-bit precision is plenty for display)
static double scalarLog2(const uint64_t* s)
{
	Int v;
	memcpy(v.bits64, s, 32);
	v.bits64[4] = 0;
	int bl = v.GetBitLength();
	if (bl <= 0)
		return 0.0;
	if (bl <= 52)
		return std::log2(v.ToDouble());
	Int u(&v);
	u.ShiftR((uint32_t)(bl - 52));
	return std::log2(u.ToDouble()) + (double)(bl - 52);
}

// Rebuilds tableScalars/tableExps from the current shape (K buckets).
static void resetTableExps(App& a)
{
	int K = effectiveK(a);
	DefaultTableScalars(K, a.tableShape, a.tableScalars);
	a.tableExps.assign((size_t)K, 0xFFFFFFFFu);
	for (int i = 0; i < K; i++)
	{
		uint32_t e = 0;
		if (scalarPow2Exp(&a.tableScalars[(size_t)i * 4], e))
			a.tableExps[(size_t)i] = e;
	}
	a.tableCustom = false;
	if (a.btnTableMode)
		SendMessageW(a.btnTableMode, CB_SETCURSEL, (WPARAM)a.tableShape, 0);
	if (a.btnTableRule)
		SendMessageW(a.btnTableRule, CB_SETCURSEL, (WPARAM)a.bucketRule, 0);
}

// Ensures the table exists and its length matches K (keeps manual edits).
static void syncTableExps(App& a)
{
	int K = effectiveK(a);
	if ((int)a.tableScalars.size() != K * 4 || (int)a.tableExps.size() != K)
		resetTableExps(a);
}

static void updateTableEditor(App& a);
static void updateEditorValueInfo(App& a);
static void openTableEditor(App& a);


// ---------------------------------------------------------------------------
// Bottom bar: herd deviation from the range start, power-of-two sectors
// ---------------------------------------------------------------------------

static void drawRangeBar(App& a, HDC dc)
{
	RECT r = a.rangeBarRect;
	if (r.right - r.left < S(240) || r.bottom - r.top < S(48))
		return;

	drawGroup(dc, r, I18n::w(S_BAR).c_str());

	const int innerL = r.left + S(14);
	const int innerR = r.right - S(14);
	const int top = r.top + S(26);
	const int bottom = r.bottom - S(18);
	const int sect = 256;                      // bits 0..255 of the scalar position
	const double sx = (double)(innerR - innerL) / (double)sect;
	const int axisY = (top + bottom) / 2;
	const int upMax = std::max(S(4), axisY - top - S(2));
	const int dnMax = std::max(S(4), bottom - axisY - S(2));

	// trough
	RECT tr = { innerL, top, innerR, bottom };
	HBRUSH brT = CreateSolidBrush(RGB(16, 16, 16));
	FillRect(dc, &tr, brT);
	DeleteObject(brT);

	// shaded band: the search range [min, max) in its own power-of-two span
	{
		Int mn, mx;
		if (getRange(a, mn, mx))
		{
			int b0 = mn.GetBitLength();
			int b1 = mx.GetBitLength();
			if (b0 < 0) b0 = 0;
			if (b1 > 255) b1 = 255;
			if (b1 > b0)
			{
				int x0 = innerL + (int)(b0 * sx);
				int x1 = innerL + (int)(b1 * sx);
				if (x1 > x0)
				{
					RECT band = { x0, top, x1, bottom };
					HBRUSH brB = CreateSolidBrush(RGB(24, 30, 44));
					FillRect(dc, &band, brB);
					DeleteObject(brB);
				}
			}
		}
	}

	// sector grid: light every 4 bits, brighter every 16
	for (int b = 0; b <= 255; b += 4)
	{
		bool major = (b % 16 == 0);
		HPEN pen = CreatePen(PS_SOLID, 1, major ? RGB(64, 64, 64) : RGB(34, 34, 34));
		HGDIOBJ op = SelectObject(dc, pen);
		int x = innerL + (int)(b * sx);
		MoveToEx(dc, x, top, nullptr);
		LineTo(dc, x, bottom);
		SelectObject(dc, op);
		DeleteObject(pen);
	}

	// histogram: tame go up, wild go down, height ~ log(count)
	{
		uint32_t maxC = 1;
		for (uint32_t v : a.gTame) maxC = std::max(maxC, v);
		for (uint32_t v : a.gWild) maxC = std::max(maxC, v);
		double lmax = std::log((double)maxC + 1.0);
		if (lmax < 1e-9) lmax = 1.0;

		auto col = [&](int b, uint32_t cnt, bool wild)
		{
			if (!cnt || b < 0 || b >= sect) return;
			int x0 = innerL + (int)(b * sx);
			int x1 = innerL + (int)((b + 1) * sx);
			if (x1 - x0 < S(2)) x1 = x0 + S(2);
			int h = (int)(std::log((double)cnt + 1.0) / lmax * (double)(wild ? dnMax : upMax));
			if (h < S(2)) h = S(2);
			RECT br;
			br.left = x0;
			br.right = x1;
			if (wild) { br.top = axisY; br.bottom = axisY + h; }
			else { br.top = axisY - h; br.bottom = axisY; }
			HBRUSH bb = CreateSolidBrush(wild ? COL_YELLOW : COL_CYAN);
			FillRect(dc, &br, bb);
			DeleteObject(bb);
		};
		for (int b = 0; b < sect; b++)
		{
			if (b < (int)a.gTame.size()) col(b, a.gTame[(size_t)b], false);
			if (b < (int)a.gWild.size()) col(b, a.gWild[(size_t)b], true);
		}
	}

	// axis
	{
		HPEN pen = CreatePen(PS_SOLID, 1, RGB(70, 70, 70));
		HGDIOBJ op = SelectObject(dc, pen);
		MoveToEx(dc, innerL, axisY, nullptr);
		LineTo(dc, innerR, axisY);
		SelectObject(dc, op);
		DeleteObject(pen);
	}

	// sector labels: 2^0 … 2^224 and N at the right end
	SetBkMode(dc, TRANSPARENT);
	SelectObject(dc, a.fontUI);
	SetTextColor(dc, RGB(110, 110, 110));
	for (int b = 0; b <= 224; b += 32)
	{
		wchar_t lb[24];
		swprintf(lb, 24, L"2^%d", b);
		int x = innerL + (int)(b * sx);
		RECT lr = { x - S(24), bottom + S(1), x + S(24), bottom + S(15) };
		DrawTextW(dc, lb, -1, &lr, DT_CENTER | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
	}
	{
		RECT lr = { innerR - S(30), bottom + S(1), innerR + S(2), bottom + S(15) };
		DrawTextW(dc, L"N", -1, &lr, DT_RIGHT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
	}
	// direction hint (with the modular wrap for down walks) + counters, title row
	uint64_t tc = 0, wc = 0;
	for (uint32_t v : a.gTame) tc += v;
	for (uint32_t v : a.gWild) wc += v;
	const wchar_t* dirHint = L"R (\x2191 \x2192)";
	switch (a.dirMode)
	{
	case 1: dirHint = L"\x2190 L (\x447\x435\x440\x435\x437 0 \x2192 N)"; break;
	case 2: dirHint = L"R|\x2193 (\x447\x451\x442 y \x2191, \x43D\x435\x447\x451\x442 \x2193)"; break;
	case 3: dirHint = L"L|\x2191 (\x447\x451\x442 y \x2193, \x43D\x435\x447\x451\x442 \x2191)"; break;
	default: break;
	}
	wchar_t info[224];
	swprintf(info, 224, L"%ls   \x25B2 tame %llu   \x25BC wild %llu",
		dirHint, (unsigned long long)tc, (unsigned long long)wc);
	SetTextColor(dc, COL_DIM);
	RECT lr = { r.left + S(10), r.top + S(4), r.right - S(12), r.top + S(20) };
	DrawTextW(dc, info, -1, &lr, DT_RIGHT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
	// markers: private-key hint and the found key (absolute position)
	auto mark = [&](int bits, COLORREF c, const wchar_t* text)
	{
		if (bits < 0) return;
		if (bits > 255) bits = 255;
		int x = innerL + (int)(bits * sx);
		if (x < innerL) x = innerL;
		if (x > innerR - S(2)) x = innerR - S(2);
		HPEN pen = CreatePen(PS_SOLID, 2, c);
		HGDIOBJ op = SelectObject(dc, pen);
		MoveToEx(dc, x, top, nullptr);
		LineTo(dc, x, bottom);
		SelectObject(dc, op);
		DeleteObject(pen);
		SetTextColor(dc, c);
		RECT lr = { x + S(3), top, x + S(120), top + S(14) };
		DrawTextW(dc, text, -1, &lr, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
	};
	mark(a.hintBits, COL_VIOLET, L"x");
	mark(a.foundBits, COL_GREEN, L"key");
}


// ---------------------------------------------------------------------------
// Start / stop
// ---------------------------------------------------------------------------

static void startSolver(App& a)
{
	if (a.running)
		return;

	secp::Init();
	SolverConfig cfg;
	std::wstring err;

	// ---- Q / private key ----
	ECPoint Q;
	if (a.inputMode == 0)
	{
		Int x;
		if (!readNum(getText(a.editX), x) || x.IsZero())
			err = L"неверный приватный x (dec или 0x…)";
		else if (x.IsGreaterOrEqual(&secp::N))
			err = L"x должно быть < N";
		else
		{
			Q = secp::GetPub(x);
			if (Q.infinity)
				err = L"Q = ∞";
			else
			{
				cfg.hasXHint = true;
				cfg.xHint.Set(&x);
			}
		}
	}
	else if (a.inputMode == 1)
	{
		std::wstring t = trimW(getText(a.editComp));
		std::string s = toU8(t);
		if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
			s = s.substr(2);
		if (s.size() != 66)
			err = L"compressed Q: нужно 02/03 + 64 hex";
		else
		{
			std::string pre = s.substr(0, 2);
			bool even = false;
			bool preOk = true;
			if (pre == "02") even = true;
			else if (pre == "03") even = false;
			else preOk = false;
			if (!preOk)
				err = L"compressed Q: префикс должен быть 02 или 03";
			else
			{
				Int qx, qy;
				if (!readHexW(toW(s.substr(2)), qx))
					err = L"compressed Q: X не hex";
				else if (!secp::GetY(qx, even, qy))
					err = L"X не даёт точку на кривой";
				else
				{
					Q.x.Set(&qx);
					Q.y.Set(&qy);
					Q.infinity = false;
				}
			}
		}
	}
	else
	{
		Int qx, qy;
		if (!readHexW(getText(a.editQx), qx))
			err = L"Q.X: нужен hex (0x опционально)";
		else
		{
			std::wstring ys = trimW(getText(a.editQy));
			bool okY;
			if (ys.empty())
				okY = secp::GetY(qx, true, qy);
			else
				okY = readHexW(ys, qy);
			if (!okY)
				err = L"неверный Q.Y (или X не на кривой)";
			else
			{
				Q.x.Set(&qx);
				Q.y.Set(&qy);
				Q.infinity = false;
			}
		}
	}

	if (!err.empty())
	{
		logAppend(a, L"✗ " + err, SLOG_ERR);
		setStatus(a, I18n::w(S_ST_BADINPUT).c_str());
		return;
	}
	if (!secp::OnCurve(Q))
	{
		logAppend(a, I18n::w(S_LOG_Q_NOT_ON_CURVE).c_str(), SLOG_ERR);
		setStatus(a, I18n::w(S_ST_BADINPUT).c_str());
		return;
	}
	cfg.Qx.Set(&Q.x);
	cfg.Qy.Set(&Q.y);

	// ---- range ----
	if (!getRange(a, cfg.rangeMin, cfg.rangeMax))
	{
		if (a.inputMode == 0 && cfg.hasXHint)
		{
			int bits = cfg.xHint.GetBitLength();
			if (bits < 2) bits = 2;
			cfg.rangeMin.SetInt32(1);
			cfg.rangeMin.ShiftL((uint32_t)(bits - 1));
			cfg.rangeMax.SetInt32(1);
			cfg.rangeMax.ShiftL((uint32_t)bits);
			if (a.pow2)
			{
				wchar_t b1[16], b2[16];
				swprintf(b1, 16, L"%d", bits - 1);
				swprintf(b2, 16, L"%d", bits);
				SetWindowTextW(a.editRmin, b1);
				SetWindowTextW(a.editRmax, b2);
			}
			else
			{
				Int lo(&cfg.rangeMin), hi(&cfg.rangeMax);
				SetWindowTextW(a.editRmin, (L"0x" + toW(lo.GetBase16())).c_str());
				SetWindowTextW(a.editRmax, (L"0x" + toW(hi.GetBase16())).c_str());
			}
			logAppend(a, I18n::w(S_LOG_AUTORANGE) + toW(cfg.rangeMin.GetBase10()) + L", " +
				toW(cfg.rangeMax.GetBase10()) + L")", SLOG_INFO);
		}
		else
		{
			logAppend(a, I18n::w(S_LOG_NEED_RANGE).c_str(), SLOG_ERR);
			setStatus(a, I18n::w(S_ST_BADINPUT).c_str());
			return;
		}
	}
	if (cfg.hasXHint && (cfg.xHint.IsLower(&cfg.rangeMin) || cfg.xHint.IsGreaterOrEqual(&cfg.rangeMax)))
	{
		logAppend(a, I18n::w(S_LOG_X_OUTSIDE).c_str(), SLOG_ERR);
		setStatus(a, I18n::w(S_ST_BADINPUT).c_str());
		return;
	}

	// ---- parameters ----
	int Kauto = 18, dpAuto = 8, jAuto = 256;
	uint64_t miAuto = 1000000;
	computeAuto(a, Kauto, dpAuto, miAuto, jAuto);
	long long v = 0;
	cfg.K = readIntW(getText(a.editK), v, 2, 256) ? (int)v : Kauto;
	cfg.dpBits = readIntW(getText(a.editDp), v, 0, 63) ? (int)v : dpAuto;
	cfg.maxIter = readIntW(getText(a.editMaxIter), v, 100, 10000000000LL) ? (uint64_t)v : miAuto;
	cfg.jumpsPerStep = readIntW(getText(a.editJumps), v, 1, 2000000000) ? (int)v : jAuto;

	// ---- jump table: shape + selection rule + manual scalars ----
	syncTableExps(a);                    // K may have changed
	cfg.tableShape = a.tableShape;
	cfg.bucketRule = a.bucketRule;
	// The table editor is the single source of truth: always pass the scalars
	// (for shapes 0..4,6 they are powers of two, for shape 5 they are not).
	// Without this the solver rebuilt the table from exponents and, e.g. for
	// "uniform scalars" with K = 160, silently used 2^i jumps up to 2^159.
	if ((int)a.tableScalars.size() == cfg.K * 4)
		cfg.tableScalar = a.tableScalars;
	cfg.tableEdited = a.tableCustom;
	long long tame = 1, wild = 1;
	readIntW(getText(a.editTame), tame, 1, 2000000);
	readIntW(getText(a.editWild), wild, 1, 2000000);
	// herds are bounded only by memory now (no 65536 cap), 4M in total is the guard
	if (tame + wild > 4000000)
	{
		tame = std::min<long long>(tame, 3999999);
		wild = 4000000 - tame;
		logAppend(a, L"⚠ стадо больше 4 000 000 — лишние Wild отброшены (память)", SLOG_WARN);
	}
	cfg.tameCount = (int)tame;
	cfg.wildCount = (int)wild;
	cfg.tameMode = a.tameMode;
	cfg.wildMode = a.wildMode;
	cfg.rngMode = a.rngMode;
	cfg.lang = a.lang;
	// custom Wild step: take whatever is in the field right now
	if (a.wildStepManual)
		readWildStepAbs(a);
	else
		a.wildStepAbs.SetInt32(0);          // presets win, never a stale value
	cfg.wildStepDiv = a.wildStepDiv;
	cfg.wildStepAbs = a.wildStepAbs;
	cfg.tameSpanEighths = a.tameSpan;
	cfg.tameStartEighths = a.tameStart;
	cfg.dpOnGpu = a.dpGpu;
	cfg.tdrSplit = a.tdrSplit;
	cfg.dirMode = a.dirMode;
	cfg.useGpu = a.useGpu && a.deviceCount > 0;
	cfg.deviceId = a.deviceIdx;

	// fill empty parameter fields with the auto values
	if (trimW(getText(a.editK)).empty()) SetWindowTextW(a.editK, std::to_wstring(cfg.K).c_str());
	if (trimW(getText(a.editDp)).empty()) SetWindowTextW(a.editDp, std::to_wstring(cfg.dpBits).c_str());
	if (trimW(getText(a.editMaxIter)).empty()) SetWindowTextW(a.editMaxIter, std::to_wstring(cfg.maxIter).c_str());
	if (trimW(getText(a.editJumps)).empty()) SetWindowTextW(a.editJumps, std::to_wstring(cfg.jumpsPerStep).c_str());

	logClear(a);
	a.haveStats = false;
	a.tamePos.clear();
	a.wildPos.clear();
	a.xPos = -1.0f;
	a.gTame.clear();
	a.gWild.clear();
	a.hintBits = cfg.hasXHint ? cfg.xHint.GetBitLength() : -1;
	a.foundBits = -1;
	a.lastCfg = cfg;
	a.hasLastCfg = true;
	a.running = true;
	EnableWindow(a.btnStart, FALSE);
	EnableWindow(a.btnStop, TRUE);
	setStatus(a, I18n::w(S_ST_INIT).c_str());
	InvalidateRect(a.hwnd, &a.progressRect, FALSE);

	HWND hwnd = a.hwnd;
	auto logFn = [hwnd](const std::string& t, int cls)
	{
		if (!g_alive)
			return;
		LogMsg* m = new LogMsg();
		m->text = toW(t);
		m->cls = cls;
		if (!PostMessageW(hwnd, WM_APP_LOG, 0, (LPARAM)m))
			delete m;
	};
	auto statsFn = [hwnd](const SolverStats& s)
	{
		if (!g_alive)
			return;
		StatsMsg* m = new StatsMsg();
		m->st = s;
		if (!PostMessageW(hwnd, WM_APP_STATS, 0, (LPARAM)m))
			delete m;
	};
	auto doneFn = [hwnd](const SolverResult& r)
	{
		if (!g_alive)
			return;
		DoneMsg* m = new DoneMsg();
		m->res = r;
		if (!PostMessageW(hwnd, WM_APP_DONE, 0, (LPARAM)m))
			delete m;
	};

	a.solver.reset(new Solver(cfg, logFn, statsFn, doneFn));
	a.solver->setCircleSamples(a.circleSamples);   // circle density setting
	a.solver->start();
}

// ---------------------------------------------------------------------------
// Found key: append to <exe dir>\found.txt
// ---------------------------------------------------------------------------

static std::wstring exeDir()
{
	wchar_t buf[MAX_PATH * 3];
	DWORD n = GetModuleFileNameW(nullptr, buf, (DWORD)(sizeof(buf) / sizeof(buf[0])));
	if (n == 0 || n >= sizeof(buf) / sizeof(buf[0]))
		return std::wstring(L".");
	std::wstring p(buf, (size_t)n);
	size_t s = p.find_last_of(L"\\/");
	return (s == std::wstring::npos) ? std::wstring(L".") : p.substr(0, s);
}

static void saveFoundResult(App& a, const SolverResult& r)
{
	if (!r.found || !r.hasKey)
		return;

	Int key((Int*)&r.key);
	key.Abs();

	std::wstring path = exeDir() + L"\\found.txt";
	bool fresh = (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES);
	FILE* f = _wfopen(path.c_str(), L"ab");
	if (!f)
	{
		logAppend(a, L"⚠ не удалось записать результат в " + path, SLOG_WARN);
		return;
	}

	std::string out;
	if (fresh)
		out += "\xEF\xBB\xBF";       // UTF-8 BOM so Notepad shows Cyrillic

	SYSTEMTIME st;
	GetLocalTime(&st);
	char ts[64];
	snprintf(ts, sizeof(ts), "%04d-%02d-%02d %02d:%02d:%02d",
		(int)st.wYear, (int)st.wMonth, (int)st.wDay, (int)st.wHour, (int)st.wMinute, (int)st.wSecond);
	out += std::string("=== ") + ts + " ===\n";
	out += "key_dec  : " + key.GetBase10() + "\n";
	out += "key_hex  : 0x" + key.GetBase16() + "\n";
	if (r.tameIdx >= 0 && r.wildIdx >= 0)
	{
		Int tt, wt;
		TrackToOrder(r.tameTrack, tt);
		TrackToOrder(r.wildTrack, wt);
		out += "collide  : tame #" + std::to_string(r.tameIdx) +
			", wild #" + std::to_string(r.wildIdx) + "\n";
		out += "track_t  : 0x" + tt.GetBase16() + "\n";
		out += "track_w  : 0x" + wt.GetBase16() + "\n";
	}

	if (a.hasLastCfg)
	{
		SolverConfig c = a.lastCfg;   // local copy: GetBase16() is not const
		out += "range_min: 0x" + c.rangeMin.GetBase16() + "\n";
		out += "range_max: 0x" + c.rangeMax.GetBase16() + "\n";
		out += "Q_x      : 0x" + c.Qx.GetBase16() + "\n";
		out += "Q_y      : 0x" + c.Qy.GetBase16() + "\n";
		char par[256];
		snprintf(par, sizeof(par),
			"engine   : %s, DP %s, K=%d, dp=%d, J=%d, tame=%d, wild=%d, dir=%d\n",
			a.stats.gpu ? "GPU" : "CPU", c.dpOnGpu ? "GPU" : "CPU",
			c.K, c.dpBits, c.jumpsPerStep, c.tameCount, c.wildCount, c.dirMode);
		out += par;
	}
	else
	{
		out += std::string("engine   : ") + (a.stats.gpu ? "GPU" : "CPU") + "\n";
	}

	char fin[320];
	snprintf(fin, sizeof(fin),
		"iter     : %llu\njumps    : %llu\ntime_s   : %.3f\nspeed    : %.0f /s\ndpX_coll : %llu\nverify   : %s\n\n",
		(unsigned long long)r.iterations, (unsigned long long)r.jumps,
		r.elapsed, r.speed, (unsigned long long)r.dpCollisions, r.verifyOK ? "OK" : "FAIL");
	out += fin;

	size_t wr = fwrite(out.data(), 1, out.size(), f);
	fclose(f);
	if (wr == out.size())
		logAppend(a, I18n::w(S_LOG_SAVED) + path, SLOG_OK);
	else
		logAppend(a, I18n::w(S_LOG_SAVE_PARTIAL) + path, SLOG_WARN);
}

static void finishUi(App& a, const SolverResult& r)
{
	a.running = false;
	EnableWindow(a.btnStart, TRUE);
	EnableWindow(a.btnStop, FALSE);
	if (r.error)
		setStatus(a, I18n::w(S_ST_ERROR) + toW(r.errorMsg));
	else if (r.found)
	{
		Int k((Int*)&r.key);
		a.foundBits = k.GetBitLength();
		saveFoundResult(a, r);
		// absolute herd sectors in [1, N) (bar peaks)
		{
			int tb = -1, wb = -1;
			uint32_t tc = 0, wc = 0;
			for (int i = 0; i < (int)a.gTame.size(); i++)
				if (a.gTame[(size_t)i] > tc) { tc = a.gTame[(size_t)i]; tb = i; }
			for (int i = 0; i < (int)a.gWild.size(); i++)
				if (a.gWild[(size_t)i] > wc) { wc = a.gWild[(size_t)i]; wb = i; }
			wchar_t b[192];
			swprintf(b, 192, L"%s2^%d (%u), wild 2^%d (%u)",
				I18n::w(S_LOG_SECTOR).c_str(), tb, tc, wb, wc);
			logAppend(a, b, SLOG_INFO);
		}
		setStatus(a, I18n::w(S_ST_FOUND) + toW(k.GetBase10()));
		InvalidateRect(a.hwnd, nullptr, FALSE);
	}
	else if (r.stopped)
		setStatus(a, I18n::w(S_ST_SET).c_str());
	else
		setStatus(a, I18n::w(S_ST_NOTFOUND).c_str());
	InvalidateRect(a.hwnd, &a.progressRect, FALSE);

	// AUTO: MAX_ITER exhausted (not Stop, not an error) -> restart in a moment
	if (a.autoRestart && !r.found && !r.error && !r.stopped && a.hwnd)
	{
		logAppend(a, L"Auto: перезапуск после MAX_ITER…", SLOG_INFO);
		SetTimer(a.hwnd, 1, 700, nullptr);
	}
}


// ---------------------------------------------------------------------------
// Owner-draw buttons
// ---------------------------------------------------------------------------

static void drawOwnerButton(App& a, DRAWITEMSTRUCT* d)
{
	HDC dc = d->hDC;
	RECT r = d->rcItem;
	bool disabled = (d->itemState & ODS_DISABLED) != 0;
	bool pressed = (d->itemState & ODS_SELECTED) != 0;
	bool isCheck = (d->CtlID == IDC_CHK_POW2 || d->CtlID == IDC_CHK_GPU ||
		d->CtlID == IDC_CHK_AUTOX || d->CtlID == IDC_CHK_TDR);
	bool checked = (d->CtlID == IDC_CHK_POW2) ? a.pow2 :
		(d->CtlID == IDC_CHK_GPU) ? a.useGpu :
		(d->CtlID == IDC_CHK_TDR) ? a.tdrSplit :
		(d->CtlID == IDC_CHK_AUTOX) ? a.autoRangeX : false;
	COLORREF accent = btnAccent(d->CtlID);
	if (d->CtlID == IDC_BTN_RESTART)          // "Auto": green while enabled
		accent = a.autoRestart ? COL_GREEN : COL_DIM;
	// the language button of the active language is highlighted
	bool isLangBtn = (d->CtlID == IDC_BTN_LANG_EN || d->CtlID == IDC_BTN_LANG_RU);
	bool langActive = isLangBtn &&
		((d->CtlID == IDC_BTN_LANG_EN) == (a.lang == LANG_EN));

	// background
	HBRUSH bg = CreateSolidBrush(pressed ? RGB(40, 40, 40)
		: (langActive ? RGB(20, 58, 34) : (isCheck ? COL_PANEL : RGB(26, 26, 26))));
	FillRect(dc, &r, bg);
	DeleteObject(bg);

	// border
	COLORREF border = disabled ? RGB(55, 55, 55) :
		(langActive ? COL_GREEN :
			((d->CtlID == IDC_BTN_START || d->CtlID == IDC_BTN_STOP || d->CtlID == IDC_BTN_AUTO) ? accent : COL_BORDER));
	HPEN pen = CreatePen(PS_SOLID, 1, border);
	HGDIOBJ op = SelectObject(dc, pen);
	HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
	Rectangle(dc, r.left, r.top, r.right, r.bottom);
	SelectObject(dc, ob);
	SelectObject(dc, op);
	DeleteObject(pen);

	SetBkMode(dc, TRANSPARENT);
	wchar_t text[512] = {};
	GetWindowTextW(d->hwndItem, text, 512);
	SelectObject(dc, a.fontUI);

	if (isCheck)
	{
		int box = S(14);
		int bx = r.left + S(8);
		int by = r.top + ((r.bottom - r.top) - box) / 2;
		RECT br = { bx, by, bx + box, by + box };

		HBRUSH b2 = CreateSolidBrush(checked ? COL_GREEN : RGB(26, 26, 26));
		FillRect(dc, &br, b2);
		DeleteObject(b2);

		HPEN p2 = CreatePen(PS_SOLID, 1, checked ? COL_GREEN : RGB(85, 85, 85));
		HGDIOBJ o2 = SelectObject(dc, p2);
		HGDIOBJ ob2 = SelectObject(dc, GetStockObject(NULL_BRUSH));
		Rectangle(dc, br.left, br.top, br.right, br.bottom);
		SelectObject(dc, ob2);
		SelectObject(dc, o2);
		DeleteObject(p2);

		if (checked)
		{
			HPEN p3 = CreatePen(PS_SOLID, S(2), RGB(10, 10, 10));
			HGDIOBJ o3 = SelectObject(dc, p3);
			int cx = br.left + box / 2;
			int cy = br.top + box / 2;
			MoveToEx(dc, cx - S(4), cy, nullptr);
			LineTo(dc, cx - S(1), cy + S(3));
			LineTo(dc, cx + S(4), cy - S(3));
			SelectObject(dc, o3);
			DeleteObject(p3);
		}

		SetTextColor(dc, disabled ? RGB(90, 90, 90) : COL_DIM);
		RECT tr = r;
		tr.left = bx + box + S(8);
		DrawTextW(dc, text, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
	}
	else
	{
		SetTextColor(dc, disabled ? RGB(90, 90, 90) :
			(langActive ? COL_GREEN : (accent == COL_DIM ? COL_TEXT : accent)));
		DrawTextW(dc, text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
	}
}


// ---------------------------------------------------------------------------
// Window procedure
// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// Jump table editor window (mode + manual exponents)
// ---------------------------------------------------------------------------

static std::wstring pow2Hex(uint32_t e)
{
	static const wchar_t* nib = L"1248";       // 2^0=1, 2^1=2, 2^2=4, 2^3=8
	std::wstring s = L"0x";
	s.push_back(nib[e & 3]);
	for (uint32_t i = 0; i < (e >> 2); i++)
		s.push_back(L'0');
	return s;
}

static void tableEditorInfo(App& a)
{
	if (!a.tblEd.info || a.tableExps.empty())
		return;
	int K = (int)a.tableExps.size();
	if (a.tblEd.sel < 0 || a.tblEd.sel >= K)
		a.tblEd.sel = 0;
	const uint64_t* s = &a.tableScalars[(size_t)a.tblEd.sel * 4];
	std::wstring hex = scalarHex(s);
	std::wstring dec = scalarDec(s);
	uint32_t e = 0;
	bool isPow2 = scalarPow2Exp(s, e);
	wchar_t b[640];
	if (isPow2)
		swprintf(b, 640, I18n::w(S_TE_POW2).c_str(),
			a.tblEd.sel, e, e, clipStr(dec).c_str(), hex.c_str(), (double)e,
			tableShapeName(a.tableShape), bucketRuleName(a.bucketRule), K,
			a.tableCustom ? I18n::w(S_TE_EDITED).c_str() : L"");
	else
		swprintf(b, 640, I18n::w(S_TE_SCALAR).c_str(),
			a.tblEd.sel, clipStr(dec).c_str(), hex.c_str(), scalarLog2(s),
			(int)(scalarLog2(s) + 1.0),
			tableShapeName(a.tableShape), bucketRuleName(a.bucketRule), K,
			a.tableCustom ? I18n::w(S_TE_EDITED).c_str() : L"");
	SetWindowTextW(a.tblEd.info, b);
}

static void updateTableEditor(App& a)          // full refresh: list + fields
{
	if (!a.tblEd.hwnd)
		return;
	syncTableExps(a);
	SendMessageW(a.tblEd.list, LB_RESETCONTENT, 0, 0);
	wchar_t b[256];
	for (size_t i = 0; i < a.tableExps.size(); i++)
	{
		const uint64_t* s = &a.tableScalars[i * 4];
		std::wstring hex = scalarHex(s);
		std::wstring dec = scalarDec(s);
		uint32_t e = 0;
		// fixed-width columns (monospace font): idx | decimal | hex | log2
		if (scalarPow2Exp(s, e))
			swprintf(b, 512, L"#%-3d %-22ls %-19ls %8.2f", (int)i,
				clipStr(dec, 22).c_str(), clipStr(hex, 19).c_str(), (double)e);
		else
			swprintf(b, 512, L"#%-3d %-22ls %-19ls %8.2f", (int)i,
				clipStr(dec, 22).c_str(), clipStr(hex, 19).c_str(), scalarLog2(s));
		SendMessageW(a.tblEd.list, LB_ADDSTRING, 0, (LPARAM)b);
	}
	if (a.tableExps.empty())
		return;
	if (a.tblEd.sel >= (int)a.tableExps.size())
		a.tblEd.sel = 0;
	SendMessageW(a.tblEd.list, LB_SETCURSEL, (WPARAM)a.tblEd.sel, 0);
	// the edit field shows "2^e" for powers of two, else the raw scalar
	{
		const uint64_t* s = &a.tableScalars[(size_t)a.tblEd.sel * 4];
		uint32_t e = 0;
		if (scalarPow2Exp(s, e))
		{
			wchar_t f[32];
			swprintf(f, 32, L"2^%u", e);
			SetWindowTextW(a.tblEd.editExp, f);
		}
		else
			SetWindowTextW(a.tblEd.editExp, scalarHex(s).c_str());
	}
	tableEditorInfo(a);
	updateEditorValueInfo(a);
}

// Accepts "12" / "2^12" (exponent) or a decimal / 0x value (arbitrary scalar).
static bool parseTableValue(const std::wstring& s, Int& out, bool& isExp, long long& exp)
{
	std::wstring t = trimW(s);
	if (t.empty())
		return false;
	isExp = false;
	if (t.size() > 2 && t[0] == L'2' && t[1] == L'^')
	{
		std::wstring d = trimW(t.substr(2));
		wchar_t* end = nullptr;
		errno = 0;
		long long v = wcstoll(d.c_str(), &end, 10);
		if (errno != 0 || end == d.c_str() || *end != 0 || v < 0 || v > 255)
			return false;
		isExp = true;
		exp = v;
		out.SetInt32(1);
		if (v > 0)
			out.ShiftL((uint32_t)v);
		return true;
	}
	// plain number: decimal or 0x hex
	if (!readNum(t, out))
		return false;
	if (out.IsZero() || !out.IsLower(&secp::N))
		return false;
	return true;
}


// Live log2 of the value currently typed in the editor.
static void updateEditorValueInfo(App& a)
{
	if (!a.tblEd.logInfo || !a.tblEd.editExp)
		return;
	Int v;
	bool isExp = false;
	long long exp = 0;
	if (!parseTableValue(getText(a.tblEd.editExp), v, isExp, exp))
	{
		SetWindowTextW(a.tblEd.logInfo, L"log2: ?");
		return;
	}
	uint64_t limbs[4];
	memcpy(limbs, v.bits64, 32);
	wchar_t b[192];
	if (isExp)
		swprintf(b, 192, L"log2 = %.3f (2^%lld)\r\n= %ls", (double)exp, exp,
			clipStr(scalarDec(limbs), 28).c_str());
	else
		swprintf(b, 192, I18n::w(S_TE_LOG2).c_str(), scalarLog2(limbs), v.GetBitLength(),
			clipStr(scalarDec(limbs), 28).c_str());
	SetWindowTextW(a.tblEd.logInfo, b);
}

// Whole-table fill: the typed digits are repeated i+1 times per position, so
// "1" gives 1, 11, 111, 1111, … (values that would exceed 256 bits stay at the
// last one that fitted, which keeps the table valid).
static void tableFillPattern(App& a)
{
	if (!a.tblEd.pat || a.tableScalars.empty())
		return;
	std::wstring t = trimW(getText(a.tblEd.pat));
	if (t.empty())
		return;
	long long pv = 0;
	int plen = 0;
	for (wchar_t c : t)
	{
		if (c < L'0' || c > L'9' || plen >= 9)
			return;
		pv = pv * 10 + (c - L'0');
		plen++;
	}
	if (plen == 0 || pv == 0)
		return;
	Int mul((int64_t)10);
	Int up((uint64_t)10);
	for (int k = 1; k < plen; k++)
		mul.Mult(&up);
	Int v((int64_t)pv);
	const int K = (int)a.tableExps.size();
	for (int i = 0; i < K; i++)
	{
		if (i > 0 && v.GetBitLength() <= 250)
		{
			v.Mult(&mul);
			v.Add((uint64_t)pv);
		}
		memset(&a.tableScalars[(size_t)i * 4], 0, 32);
		for (int l = 0; l < 4; l++)
			a.tableScalars[(size_t)i * 4 + l] = v.bits64[l];
	}
	a.tableCustom = true;
	updateTableEditor(a);
}

// Random fill: every position gets a uniformly random value from the numeric
// interval [2^rmin, 2^rmax] (not just the two endpoint powers of two).
static void tableFillRandom(App& a)
{
	if (a.tableScalars.empty())
		return;
	long long lo = 0, hi = 0;
	if (!readIntW(getText(a.tblEd.rmin), lo, 0, 255) ||
		!readIntW(getText(a.tblEd.rmax), hi, 0, 255))
		return;
	if (lo > hi)
		std::swap(lo, hi);
	Int from, to, span;
	from.SetInt32(1);
	from.ShiftL((uint32_t)lo);                 // 2^a
	to.SetInt32(1);
	to.ShiftL((uint32_t)hi);                   // 2^b
	span.Sub(&to, &from);
	span.AddOne();                             // inclusive: 2^b - 2^a + 1
	static std::mt19937_64 rng((unsigned long long)GetTickCount64() ^
		(unsigned long long)(uintptr_t)&a);
	const int K = (int)a.tableExps.size();
	for (int i = 0; i < K; i++)
	{
		Int v;
		for (int l = 0; l < 4; l++)
			v.bits64[l] = rng();
		v.bits64[4] = 0;
		if (!span.IsOne())
			v.Mod(&span);
		v.Add(&from);                          // [2^a, 2^b]
		for (int l = 0; l < 4; l++)
			a.tableScalars[(size_t)i * 4 + l] = v.bits64[l];
		uint32_t e = 0;
		a.tableExps[(size_t)i] = scalarPow2Exp(&a.tableScalars[(size_t)i * 4], e)
			? e : 0xFFFFFFFFu;
	}
	a.tableCustom = true;
	updateTableEditor(a);
}

static LRESULT CALLBACK TableEditorProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
	App* a = g_app;
	if (!a)
		return DefWindowProcW(hwnd, msg, wp, lp);

	switch (msg)
	{
	case WM_COMMAND:
	{
		int id = LOWORD(wp);
		int code = HIWORD(wp);
		if (id == IDC_TE_EXP && code == EN_CHANGE)
		{
			updateEditorValueInfo(*a);
			return 0;
		}
		if (id == IDC_TE_LIST && code == LBN_SELCHANGE)
		{
			int sel = (int)SendMessageW(a->tblEd.list, LB_GETCURSEL, 0, 0);
			if (sel >= 0 && sel < (int)a->tableExps.size())
			{
				a->tblEd.sel = sel;
				SetWindowTextW(a->tblEd.editExp,
					std::to_wstring(a->tableExps[(size_t)sel]).c_str());
				tableEditorInfo(*a);
			}
			return 0;
		}
		if (id == IDC_TE_FILL)
		{
			tableFillPattern(*a);
			return 0;
		}
		if (id == IDC_TE_RAND)
		{
			tableFillRandom(*a);
			return 0;
		}
		if (id == IDC_TE_APPLY || id == IDC_TE_INC || id == IDC_TE_DEC)
		{
			if (!a->tblEd.editExp || a->tableExps.empty())
				return 0;
			size_t pos = (size_t)a->tblEd.sel;
			uint64_t* s = &a->tableScalars[pos * 4];
			if (id == IDC_TE_APPLY)
			{
				Int v;
				bool isExp = false;
				long long exp = 0;
				if (!parseTableValue(getText(a->tblEd.editExp), v, isExp, exp))
				{
					MessageBeep(MB_ICONWARNING);
					return 0;
				}
				memset(s, 0, 32);
				for (int l = 0; l < 4; l++)
					s[l] = v.bits64[l];
			}
			else
			{
				// +/-1: bump the exponent for powers of two, else scale the scalar
				uint32_t e = 0;
				if (scalarPow2Exp(s, e))
				{
					long long ne = (long long)e + ((id == IDC_TE_INC) ? 1 : -1);
					if (ne < 0) ne = 0;
					if (ne > 255) ne = 255;
					memset(s, 0, 32);
					s[(size_t)(ne >> 6)] = 1ULL << ((uint32_t)ne & 63);
				}
				else if (id == IDC_TE_INC)
				{
					uint64_t carry = 0;
					for (int l = 0; l < 4; l++)
					{
						uint64_t nv = (s[l] << 1) | carry;
						carry = s[l] >> 63;
						s[l] = nv;
					}
				}
				else
				{
					uint64_t carry = 0;
					for (int l = 3; l >= 0; l--)
					{
						uint64_t nv = (s[l] >> 1) | (carry << 63);
						carry = s[l] & 1;
						s[l] = nv;
					}
					if (s[0] == 0 && s[1] == 0 && s[2] == 0 && s[3] == 0)
						s[0] = 1;
				}
			}
			// keep the scalar inside (0, N)
			{
				Int v;
				memcpy(v.bits64, s, 32);
				v.bits64[4] = 0;
				if (v.IsZero() || !v.IsLower(&secp::N))
				{
					memset(s, 0, 32);
					s[0] = 1;
				}
				else
				{
					for (int l = 0; l < 4; l++)
						s[l] = v.bits64[l];
				}
			}
			a->tableCustom = true;
			updateTableEditor(*a);
			return 0;
		}
		if (id == IDC_TE_RESET)
		{
			resetTableExps(*a);
			a->tblEd.sel = 0;
			updateTableEditor(*a);
			return 0;
		}
		if (id == IDC_TE_CLOSE)
		{
			DestroyWindow(hwnd);
			return 0;
		}
		return 0;
	}

	case WM_CLOSE:
		DestroyWindow(hwnd);
		return 0;

	case WM_DESTROY:
		a->tblEd.hwnd = nullptr;
		a->tblEd.list = nullptr;
		a->tblEd.editExp = nullptr;
		a->tblEd.info = nullptr;
		a->tblEd.logInfo = nullptr;
		return 0;

	default:
		break;
	}
	return DefWindowProcW(hwnd, msg, wp, lp);
}


static void openTableEditor(App& a)
{
	if (a.tblEd.hwnd)
	{
		SetForegroundWindow(a.tblEd.hwnd);
		updateTableEditor(a);
		return;
	}

	HINSTANCE hi = GetModuleHandleW(nullptr);
	static bool clsDone = false;
	if (!clsDone)
	{
		WNDCLASSEXW wc = { sizeof(wc) };
		wc.lpfnWndProc = TableEditorProc;
		wc.hInstance = hi;
		wc.hCursor = LoadCursorW(nullptr, (LPCWSTR)IDC_ARROW);
		wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
		wc.lpszClassName = L"KangarooTableEditor";
		if (!RegisterClassExW(&wc))
			return;
		clsDone = true;
	}

	RECT pr = { 0, 0, 0, 0 };
	if (a.hwnd)
		GetWindowRect(a.hwnd, &pr);
	int w = S(780), h = S(664);
	HWND hw = CreateWindowExW(WS_EX_TOOLWINDOW, L"KangarooTableEditor",
		I18n::w(S_WND_TBLED).c_str(),
		WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
		pr.left + S(90), pr.top + S(90), w, h, a.hwnd, nullptr, hi, nullptr);
	if (!hw)
		return;
	a.tblEd.hwnd = hw;

	int cw = w - S(34);
	{
		wchar_t hdr[256];
		swprintf(hdr, 256, L"%-5ls%-22ls %-19ls %8ls",
			L"#", I18n::lang() == LANG_RU ? L"значение (dec)" : L"value (dec)",
			L"hex", L"log2");
		HWND hh = CreateWindowExW(0, L"STATIC", hdr, WS_CHILD | WS_VISIBLE,
			S(14), S(10), cw, S(18), hw, nullptr, hi, nullptr);
		SendMessageW(hh, WM_SETFONT, (WPARAM)a.fontMono, TRUE);
	}
	a.tblEd.list = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"",
		WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
		S(12), S(30), cw, S(380), hw, (HMENU)(INT_PTR)IDC_TE_LIST, hi, nullptr);
	a.tblEd.info = CreateWindowExW(0, L"STATIC", L"",
		WS_CHILD | WS_VISIBLE, S(12), S(416), cw, S(46), hw,
		(HMENU)(INT_PTR)IDC_TE_INFO, hi, nullptr);

	CreateWindowExW(0, L"STATIC", I18n::w(S_LBL_VALUE).c_str(), WS_CHILD | WS_VISIBLE,
		S(12), S(472), S(80), S(22), hw, nullptr, hi, nullptr);
	a.tblEd.editExp = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"0",
		WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
		S(96), S(470), S(150), S(24), hw, (HMENU)(INT_PTR)IDC_TE_EXP, hi, nullptr);
	CreateWindowExW(0, L"BUTTON", I18n::w(S_BTN_APPLY).c_str(),
		WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
		S(254), S(468), S(96), S(28), hw, (HMENU)(INT_PTR)IDC_TE_APPLY, hi, nullptr);
	CreateWindowExW(0, L"BUTTON", L"+1", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
		S(356), S(468), S(50), S(28), hw, (HMENU)(INT_PTR)IDC_TE_INC, hi, nullptr);
	CreateWindowExW(0, L"BUTTON", L"-1", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
		S(412), S(468), S(50), S(28), hw, (HMENU)(INT_PTR)IDC_TE_DEC, hi, nullptr);
	a.tblEd.logInfo = CreateWindowExW(0, L"STATIC", L"log2: ?",
		WS_CHILD | WS_VISIBLE, S(470), S(466), S(160), S(40), hw, nullptr, hi, nullptr);

	// whole-table fills: pattern (1 -> 1, 11, 111…) and random exponents 2^a..2^b
	CreateWindowExW(0, L"STATIC", I18n::lang() == LANG_RU ? L"Заполнить:" : L"Fill:",
		WS_CHILD | WS_VISIBLE, S(12), S(512), S(70), S(20), hw, nullptr, hi, nullptr);
	a.tblEd.pat = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"1",
		WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
		S(84), S(508), S(86), S(26), hw, (HMENU)(INT_PTR)IDC_TE_PAT, hi, nullptr);
	CreateWindowExW(0, L"BUTTON", L"Auto", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
		S(176), S(508), S(66), S(26), hw, (HMENU)(INT_PTR)IDC_TE_FILL, hi, nullptr);
	CreateWindowExW(0, L"STATIC", L"2^", WS_CHILD | WS_VISIBLE,
		S(258), S(512), S(20), S(20), hw, nullptr, hi, nullptr);
	a.tblEd.rmin = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"34",
		WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
		S(280), S(508), S(52), S(26), hw, (HMENU)(INT_PTR)IDC_TE_RMIN, hi, nullptr);
	CreateWindowExW(0, L"STATIC", L"-", WS_CHILD | WS_VISIBLE,
		S(336), S(512), S(12), S(20), hw, nullptr, hi, nullptr);
	a.tblEd.rmax = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"35",
		WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
		S(352), S(508), S(52), S(26), hw, (HMENU)(INT_PTR)IDC_TE_RMAX, hi, nullptr);
	CreateWindowExW(0, L"BUTTON", I18n::lang() == LANG_RU ? L"Случайно" : L"Random",
		WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
		S(414), S(508), S(96), S(26), hw, (HMENU)(INT_PTR)IDC_TE_RAND, hi, nullptr);

	CreateWindowExW(0, L"STATIC",
		I18n::lang() == LANG_RU
			? L"Можно задать что угодно: степень (12 или 2^12), десятичное число или 0x… — "
			  L"прыжок не обязан быть степенью двойки. +1/-1 меняют степень (или ×2 для scalars). "
			  L"«Auto» заполняет таблицу шаблоном (1 → 1, 11, 111…), «Случайно» — случайные 2^a…2^b."
			: L"Anything goes here: an exponent (12 or 2^12), a decimal value or 0x… — a jump "
			  L"does not have to be a power of two. +1/-1 change the exponent (×2 for scalars). "
			  L"'Auto' fills the table with the pattern (1 → 1, 11, 111…), 'Random' — random 2^a…2^b.",
		WS_CHILD | WS_VISIBLE, S(12), S(542), cw, S(34), hw, nullptr, hi, nullptr);

	CreateWindowExW(0, L"BUTTON", I18n::w(S_BTN_RESET).c_str(),
		WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
		S(12), S(582), S(160), S(28), hw, (HMENU)(INT_PTR)IDC_TE_RESET, hi, nullptr);
	CreateWindowExW(0, L"BUTTON", I18n::w(S_BTN_CLOSE).c_str(),
		WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
		S(180), S(582), S(110), S(28), hw, (HMENU)(INT_PTR)IDC_TE_CLOSE, hi, nullptr);

	SendMessageW(a.tblEd.list, WM_SETFONT, (WPARAM)a.fontMono, TRUE);
	SendMessageW(a.tblEd.editExp, WM_SETFONT, (WPARAM)a.fontMono, TRUE);
	SendMessageW(a.tblEd.pat, WM_SETFONT, (WPARAM)a.fontMono, TRUE);
	SendMessageW(a.tblEd.rmin, WM_SETFONT, (WPARAM)a.fontMono, TRUE);
	SendMessageW(a.tblEd.rmax, WM_SETFONT, (WPARAM)a.fontMono, TRUE);
	SendMessageW(a.tblEd.info, WM_SETFONT, (WPARAM)a.fontUI, TRUE);
	SendMessageW(a.tblEd.logInfo, WM_SETFONT, (WPARAM)a.fontMono, TRUE);

	a.tblEd.sel = 0;
	updateTableEditor(a);
}


// ---------------------------------------------------------------------------
// Legend / help window
// ---------------------------------------------------------------------------

static const wchar_t* const kLegendLines[] =
{
	L"ЛЕГЕНДА / СПРАВКА",
	L"",
	L"1. РЕЖИМ ВВОДА (выпадающий список)",
	L"   • приватный x — вы знаете приватный ключ: из него строится Q = x·G,",
	L"     и он же служит подсказкой при проверке найденного результата;",
	L"   • compressed Q — только публичный ключ (02/03 + 64 hex);",
	L"   • Q.X, Q.Y — публичный ключ явно; Q.Y можно оставить пустым (возьмётся чётный).",
	L"",
	L"2. ДАННЫЕ",
	L"   • x / Q — цель поиска;",
	L"   • «Диапазон из x» — пока включено и min/max не правились руками, при каждом",
	L"     изменении x диапазон пересчитывается как [2^(b-1), 2^b), b — длина бита x.",
	L"",
	L"3. ДИАПАЗОН ПОИСКА",
	L"   • «Степени 2» — min/max вводятся как показатели степени (11 и 12 → [2^11, 2^12));",
	L"     снятая галочка — обычные числа (dec или 0x…), max не включается;",
	L"   • диапазон должен содержать ключ; от его ширины W зависят K, dpBit и шаг.",
	L"",
	L"4. ПАРАМЕТРЫ",
	L"   • K — число позиций таблицы прыжков; при форме 2^i средний прыжок = 2^K/K.",
	L"     Больше K → крупнее прыжки и короче путь. Пустое поле = авто-значение;",
	L"   • dpBit — фильтр выделенных точек (DP): точка уходит на CPU, если младшие",
	L"     dpBit бит x равны нулю. Больше dpBit → меньше нагрузки на CPU, но длиннее",
	L"     «хвост» после встречи (≈2^dpBit прыжков). Пустое = авто log2(2√W/N);",
	L"   • MAX_ITER — предел итераций (1 итерация = 1 прыжок каждого кенгуру), пусто = авто;",
	L"   • Tame — сколько «ручных» кенгуру (стартуют внутри диапазона, до 2 000 000);",
	L"   • Шаг Tame (окно) — на какой части диапазона расставлять Tame: «текущее» =",
	L"     весь [min,max), либо 7/8 … 1/8 диапазона (окно сужается, стадо плотнее);",
	L"   • Старт Tame — где начинается это окно: 0 = от min, 1/8 … 7/8 диапазона.",
	L"     Если окно не помещается (старт + ширина > max), оно сдвигается влево,",
	L"     чтобы не выйти за max. Оба списка действуют и для «равномерно», и для",
	L"     «случайно» (случайные старты берутся внутри окна);",
	L"   • Wild — сколько «диких» кенгуру (стартуют от Q со смещением, до 2 000 000);",
	L"   • прыж/шаг (J) — сколько прыжков каждый кенгуру делает за один шаг поиска.",
	L"     Значение используется ровно как задано (движок его больше не уменьшает).",
	L"     Авто: 131072/N;",
	L"   • «дробить J» (галочка рядом с Use GPU) — делить большой шаг на несколько",
	L"     запусков ядра, чтобы не словить таймаут драйвера (TDR). Снимите галочку —",
	L"     весь шаг уйдёт одним запуском (меньше накладных расходов, но при огромном",
	L"     N·J драйвер может убить ядро; в лог тогда пишется предупреждение с оценкой",
	L"     времени). На CPU-DP буфер точек всегда ограничен 128 МБ на вызов — точки",
	L"     обрабатываются порциями, на результат это не влияет;",
	L"   • Tame/Wild (списки) — как расставляются старты Tame и смещения Wild:",
	L"     «равномерно» / «симметрично» (детерминированно, как в web-версии) или",
	L"     «случайно». Симметричный Wild — смещения от Q: 0, +d, −d, +2d, −2d…",
	L"     c d = W/ceil(Wild/2), т.е. половина стада ниже Q (а значит и ниже x),",
	L"     половина выше; шаг не зависит от того, где x лежит внутри диапазона;",
	L"   • ГСЧ (выпадающий список) — источник случайности для «случайных» стартов и",
	L"     смещений: «авто» = RDRAND, если процессор его умеет, иначе ОС; «RDRAND» —",
	L"     аппаратный генератор; «ОС» — BCryptGenRandom; «MT» — Mersenne Twister,",
	L"     засеянный тем же аппаратным/системным источником. Каждый запуск берёт новый",
	L"     seed, поэтому старты и смещения двух запусков не совпадают (seed и первые",
	L"     значения печатаются в лог). Случайная таблица прыжков, наоборот, строится с",
	L"     фиксированным seed — её вид одинаков между запусками;",
	L"   • Шаг симм. Wild — ширина симметричной раскладки Wild: «текущее» =",
	L"     W/ceil(Wild/2) (как в web-версии), либо фиксированный шаг d = W/N из списка",
	L"     (N = W/4194304 … W/256: чем больше N, тем плотнее стадо вокруг Q, до краёв",
	L"     диапазона доходит меньше). Последний пункт списка — «свой шаг (ниже)»:",
	L"     в поле «Свой шаг Wild (абс.):» под списком вводится сам шаг d в абсолютных",
	L"     единицах (десятичное или 0x…, до 256 бит). Пример: x = 100, d = 2 → старты",
	L"     Wild встанут в 100, 98, 102, 96, 104…, т.е. смещения 0, ±d, ±2d…; поле",
	L"     принимает и очень большие числа. Работает только в режиме",
	L"     «Wild: симметрично» — в «случайно» смещения и так случайные;",
	L"   • Направление — R (вверх: трек прибавляется) или L (вниз: на полосе [1,N)",
	L"     такие стада уходят в правый край, к N);",
	L"   • DP на GPU / DP на CPU — где фильтровать DP: на карте (на CPU идут только",
	L"     DP-хиты) или на CPU (шлются все точки, полезно для отладки);",
	L"   • GPU #i — на какой карте считать;",
};

static const wchar_t* const kLegendLines2[] =
{
	L"   • Таблица (список) — форма таблицы: 2^i, геом. 2^(base+i), перестановка,",
	L"     инверсия, случайные 2^e, равномерные скаляры (ограниченные, НЕ степени 2),",
	L"     2^i с потолком (крупные прыжки срезаны);",
	L"   • Выбор (список) — как из x получается номер позиции: x mod K, clz (ведущие",
	L"     нули x[0], 64 бита → до 65 позиций), hash64(x), чередование половин,",
	L"     биты 32..63, свёртка, popcount, золотое умножение. Все правила — функции",
	L"     только x, поэтому пути кенгуру склеиваются после встречи;",
	L"   • Новые правила по словам x (32-битные слова w = 0…7): clz x[w] — ведущие нули",
	L"     одного слова (0…32 → до 33 позиций); clz x[w][w+1] — два соседних слова,",
	L"     64 бита (0…64 → до 65 позиций); x[w] mod K — слово по модулю K.",
	L"     Номер позиции по-прежнему функция только x, поэтому пути склеиваются;",
	L"   • Направление (список) — куда идёт следующий прыжок: R (всегда вверх),",
	L"     L (всегда вниз, с переходом через 0 к N), «y чётный ↑ / нечётный ↓» —",
	L"     сторона прыжка берётся из чётности Y-координаты текущей точки (чётная —",
	L"     вверх, нечётная — вниз), и «y чётный ↓ / нечётный ↑» — наоборот. При",
	L"     чётностных режимах стадо ходит в две стороны (случайное блуждание), но",
	L"     пути всё равно склеиваются: сторона — функция только точки. Чтобы кенгуру",
	L"     не возвращался в предыдущую точку (P → P+J → P, 2-цикл), шаг вниз берётся",
	L"     как -(J+G): та же величина плюс единица, средний прыжок не меняется.",
	L"     Внимание: это возвратное (случайное) блуждание, а не классический ход в",
	L"     одну сторону: орбиты короткие (~√(W/прыжок)), поэтому встреча стада может",
	L"     затянуться или не случиться вовсе. Для чётностных режимов лучше выбирать",
	L"     «Выбор = hash64(x)» (хорошее перемешивание) и большие диапазоны; для",
	L"     реального поиска надёжнее R/L;",
	L"   • Выход из цикла (как loop-handling в RCKangaroo): если новый x кенгуру",
	L"     совпал с одним из последних четырёх посещённых x, к тому же месту",
	L"     добавляется один большой прыжок W/1024 — кенгуру выходит из короткого",
	L"     цикла; прыжок учитывается в треке (при DP на GPU — в ядре, при CPU —",
	L"     в движке);",
	L"   • Редактор таблицы… — правка любой позиции: степень (12 или 2^12), десятичное",
	L"     число или 0x… (прыжок не обязан быть степенью двойки). В таблице видно",
	L"     значение (dec), hex и log2; ниже — подсказка по выбранной позиции.",
	L"",
	L"5. УПРАВЛЕНИЕ",
	L"   • Auto-параметры — заполнить K/dpBit/MAX_ITER/J по текущему диапазону и стаду;",
	L"   • Старт / Стоп — запуск и мягкая остановка;",
	L"   • Очистить лог — очистить окно лога;  • Копировать лог (кнопка над логом) —",
	L"     весь лог в буфер обмена (удобно вставить в отчёт/письмо);  • Легенда — этот текст;",
	L"   • статус и полоса прогресса — состояние и доля ожидаемой работы.",
	L"",
	L"ВИЗУАЛИЗАЦИЯ",
	L"   • Круг скаляров — положение внутри [min,max): голубые — Tame, жёлтые — Wild,",
	L"     зелёная точка — x (если известен). Точки вне [min,max) прижимаются к краю",
	L"     (метка min/max на 12 часах), как в web-версии: кенгуру, ушедшие за границу",
	L"     по ходу прыжков, видны на шве, а полное положение — на нижней полосе [1,N);",
	L"     под кругом печатается счётчик «вне [min,max): tame/wild». В нижней полосе",
	L"     панели — два списка: «Точек:» (сколько кенгуру сэмплировать на каждое стадо:",
	L"     авто = 2000, либо 500…32000) и «Точка:» (размер точки 1…4 px). Оба",
	L"     применяются сразу, даже во время поиска: круг рисует все полученные точки без",
	L"     повторного прореживания, поэтому при одном и том же «Точек» картинка всегда",
	L"     одинаково плотная независимо от размера стада. Сэмплирование берёт и левое, и",
	L"     правое крыло (шаг нечётный), поэтому симметрия Wild сохраняется;",
	L"   • Полоса [1, N) внизу — всё стадо по всему порядку группы: сектор = длина бита",
	L"     позиции, затенение — диапазон поиска, фиолетовая метка — x, зелёная — ключ.",
	L"     Узкий диапазон (например [2^29, 2^30)) занимает всего 1–2 сектора, поэтому",
	L"     столбик один — это нормально: полоса показывает положение в группе, а не",
	L"     внутри диапазона. Кто ушёл ниже 0 по модулю N, попадает к правому краю (≈N);",
	L"   • found.txt — найденный ключ дописывается рядом с exe (dec, hex, диапазон,",
	L"     параметры, время, скорость, проверка GetPub).",
	L"",
	L"КАК ЭТО РАБОТАЕТ (коротко)",
	L"   Все кенгуру прыгают по общей таблице, прыжок выбирается по x детерминированно,",
	L"   поэтому встретившись в одной точке они дальше идут одинаково. При совпадении",
	L"   DP-точки считается кандидат ключа = ±(трек1 − трек2) − смещение и проверяется",
	L"   через GetPub(candidate) == Q. Работа ~2·√W при верных K и dpBit.",
};

static const wchar_t* const kLegendLines3[] =
{
	L"ПОДРОБНО: ФОРМЫ ТАБЛИЦЫ (что именно прыгает)",
	L"   Таблица — это K позиций; позиция b даёт прыжок 2^exp[b]·G и добавляет 2^exp[b]",
	L"   к треку кенгуру. Форма задаёт, какие exp лежат в позициях.",
	L"   • 2^i — позиция i = прыжок 2^i (1, 2, 4, …, 2^(K-1)). Классика web-версии,",
	L"     средний прыжок 2^K/K. Универсальный выбор, с него стоит начинать;",
	L"   • геом. 2^(base+i) — тот же набор, но все степени сдвинуты на base так, чтобы",
	L"     средний прыжок остался 2^K/K. В сочетании с правилом clz даёт геометрический",
	L"     закон: много мелких прыжков и редкие крупные → плотное покрытие диапазона;",
	L"   • перестановка 2^i — набор 0…K-1 разложен по позициям в случайном порядке",
	L"     (фиксированный seed). Убирает связь «номер позиции ↔ размер прыжка»: полезно,",
	L"     если правило выбора даёт по позициям не совсем равномерное распределение;",
	L"   • инверсия 2^i — тот же набор в обратном порядке: позиция 0 — самый крупный",
	L"     прыжок. Тоже разрывает связь номера и размера, но детерминированно;",
	L"   • случайные 2^e — показатели степеней случайны в 0…K-1 (фикс. seed, с повторами).",
	L"     «Случайная таблица» в духе RCKangaroo, но всё ещё степени двойки (трек = сумма",
	L"     бит, обновление дешёвое);",
	L"   • равномерные скаляры — прыжок = случайное число (НЕ степень двойки) из",
	L"     [μ/2, 3μ/2), где μ = 2^K/K. Прыжки ограничены сверху (нет гигантских), трек",
	L"     обновляется полным 256-битным прибавлением. Хорошо для больших диапазонов;",
	L"   • 2^i с потолком — показатели обрезаны: exp = min(i, K-4), т.е. самые крупные",
	L"     прыжки заменены на 2^(K-4). Меньше «вылетов» стада за пределы диапазона,",
	L"     но путь длиннее (средний прыжок меньше).",
	L"",
	L"ПОДРОБНО: ПРАВИЛА ВЫБОРА ПОЗИЦИИ (как из x получается номер)",
	L"   Все правила — функции только x (и номера прыжка j), поэтому после встречи два",
	L"   кенгуру в одной точке выбирают одно и то же и «склеиваются».",
	L"   • x mod K — номер = младшие 32 бита x по модулю K. Самый быстрый, эталон;",
	L"   • clz — номер = число ведущих нулей x[0] по всем 64 битам (0…64, больше",
	L"     K-1 → K-1), поэтому таблица до 65 позиций используется целиком, а при",
	L"     K > 65 позиции 66…K недостижимы (в лог пишется предупреждение).",
	L"     Номера распределены геометрически (P(i) ≈ 2^-i): низкие позиции выпадают",
	L"     часто, высокие — редко. С формой «геом.» это даёт классический закон",
	L"     «мелкие прыжки часто, крупные редко»;",
	L"   • hash64(x) — перемешивание: h = x0 ^ (x0>>29) ^ x1·φ64, затем xorshift-финализатор,",
	L"     номер = h mod K. Убирает структуры в x (когда у многих кенгуру похожие младшие",
	L"     биты), цена — несколько инструкций;",
	L"   • чередование — чётные прыжки берут номер из первой половины таблицы, нечётные —",
	L"     из второй: номер = (x mod K/2) + (j&1)·K/2. Это «две таблицы по времени»:",
	L"     половина прыжков мелкие, половина крупные. Кенгуру идут синхронно, поэтому",
	L"     склейка сохраняется;",
	L"   • биты 32..63 — номер = (x >> 32) mod K. Важно: DP-фильтр смотрит на младшие",
	L"     биты (x & dpMask == 0), поэтому у DP-точек они нулевые и выбор по ним смещён.",
	L"     Это правило берёт биты выше 32 и с фильтром не пересекается;",
	L"   • свёртка — номер = (x0 ^ x1 ^ x2 ^ x3) mod K: одна XOR на лимб, учитывает все",
	L"     256 бит; ровнее, чем «младшие 32 бита», и почти бесплатно;",
	L"   • popcount — номер = (число единичных бит всех лимбов) mod K. Тоже смотрит на все",
	L"     биты, очень дёшево; распределение слегка биномиальное (не идеально ровное),",
	L"     что компенсируется формой «перестановка» или «случайные 2^e»;",
	L"   • золотое умножение (Fibonacci hashing) — номер = ((x0 · 0x9E3779B97F4A7C15) >> 32)",
	L"     mod K. Константа 0x9E3779B97F4A7C15 — это дробная часть золотого сечения φ,",
	L"     умноженная на 2^64; умножение на неё «размазывает» изменение любого бита по",
	L"     всему 64-битному слову (тот же приём в std::hash и HashMap), поэтому номер",
	L"     получается равномерным даже если x меняется в одном-двух битах. Стоит одно",
	L"     умножение и сдвиг — дешёвая замена полноценному хэшу.",
	L"",
	L"ЧТО ВЫБРАТЬ НА ПРАКТИКЕ",
	L"   • начать с формы 2^i и правила x mod K (это классика, авто-параметры под неё);",
	L"   • если стадо большое (≥16k) и хочется меньше «вылетов» — форма «2^i с потолком»",
	L"     или «равномерные скаляры»;",
	L"   • если непонятно, равномерно ли ложатся номера, — правило hash64(x) или золотое",
	L"     умножение + форма «перестановка»;",
	L"   • K и dpBit подбираются автоматически (кнопка Auto-параметры) под диапазон и стадо.",
	L"",
};


// Compact English help (the Russian arrays above carry the extended version).
static const wchar_t* const kLegendEn[] =
{
	L"LEGEND / HELP  (English)",
	L"",
	L"1. INPUT MODE",
	L"   private x  - the scalar is known; Q = x*G is computed from it;",
	L"   compressed Q - public key 02/03 + 64 hex digits, Y parity comes from the prefix;",
	L"   Q.X, Q.Y   - public key as two coordinates (Y may be empty = even Y).",
	L"2. DATA",
	L"   x (private key) or Q (public key). The range is derived from x when",
	L"   'Range from x' is on: [2^(b-1), 2^b) for a b-bit x; edit min/max to override.",
	L"3. SEARCH RANGE",
	L"   'Powers of 2' takes exponents (11 and 12 -> [2^11, 2^12)), otherwise dec or 0x",
	L"   bounds are used; max is exclusive. The range must contain x.",
	L"4. PARAMETERS",
	L"   * K - jump table size: average jump ~ 2^K/K; empty = auto;",
	L"   * dpBit - DP filter: a point goes to the CPU when the low dpBit bits of x are 0;",
	L"     empty = auto log2(2*sqrt(W)/N);",
	L"   * MAX_ITER - iteration limit (1 iteration = one jump for every kangaroo);",
	L"   * Tame - number of 'tame' kangaroos (up to 2,000,000; memory is the only limit);",
	L"   * Tame step (window) / Tame start - the herd starts inside a window of",
	L"     k/8 of the range, starting at s/8 of the range (slid left if it overflows);",
	L"   * Wild - number of 'wild' kangaroos (start at Q + offset*G, up to 2,000,000);",
	L"   * Sym. Wild step - the symmetric offset step d = W/N: 'current' = W/ceil(Wild/2),",
	L"     or a preset (W/4194304 ... W/256, denser near Q for bigger N); the last item",
	L"     'custom step (below)' uses the field under the list, where d is typed as an",
	L"     absolute value (decimal or 0x..., up to 256 bits): x = 100 with d = 2 starts",
	L"     the Wild herd at 100, 98, 102, 96, 104..., i.e. offsets 0, +/-d, +/-2d...;",
	L"   * jumps/step - jumps per kangaroo per search step (auto = 131072/N). The value",
	L"     is used exactly as entered; the engine never reduces it;",
	L"   * 'split J' (checkbox next to 'Use GPU') - split a huge step into several",
	L"     kernel launches so the driver watchdog (TDR) does not kill the kernel;",
	L"     uncheck it to run the whole step in one launch (less overhead, but a huge",
	L"     N*J may trip TDR - the log then shows a warning with the estimated time).",
	L"     The CPU-DP path always keeps a 128 MB buffer per call (points are processed",
	L"     in portions, results are unaffected);",
	L"   * Tame/Wild lists - evenly / symmetric (deterministic) or random starts;",
	L"   * RNG - random source: auto (RDRAND when the CPU has it, else BCrypt),",
	L"     RDRAND, OS (BCrypt) or Mersenne Twister; every run takes a fresh seed;",
	L"   * Direction - R (up: track is added), L (down: the herd wraps to N),",
	L"     'y even up / odd down' or 'y even down / odd up' (the side of every jump",
	L"     comes from the parity of the Y coordinate of the current point). In the",
	L"     parity modes the herd walks in both directions (a random walk), but the",
	L"     walks still merge: the side is a function of the point only. To keep a",
	L"     kangaroo from jumping straight back (P -> P+J -> P, a 2-cycle) a down step",
	L"     uses -(J+G): the same jump plus one, so the mean jump is unchanged.",
	L"     Note: this is a return (random) walk, not the classic one-way march: the",
	L"     orbits are short (~sqrt(W/jump)), so the herds may take long to meet or",
	L"     may never meet. For the parity modes prefer 'Rule = hash64(x)' (well mixed)",
	L"     and large ranges; R/L remain the reliable choice for a real search;",
	L"   * Loop handling (as in RCKangaroo): if the new x repeats one of the last",
	L"     four points, one big W/1024 jump is appended, so the kangaroo leaves the",
	L"     short cycle; the track counts that jump (in the kernel with DP on GPU,",
	L"     in the CPU engine otherwise);",
	L"   * DP on GPU / DP on CPU - where the DP filter runs;",
	L"   * Table - jump table shape (2^i, geometric, permutation, inversion,",
	L"     random 2^e, uniform scalars, 2^i with a cap);",
	L"   * Rule - how the table position is chosen from x (x mod K, clz, hash64(x),",
	L"     alternating halves, bits 32..63, limb fold, popcount, golden multiply).",
	L"     Per-word rules (32-bit words w = 0..7): clz x[w] (0..32 -> up to 33",
	L"     positions), clz x[w][w+1] (two neighbouring words, 64 bits -> up to 65)",
	L"     and x[w] mod K. The position stays a function of x only.",
	L"5. CONTROL",
	L"   Auto-parameters fills K/dpBit/MAX_ITER/jumps for the current range and herd;",
	L"   Start / Stop run the search, Clear log wipes the log, Copy log (the button",
	L"   above the log) puts the whole log on the clipboard, Legend shows this text.",
	L"",
	L"VISUALIZATION",
	L"   * Scalar circle - positions inside [min,max): cyan = Tame, yellow = Wild,",
	L"     green = x; points outside the range are pinned to the min/max seam",
	L"     (drawn slightly aside), the counter under the circle shows how many;",
	L"     the strip at the bottom of the panel has 'Points:' (how many kangaroos are",
	L"     sampled per herd: auto = 2000, or 500...32000) and 'Dot:' (dot size 1-4 px).",
	L"     Both apply immediately, even during a search: the circle draws every point it",
	L"     gets, without a second thinning pass, so the density no longer depends on the",
	L"     herd size. Sampling uses an odd stride, so both +/- wings stay visible;",
	L"   * Bottom strip [1, N) - the whole group order in 2^k sectors: sector = bit",
	L"     length of the position, so a narrow range occupies just 1-2 sectors;",
	L"     shading = search range, violet mark = x, green = the found key;",
	L"   * found.txt - the found key is appended next to the exe (dec, hex, range,",
	L"     parameters, time, speed, GetPub check).",
	L"",
	L"HOW IT WORKS (short)",
	L"   All kangaroos jump over one shared table, the jump is chosen from x",
	L"   deterministically, so meeting kangaroos keep walking together. On a DP",
	L"   collision the key candidate is checked with GetPub(candidate) == Q.",
	L"   Expected work ~2*sqrt(W) with sane K and dpBit.",
	L"",
	L"The extended Russian help (detailed notes on tables, rules and tuning) is",
	L"shown when the interface language is RU."
};

static std::wstring legendText()
{
	std::wstring s;
	if (I18n::lang() != LANG_RU)
	{
		for (const wchar_t* l : kLegendEn)
		{
			s += l;
			s += L"\r\n";
		}
		return s;
	}
	for (const wchar_t* l : kLegendLines)
	{
		s += l;
		s += L"\r\n";
	}
	for (const wchar_t* l : kLegendLines2)
	{
		s += l;
		s += L"\r\n";
	}
	for (const wchar_t* l : kLegendLines3)
	{
		s += l;
		s += L"\r\n";
	}
	return s;
}


static LRESULT CALLBACK LegendProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
	App* a = g_app;
	switch (msg)
	{
	case WM_COMMAND:
		if (LOWORD(wp) == IDC_TE_CLOSE)
		{
			DestroyWindow(hwnd);
			return 0;
		}
		return 0;
	case WM_CLOSE:
		DestroyWindow(hwnd);
		return 0;
	case WM_DESTROY:
		if (a)
			a->legendWnd = nullptr;
		return 0;
	default:
		break;
	}
	return DefWindowProcW(hwnd, msg, wp, lp);
}

static void openLegend(App& a)
{
	if (a.legendWnd)
	{
		SetForegroundWindow(a.legendWnd);
		return;
	}

	HINSTANCE hi = GetModuleHandleW(nullptr);
	static bool clsDone = false;
	if (!clsDone)
	{
		WNDCLASSEXW wc = { sizeof(wc) };
		wc.lpfnWndProc = LegendProc;
		wc.hInstance = hi;
		wc.hCursor = LoadCursorW(nullptr, (LPCWSTR)IDC_ARROW);
		wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
		wc.lpszClassName = L"KangarooLegend";
		if (!RegisterClassExW(&wc))
			return;
		clsDone = true;
	}

	RECT pr = { 0, 0, 0, 0 };
	if (a.hwnd)
		GetWindowRect(a.hwnd, &pr);
	int w = S(860), h = S(700);
	HWND hw = CreateWindowExW(WS_EX_TOOLWINDOW, L"KangarooLegend",
		I18n::w(S_WND_LEGEND).c_str(),
		WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
		pr.left + S(60), pr.top + S(30), w, h, a.hwnd, nullptr, hi, nullptr);
	if (!hw)
		return;
	a.legendWnd = hw;

	HWND ed = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
		WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
		S(12), S(12), w - S(34), h - S(108), hw, (HMENU)(INT_PTR)IDC_TE_EXP, hi, nullptr);
	if (ed)
	{
		SendMessageW(ed, WM_SETFONT, (WPARAM)a.fontUI, TRUE);
		std::wstring t = legendText();
		SetWindowTextW(ed, t.c_str());
	}
	HWND bc = CreateWindowExW(0, L"BUTTON", I18n::w(S_BTN_CLOSE).c_str(),
		WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
		S(12), h - S(86), S(120), S(28), hw, (HMENU)(INT_PTR)IDC_TE_CLOSE, hi, nullptr);
	if (bc)
		SendMessageW(bc, WM_SETFONT, (WPARAM)a.fontUI, TRUE);
}

// ---------------------------------------------------------------------------
// About / donations window
// ---------------------------------------------------------------------------

#define KANGAROO_APP_VERSION L"1.2"
#define KANGAROO_APP_BITS L"  (x64, 64-bit)"
#define KANGAROO_DONATE_BTC  L"1Eifq7WGfTjLUF6jbdoK9BMqYJ69nEfo7m"

static void copyToClipboard(HWND owner, const wchar_t* text)
{
	if (!text || !*text)
		return;
	if (!OpenClipboard(owner))
		return;
	EmptyClipboard();
	size_t bytes = (wcslen(text) + 1) * sizeof(wchar_t);
	HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes);
	if (h)
	{
		void* dst = GlobalLock(h);
		if (dst)
		{
			memcpy(dst, text, bytes);
			GlobalUnlock(h);
			SetClipboardData(CF_UNICODETEXT, h);
			h = nullptr;                 // the clipboard owns it now
		}
	}
	if (h)
		GlobalFree(h);
	CloseClipboard();
}

static LRESULT CALLBACK AboutProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
	App* a = g_app;
	switch (msg)
	{
	case WM_COMMAND:
		switch (LOWORD(wp))
		{
		case IDC_ABOUT_CLOSE:
			DestroyWindow(hwnd);
			return 0;
		case IDC_ABOUT_COPY:
			copyToClipboard(hwnd, KANGAROO_DONATE_BTC);
			if (HWND st = GetDlgItem(hwnd, IDC_ABOUT_STATUS))
				SetWindowTextW(st, I18n::w(S_ABOUT_COPIED).c_str());
			return 0;
		default:
			return 0;
		}
	case WM_CLOSE:
		DestroyWindow(hwnd);
		return 0;
	case WM_DESTROY:
		if (a)
			a->aboutWnd = nullptr;
		return 0;
	default:
		break;
	}
	return DefWindowProcW(hwnd, msg, wp, lp);
}

static void openAbout(App& a)
{
	if (a.aboutWnd)
	{
		SetForegroundWindow(a.aboutWnd);
		return;
	}

	HINSTANCE hi = GetModuleHandleW(nullptr);
	static bool clsDone = false;
	if (!clsDone)
	{
		WNDCLASSEXW wc = { sizeof(wc) };
		wc.lpfnWndProc = AboutProc;
		wc.hInstance = hi;
		wc.hCursor = LoadCursorW(nullptr, (LPCWSTR)IDC_ARROW);
		wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
		wc.lpszClassName = L"KangarooAbout";
		if (!RegisterClassExW(&wc))
			return;
		clsDone = true;
	}

	RECT pr = { 0, 0, 0, 0 };
	if (a.hwnd)
		GetWindowRect(a.hwnd, &pr);
	int w = S(600), h = S(330);
	HWND hw = CreateWindowExW(WS_EX_TOOLWINDOW, L"KangarooAbout",
		I18n::w(S_WND_ABOUT).c_str(),
		WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
		pr.left + S(230), pr.top + S(180), w, h, a.hwnd, nullptr, hi, nullptr);
	if (!hw)
		return;
	a.aboutWnd = hw;

	std::wstring txt;
	txt += I18n::w(S_ABOUT_P1);
	txt += L"\r\n";
	txt += I18n::w(S_ABOUT_VER);
	txt += KANGAROO_APP_VERSION;
	txt += KANGAROO_APP_BITS;
	txt += L"\r\n\r\n";
	txt += I18n::w(S_ABOUT_P2);

	HWND tx = CreateWindowExW(0, L"STATIC", txt.c_str(),
		WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
		S(16), S(14), w - S(48), S(88), hw, nullptr, hi, nullptr);
	if (tx)
		SendMessageW(tx, WM_SETFONT, (WPARAM)a.fontMono, TRUE);

	// donation address: selectable read-only edit + "Copy" button
	HWND lb = CreateWindowExW(0, L"STATIC", I18n::w(S_ABOUT_DONATE).c_str(),
		WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
		S(16), S(104), w - S(48), S(20), hw, nullptr, hi, nullptr);
	if (lb)
		SendMessageW(lb, WM_SETFONT, (WPARAM)a.fontUI, TRUE);

	HWND ad = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", KANGAROO_DONATE_BTC,
		WS_CHILD | WS_VISIBLE | ES_READONLY | ES_AUTOHSCROLL,
		S(16), S(126), w - S(48), S(26), hw, (HMENU)(INT_PTR)IDC_ABOUT_ADDR, hi, nullptr);
	if (ad)
		SendMessageW(ad, WM_SETFONT, (WPARAM)a.fontMono, TRUE);

	HWND cb = CreateWindowExW(0, L"BUTTON", I18n::w(S_BTN_COPY).c_str(),
		WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
		S(16), S(162), S(190), S(28), hw, (HMENU)(INT_PTR)IDC_ABOUT_COPY, hi, nullptr);
	if (cb)
		SendMessageW(cb, WM_SETFONT, (WPARAM)a.fontUI, TRUE);

	HWND stt = CreateWindowExW(0, L"STATIC", L"",
		WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
		S(214), S(169), w - S(246), S(20), hw, (HMENU)(INT_PTR)IDC_ABOUT_STATUS, hi, nullptr);
	if (stt)
		SendMessageW(stt, WM_SETFONT, (WPARAM)a.fontUI, TRUE);

	HWND th = CreateWindowExW(0, L"STATIC", I18n::w(S_ABOUT_THANKS).c_str(),
		WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
		S(16), S(202), w - S(48), S(22), hw, nullptr, hi, nullptr);
	if (th)
		SendMessageW(th, WM_SETFONT, (WPARAM)a.fontUI, TRUE);

	HWND bc = CreateWindowExW(0, L"BUTTON", I18n::w(S_BTN_CLOSE).c_str(),
		WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
		S(16), h - S(74), S(130), S(28), hw, (HMENU)(INT_PTR)IDC_ABOUT_CLOSE, hi, nullptr);
	if (bc)
		SendMessageW(bc, WM_SETFONT, (WPARAM)a.fontUI, TRUE);
}


static void onCommand(App& a, int id, int code)
{
	// Edit notifications (typing) come with EN_CHANGE, not BN_CLICKED.
	if (code == EN_CHANGE)
	{
		if (id == IDC_EDIT_X)
			autoRangeFromX(a);
		else if ((id == IDC_EDIT_RMIN || id == IDC_EDIT_RMAX) && !a.updateRangeActive)
			a.rangeTouched = true;      // hand-edited range wins over "из x"
		else if (id == IDC_ED_WSTEPABS)
		{
			// typing an absolute step switches the dropdown to the "custom" item
			if (readWildStepAbs(a) && !a.wildStepManual)
			{
				a.wildStepManual = true;
				a.wildStepDiv = 0;
				SendMessageW(a.btnWildStep, CB_SETCURSEL, (WPARAM)kWildStepManualIdx, 0);
			}
		}
		return;
	}
	if (code == CBN_SELCHANGE)
	{
		int sel = 0;
		switch (id)
		{
		case IDC_MODE_BTN:
			sel = (int)SendMessageW(a.btnMode, CB_GETCURSEL, 0, 0);
			if (sel >= 0) a.inputMode = sel;
			updateModeVisibility(a);
			a.rangeTouched = false;
			autoRangeFromX(a);
			InvalidateRect(a.hwnd, nullptr, FALSE);
			break;
		case IDC_BTN_DIR:
			sel = (int)SendMessageW(a.btnDir, CB_GETCURSEL, 0, 0);
			a.dirMode = (sel >= 0 && sel <= 3) ? sel : 0;
			break;
		case IDC_BTN_TAME_MODE:
			sel = (int)SendMessageW(a.btnTameMode, CB_GETCURSEL, 0, 0);
			a.tameMode = (sel == 1) ? 1 : 0;
			break;
		case IDC_BTN_WILD_MODE:
			sel = (int)SendMessageW(a.btnWildMode, CB_GETCURSEL, 0, 0);
			a.wildMode = (sel == 1) ? 1 : 0;
			break;
		case IDC_BTN_RNG:
			sel = (int)SendMessageW(a.btnRng, CB_GETCURSEL, 0, 0);
			if (sel >= 0 && sel <= 3)
				a.rngMode = sel;
			{
				Rng probe;
				probe.init(a.rngMode);
				g_rdrandHw = (probe.source() == RNG_RDRAND);
				applyLanguage(a);            // refresh the "RNG (RDRAND)" label
				logAppend(a, I18n::w(S_LOG_RNG) + I18n::w(S_RNG0 + a.rngMode), SLOG_INFO);
			}
			break;
		case IDC_BTN_WSTEP:
			sel = (int)SendMessageW(a.btnWildStep, CB_GETCURSEL, 0, 0);
			if (sel == kWildStepManualIdx)
			{
				// custom step, absolute value, typed in the field below
				a.wildStepManual = true;
				a.wildStepDiv = 0;
				readWildStepAbs(a);
				logAppend(a, I18n::w(S_LOG_WSTEP) + I18n::w(S_WSTEP_MAN) +
					(a.wildStepAbs.IsZero() ? L""
						: L" d = " + toW(a.wildStepAbs.GetBase10())), SLOG_INFO);
			}
			else
			{
				a.wildStepManual = false;
				a.wildStepAbs.SetInt32(0);
				if (sel < 0 || sel >= kWildStepCount)
					sel = 0;
				a.wildStepDiv = kWildStepDivs[sel];
				logAppend(a, I18n::w(S_LOG_WSTEP) + I18n::w(S_WSTEP0 + sel), SLOG_INFO);
			}
			layoutWildStep(a);
			break;
		case IDC_BTN_TSPAN:
			sel = (int)SendMessageW(a.btnTameSpan, CB_GETCURSEL, 0, 0);
			if (sel < 0 || sel >= kTameSpanCount)
				sel = 0;
			a.tameSpan = kTameSpanEighths[sel];
			logAppend(a, I18n::w(S_LOG_TSPAN) + I18n::w(S_SPAN0 + sel) +
				L" (" + std::to_wstring(a.tameSpan) + L"/8, " +
				std::to_wstring(a.tameStart) + L"/8)", SLOG_INFO);
			break;
		case IDC_BTN_TSTART:
			sel = (int)SendMessageW(a.btnTameStart, CB_GETCURSEL, 0, 0);
			if (sel < 0 || sel >= kTameStartCount)
				sel = 0;
			a.tameStart = kTameStartEighths[sel];
			logAppend(a, I18n::w(S_LOG_TSTART) + I18n::w(S_TSTART0 + sel) +
				L" (" + std::to_wstring(a.tameSpan) + L"/8, " +
				std::to_wstring(a.tameStart) + L"/8)", SLOG_INFO);
			break;
		case IDC_BTN_CPTS:
			sel = (int)SendMessageW(a.btnCirclePts, CB_GETCURSEL, 0, 0);
			if (sel < 0 || sel >= kCirclePtsCount)
				sel = 0;
			a.circleSamples = kCirclePtsValues[sel];
			// live: the running solver re-samples on its next stats tick
			if (a.solver)
				a.solver->setCircleSamples(a.circleSamples);
			InvalidateRect(a.hwnd, &a.circleRect, FALSE);
			break;
		case IDC_BTN_CDOT:
			sel = (int)SendMessageW(a.btnCircleDot, CB_GETCURSEL, 0, 0);
			if (sel < 0 || sel >= kCircleDotCount)
				sel = 0;
			a.circleDot = kCircleDotValues[sel];
			InvalidateRect(a.hwnd, &a.circleRect, FALSE);
			break;
		case IDC_BTN_DP:
			sel = (int)SendMessageW(a.btnDp, CB_GETCURSEL, 0, 0);
			a.dpGpu = (sel != 1);
			break;
		case IDC_BTN_DEV:
			sel = (int)SendMessageW(a.btnDev, CB_GETCURSEL, 0, 0);
			if (sel >= 0 && sel < a.deviceCount)
				a.deviceIdx = sel;
			break;
		case IDC_BTN_TABLE_MODE:
			sel = (int)SendMessageW(a.btnTableMode, CB_GETCURSEL, 0, 0);
			if (sel >= 0) a.tableShape = sel;
			resetTableExps(a);
			updateTableEditor(a);
			logAppend(a, I18n::w(S_LOG_TBL_SHAPE) + tableShapeName(a.tableShape) +
				L", K=" + std::to_wstring(a.tableExps.size()), SLOG_INFO);
			break;
		case IDC_BTN_TABLE_RULE:
			sel = (int)SendMessageW(a.btnTableRule, CB_GETCURSEL, 0, 0);
			if (sel >= 0) a.bucketRule = sel;
			logAppend(a, I18n::w(S_LOG_RULE_SEL) + bucketRuleName(a.bucketRule),
				SLOG_INFO);
			break;
		default:
			break;
		}
		return;
	}
	if (code != BN_CLICKED)
		return;

	switch (id)
	{
	case IDC_CHK_POW2:
		a.pow2 = !a.pow2;
		updateRangeLabels(a);
		InvalidateRect(a.chkPow2, nullptr, TRUE);
		a.rangeTouched = false;
		autoRangeFromX(a);                 // rewrite min/max in the chosen format
		break;

	case IDC_CHK_AUTOX:
		a.autoRangeX = !a.autoRangeX;
		if (a.autoRangeX)
			a.rangeTouched = false;
		InvalidateRect(a.chkAutoX, nullptr, TRUE);
		autoRangeFromX(a);
		logAppend(a, a.autoRangeX ? I18n::w(S_LOG_RANGE_AUTO).c_str()
			: I18n::w(S_LOG_RANGE_MANUAL).c_str(), SLOG_INFO);
		break;

	case IDC_CHK_GPU:
		if (a.deviceCount > 0)
		{
			a.useGpu = !a.useGpu;
			InvalidateRect(a.chkGpu, nullptr, TRUE);
		}
		break;

	case IDC_CHK_TDR:
		a.tdrSplit = !a.tdrSplit;
		InvalidateRect(a.chkTdr, nullptr, TRUE);
		logAppend(a, a.tdrSplit
			? L"дробление шага: вкл (несколько запусков ядра, анти-TDR)"
			: L"дробление шага: выкл (один запуск ядра на шаг — возможен таймаут драйвера)",
			a.tdrSplit ? SLOG_INFO : SLOG_WARN);
		break;

	case IDC_BTN_AUTO:
	{
		int K = 18, dp = 8, j = 256;
		uint64_t mi = 1000000;
		computeAuto(a, K, dp, mi, j);
		SetWindowTextW(a.editK, std::to_wstring(K).c_str());
		SetWindowTextW(a.editDp, std::to_wstring(dp).c_str());
		SetWindowTextW(a.editMaxIter, std::to_wstring(mi).c_str());
		SetWindowTextW(a.editJumps, std::to_wstring(j).c_str());
		resetTableExps(a);                    // K changed -> rebuild the table
		if (a.tblEd.hwnd)
			updateTableEditor(a);
		logAppend(a, I18n::w(S_LOG_AUTOPARAMS) + std::to_wstring(K) + L", dpBit=" +
			std::to_wstring(dp) + L", MAX_ITER=" + std::to_wstring(mi) +
			L", jumps/step=" + std::to_wstring(j), SLOG_INFO);
		break;
	}

	case IDC_BTN_TABLE_EDIT:
		openTableEditor(a);
		break;

	case IDC_BTN_START:
		startSolver(a);
		break;

	case IDC_BTN_STOP:
		if (a.solver)
		{
			a.solver->stop();
			setStatus(a, I18n::w(S_ST_STOPPING).c_str());
			EnableWindow(a.btnStop, FALSE);
		}
		break;

	case IDC_BTN_CLEAR:
		logClear(a);
		break;

	case IDC_BTN_COPYLOG:
	{
		std::wstring all;
		all.reserve(a.logLines.size() * 80);
		for (const std::wstring& l : a.logLines)
		{
			all += l;
			all += L"\r\n";
		}
		if (all.empty())
			break;
		copyToClipboard(a.hwnd, all.c_str());
		setStatus(a, I18n::w(S_LOG_COPIED).c_str());
		logAppend(a, I18n::w(S_LOG_COPIED), SLOG_OK);
		break;
	}

	case IDC_BTN_RESTART:
		a.autoRestart = !a.autoRestart;
		InvalidateRect(a.btnAutoRestart, nullptr, TRUE);
		logAppend(a, std::wstring(L"Auto restart: ") +
			(a.autoRestart ? L"ON" : L"OFF"), SLOG_INFO);
		break;

	case IDC_BTN_LEGEND:
		openLegend(a);
		break;

	case IDC_BTN_LANG_EN:
	case IDC_BTN_LANG_RU:
	{
		int want = (id == IDC_BTN_LANG_RU) ? LANG_RU : LANG_EN;
		if (want == a.lang)
			break;
		a.lang = want;
		applyLanguage(a);
		logAppend(a, std::wstring(L"language: ") + toW(I18n::langCode(a.lang)) +
			L"  /  язык: " + toW(I18n::langCode(a.lang)), SLOG_INFO);
		break;
	}

	case IDC_BTN_ABOUT:
		openAbout(a);
		break;

	default:
		break;
	}
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
	App* ap = g_app;
	if (!ap)
		return DefWindowProcW(hwnd, msg, wp, lp);

	switch (msg)
	{
	case WM_ERASEBKGND:
		// Everything is painted (double buffered) in WM_PAINT; erasing here would
		// only cause flicker.
		return 1;

	case WM_PAINT:
	{
		PAINTSTRUCT ps;
		HDC dc = BeginPaint(hwnd, &ps);
		RECT rc;
		GetClientRect(hwnd, &rc);
		if (rc.right <= 0 || rc.bottom <= 0)
		{
			EndPaint(hwnd, &ps);
			return 0;
		}

		// Double buffering: draw the whole window into an off-screen bitmap and
		// blit it once, so live stats do not make the window flicker.
		ensureBackBuffer(*ap, dc, rc.right, rc.bottom);
		HDC tdc = ap->memDC ? ap->memDC : dc;
		SelectClipRgn(tdc, nullptr);           // the window repaints itself completely
		FillRect(tdc, &rc, ap->brBg);

		SetBkMode(tdc, TRANSPARENT);
		SetTextColor(tdc, COL_GREEN);
		SelectObject(tdc, ap->fontBold);
		RECT hr = { S(14), S(10), rc.right, S(40) };
		DrawTextW(tdc, L"🐾 Pollard Kangaroo · CUDA", -1, &hr,
			DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);

		const wchar_t* titles[5] = {
			I18n::w(S_G1).c_str(),
			I18n::w(S_G2).c_str(),
			I18n::w(S_G3).c_str(),
			I18n::w(S_G4).c_str(),
			I18n::w(S_G5).c_str()
		};
		for (int i = 0; i < 5; i++)
			drawGroup(tdc, ap->groups[i], titles[i]);

		drawCirclePanel(*ap, tdc);
		drawLog(*ap, tdc);
		drawProgress(*ap, tdc);
		drawRangeBar(*ap, tdc);

		if (tdc != dc)
			BitBlt(dc, 0, 0, rc.right, rc.bottom, tdc, 0, 0, SRCCOPY);
		EndPaint(hwnd, &ps);
		return 0;
	}

	case WM_TIMER:
		if (wp == 1)
		{
			KillTimer(hwnd, 1);
			if (ap->autoRestart && !ap->running)
				startSolver(*ap);
			return 0;
		}
		break;

	case WM_SIZE:
		layoutControls(*ap);
		return 0;

	case WM_GETMINMAXINFO:
	{
		MINMAXINFO* mmi = (MINMAXINFO*)lp;
		mmi->ptMinTrackSize.x = S(1200);
		mmi->ptMinTrackSize.y = S(880);
		return 0;
	}

	case WM_CTLCOLORSTATIC:
	{
		HDC dc = (HDC)wp;
		int id = GetDlgCtrlID((HWND)lp);
		if (id == IDC_HINT_DATA || id == IDC_HINT_RANGE)
			SetTextColor(dc, COL_HINT);
		else if (id == IDC_STATUS)
			SetTextColor(dc, RGB(200, 200, 200));
		else
			SetTextColor(dc, COL_DIM);
		SetBkColor(dc, COL_PANEL);
		return (LRESULT)ap->brPanel;
	}

	case WM_CTLCOLOREDIT:
	{
		HDC dc = (HDC)wp;
		SetTextColor(dc, COL_TEXT);
		SetBkColor(dc, COL_EDIT_BG);
		return (LRESULT)ap->brEdit;
	}

	case WM_DRAWITEM:
	{
		DRAWITEMSTRUCT* d = (DRAWITEMSTRUCT*)lp;
		drawOwnerButton(*ap, d);
		return TRUE;
	}

	case WM_COMMAND:
		onCommand(*ap, LOWORD(wp), HIWORD(wp));
		return 0;

	case WM_APP_LOG:
	{
		LogMsg* m = (LogMsg*)lp;
		if (m)
		{
			logAppend(*ap, m->text, m->cls);
			delete m;
		}
		return 0;
	}

	case WM_APP_STATS:
	{
		StatsMsg* m = (StatsMsg*)lp;
		if (m)
		{
			ap->stats = m->st;
			ap->tamePos = m->st.tamePos;
			ap->wildPos = m->st.wildPos;
			ap->xPos = m->st.xPos;
			ap->gTame = m->st.gTame;
			ap->gWild = m->st.gWild;
			ap->haveStats = true;
			updateStatsViews(*ap);
			InvalidateRect(hwnd, nullptr, FALSE);
			delete m;
		}
		return 0;
	}

	case WM_APP_DONE:
	{
		DoneMsg* m = (DoneMsg*)lp;
		if (m)
		{
			finishUi(*ap, m->res);
			if (ap->solver)
				ap->solver.reset();
			delete m;
		}
		return 0;
	}

	case WM_MOUSEWHEEL:
	{
		POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
		ScreenToClient(hwnd, &pt);
		if (PtInRect(&ap->logRect, pt))
		{
			int lines = -GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA * 3;
			ap->logScroll += lines;
			InvalidateRect(hwnd, &ap->logRect, FALSE);
			return 0;
		}
		break;
	}

	case WM_LBUTTONDOWN:
	{
		POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
		if (PtInRect(&ap->logRect, pt))
		{
			if (!IsRectEmpty(&ap->logThumb) && PtInRect(&ap->logThumb, pt))
			{
				ap->logDragging = true;
				ap->logDragOffset = pt.y - ap->logThumb.top;
				SetCapture(hwnd);
			}
			else
			{
				int page = ap->logVisLines > 2 ? ap->logVisLines - 1 : 5;
				bool below = !IsRectEmpty(&ap->logThumb) && pt.y > ap->logThumb.bottom;
				ap->logScroll += below ? page : -page;
				InvalidateRect(hwnd, &ap->logRect, FALSE);
			}
			return 0;
		}
		break;
	}

	case WM_MOUSEMOVE:
		if (ap->logDragging)
		{
			POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
			int trackTop = ap->logRect.top + S(4);
			int trackH = ap->logRect.bottom - ap->logRect.top - S(8);
			int total = (int)ap->logLines.size();
			int vis = ap->logVisLines;
			if (total > vis && trackH > 0)
			{
				int thumbH = (int)((double)vis / total * trackH);
				if (thumbH < S(16)) thumbH = S(16);
				if (thumbH > trackH) thumbH = trackH;
				int maxY = trackH - thumbH;
				int y = pt.y - ap->logDragOffset - trackTop;
				if (y < 0) y = 0;
				if (y > maxY) y = maxY;
				ap->logScroll = maxY > 0 ? (int)((double)y / maxY * (total - vis)) : 0;
				InvalidateRect(hwnd, &ap->logRect, FALSE);
			}
			return 0;
		}
		break;

	case WM_LBUTTONUP:
		if (ap->logDragging)
		{
			ap->logDragging = false;
			ReleaseCapture();
			return 0;
		}
		break;

	case WM_CLOSE:
		if (ap->solver)
		{
			ap->solver->stop();
			ap->solver.reset();
		}
		DestroyWindow(hwnd);
		return 0;

	case WM_DESTROY:
		if (ap->memBmp) { DeleteObject(ap->memBmp); ap->memBmp = nullptr; }
		if (ap->memDC) { DeleteDC(ap->memDC); ap->memDC = nullptr; }
		ap->memW = ap->memH = 0;
		PostQuitMessage(0);
		return 0;

	default:
		break;
	}

	return DefWindowProcW(hwnd, msg, wp, lp);
}


// ---------------------------------------------------------------------------
// Entry point
// ---------------------------------------------------------------------------

int RunSelfTest();
int RunGpuBench();
int RunKSweep();
int RunEcBench();

int APIENTRY wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR cmdLine, int nCmdShow)
{
	if (cmdLine && wcsstr(cmdLine, L"--selftest"))
		return RunSelfTest();
	if (cmdLine && wcsstr(cmdLine, L"--gpu-bench"))
		return RunGpuBench();
	if (cmdLine && wcsstr(cmdLine, L"--ec-bench"))
		return RunEcBench();
	if (cmdLine && wcsstr(cmdLine, L"--ksweep"))
		return RunKSweep();

	SetProcessDPIAware();
	InitCommonControls();

	App app;
	g_app = &app;

	HDC screen = GetDC(nullptr);
	app.dpi = GetDeviceCaps(screen, LOGPIXELSX);
	ReleaseDC(nullptr, screen);
	if (app.dpi <= 0)
		app.dpi = 96;

	auto mkFont = [&](int pt, const wchar_t* face, bool bold) -> HFONT
	{
		return CreateFontW(-MulDiv(pt, app.dpi, 72), 0, 0, 0, bold ? FW_BOLD : FW_NORMAL,
			FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
			CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
	};
	app.fontUI = mkFont(9, L"Segoe UI", false);
	app.fontMono = mkFont(9, L"Consolas", false);
	app.fontBold = mkFont(14, L"Segoe UI", true);
	app.brBg = CreateSolidBrush(COL_BG);
	app.brPanel = CreateSolidBrush(COL_PANEL);
	app.brEdit = CreateSolidBrush(COL_EDIT_BG);

	WNDCLASSEXW wc;
	memset(&wc, 0, sizeof(wc));
	wc.cbSize = sizeof(wc);
	wc.style = CS_HREDRAW | CS_VREDRAW;
	wc.lpfnWndProc = WndProc;
	wc.hInstance = hInstance;
	wc.hCursor = LoadCursorW(nullptr, (LPCWSTR)IDC_ARROW);
	wc.hbrBackground = app.brBg;
	wc.lpszClassName = L"PollardKangarooCudaGui";
	if (!RegisterClassExW(&wc))
		return 1;

	app.hwnd = CreateWindowExW(0, wc.lpszClassName, L"Pollard Kangaroo — CUDA / CPU",
		WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, S(1520), S(995),
		nullptr, nullptr, hInstance, nullptr);
	if (!app.hwnd)
		return 1;

	createControls(app);
	secp::Init();                        // N/G are needed by the "range from x" logic
	I18n::setLang(app.lang);             // English by default
	g_rdrandHw = RngRdrandSupported();   // RDRAND hint in the "RNG:" label
	enumerateDevices(app);
	applyLanguage(app);                  // localize every control + hints
	layoutControls(app);
	setStatus(app, I18n::w(S_ST_READY).c_str());
	resetTableExps(app);                 // jump table: mode defaults for the current K

	logAppend(app, I18n::w(S_LOG_TITLE).c_str(), SLOG_HEAD);
	logAppend(app, I18n::w(S_LOG_SUB).c_str(), SLOG_INFO);
	logAppend(app, g_rdrandHw ? I18n::w(S_LOG_RDRAND_ON).c_str()
		: I18n::w(S_LOG_RDRAND_OFF).c_str(), SLOG_INFO);
	if (app.deviceCount > 0)
	{
		for (size_t i = 0; i < app.deviceNames.size(); i++)
			logAppend(app, app.deviceNames[i], SLOG_INFO);
		logAppend(app, I18n::w(S_LOG_ADVICE).c_str(), SLOG_INFO);
	}
	else
	{
		logAppend(app, I18n::w(S_LOG_NO_CUDA).c_str(), SLOG_WARN);
	}

	ShowWindow(app.hwnd, nCmdShow);
	UpdateWindow(app.hwnd);

	MSG msg;
	while (GetMessageW(&msg, nullptr, 0, 0))
	{
		TranslateMessage(&msg);
		DispatchMessageW(&msg);
	}

	g_alive = false;
	if (app.solver)
	{
		app.solver->stop();
		app.solver.reset();
	}

	if (app.fontUI) DeleteObject(app.fontUI);
	if (app.fontMono) DeleteObject(app.fontMono);
	if (app.fontBold) DeleteObject(app.fontBold);
	if (app.brBg) DeleteObject(app.brBg);
	if (app.brPanel) DeleteObject(app.brPanel);
	if (app.brEdit) DeleteObject(app.brEdit);

	g_app = nullptr;
	return 0;
}


