#include "Solver.h"
#include "GpuInfo.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <chrono>
#include <sstream>

using namespace std;

// ---------------------------------------------------------------------------
// Formatting helpers
// ---------------------------------------------------------------------------

namespace
{
	string fmtTime(double s)
	{
		if (!(s >= 0.0) || !std::isfinite(s))
			return "∞";
		char b[64];
		// units follow the UI language (the phrase table must not touch them)
		const bool ru = (I18n::lang() == LANG_RU);
		if (s < 1e-6) snprintf(b, sizeof(b), ru ? "%.0f нс" : "%.0f ns", s * 1e9);
		else if (s < 1e-3) snprintf(b, sizeof(b), ru ? "%.1f мкс" : "%.1f us", s * 1e6);
		else if (s < 1.0) snprintf(b, sizeof(b), ru ? "%.1f мс" : "%.1f ms", s * 1e3);
		else if (s < 60.0) snprintf(b, sizeof(b), ru ? "%.2f с" : "%.2f s", s);
		else if (s < 3600.0) snprintf(b, sizeof(b), ru ? "%.2f мин" : "%.2f min", s / 60.0);
		else if (s < 86400.0) snprintf(b, sizeof(b), ru ? "%.2f ч" : "%.2f h", s / 3600.0);
		else if (s < 86400.0 * 365.0)
			snprintf(b, sizeof(b), ru ? "%.1f д" : "%.1f d", s / 86400.0);
		else snprintf(b, sizeof(b), "%.2e years", s / (86400.0 * 365.0));
		return b;
	}

	string fmtNum(double n)
	{
		if (!std::isfinite(n)) return "∞";
		char b[64];
		if (n < 10000) snprintf(b, sizeof(b), "%.0f", n);
		else if (n < 1e6) snprintf(b, sizeof(b), "%.1fK", n / 1e3);
		else if (n < 1e9) snprintf(b, sizeof(b), "%.1fM", n / 1e6);
		else if (n < 1e12) snprintf(b, sizeof(b), "%.1fB", n / 1e9);
		else if (n < 1e15) snprintf(b, sizeof(b), "%.1fT", n / 1e12);
		else snprintf(b, sizeof(b), "%.2e", n);
		return b;
	}

	string fmtBytes(double b)
	{
		char s[64];
		if (b < 1024) snprintf(s, sizeof(s), "%.0f B", b);
		else if (b < 1024.0 * 1024) snprintf(s, sizeof(s), "%.1f KB", b / 1024);
		else if (b < 1024.0 * 1024 * 1024) snprintf(s, sizeof(s), "%.2f MB", b / 1024 / 1024);
		else snprintf(s, sizeof(s), "%.2f GB", b / 1024 / 1024 / 1024);
		return s;
	}

	string hex0x(Int& v)
	{
		return string("0x") + v.GetBase16();
	}

	string line(char c, int n)
	{
		return string((size_t)n, c);
	}

	double nowSeconds()
	{
		static const std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
		return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
	}

	void limbsToInt(const uint64_t* limbs, Int& v)
	{
		memcpy(v.bits64, limbs, 32);
		v.bits64[4] = 0;
	}

	bool limbsDead(const uint64_t* x)
	{
		return x[0] == 0xFFFFFFFFFFFFFFFFULL && x[1] == 0xFFFFFFFFFFFFFFFFULL &&
			x[2] == 0xFFFFFFFFFFFFFFFFULL && x[3] == 0xFFFFFFFFFFFFFFFFULL;
	}

	const char* tableShapeText(int shape)
	{
		switch (shape)
		{
		case 1: return "геом. 2^(base+i)";
		case 2: return "перестановка 2^i (seed)";
		case 3: return "инверсия 2^i";
		case 4: return "случайные 2^e (seed)";
		case 5: return "равномерные скаляры";
		case 6: return "2^i с потолком";
		default: return "2^i";
		}
	}

	const char* bucketRuleText(int rule)
	{
		switch (rule)
		{
		case 1: return "clz(x[0], 64 бита)";
		case 2: return "hash64(x)";
		case 3: return "чередование половин (j)";
		case 4: return "биты 32..63";
		case 5: return "свёртка лимбов";
		case 6: return "popcount";
		case 7: return "золотое умножение";
		default: return "low32(x) mod K";
		}
	}

	int popcount64(uint64_t v)
	{
		int c = 0;
		for (; v; v &= v - 1)
			c++;
		return c;
	}

	// --- 4-limb helpers for the [1, N) position histogram (values < 2^256) ---

	void add4(uint64_t* out, const uint64_t* a, const uint64_t* b)
	{
		uint64_t carry = 0;
		for (int i = 0; i < 4; i++)
		{
			uint64_t s = a[i] + b[i];
			uint64_t c1 = (s < a[i]) ? 1ULL : 0ULL;
			uint64_t r = s + carry;
			uint64_t c2 = (r < s) ? 1ULL : 0ULL;
			out[i] = r;
			carry = c1 | c2;
		}
	}

	bool sub4(uint64_t* out, const uint64_t* a, const uint64_t* b)
	{
		uint64_t borrow = 0;
		for (int i = 0; i < 4; i++)
		{
			uint64_t ai = a[i], bi = b[i];
			uint64_t r = ai - bi - borrow;
			borrow = (ai < bi || (borrow && ai == bi)) ? 1ULL : 0ULL;
			out[i] = r;
		}
		return borrow != 0;
	}

	void neg4(uint64_t* v)
	{
		for (int i = 0; i < 4; i++)
			v[i] = ~v[i];
		uint64_t carry = 1;
		for (int i = 0; i < 4 && carry; i++)
		{
			uint64_t o = v[i];
			v[i] = o + carry;
			carry = (v[i] < o) ? 1ULL : 0ULL;
		}
	}

	int bitLen4(const uint64_t* v)
	{
		for (int i = 3; i >= 0; i--)
		{
			if (v[i])
			{
				int bl = 0;
				for (uint64_t t = v[i]; t; t >>= 1)
					bl++;
				return i * 64 + bl;
			}
		}
		return 0;
	}

	int cmp4(const uint64_t* a, const uint64_t* b)
	{
		for (int i = 3; i >= 0; i--)
		{
			if (a[i] != b[i])
				return (a[i] > b[i]) ? 1 : -1;
		}
		return 0;
	}
}

// ---------------------------------------------------------------------------
// XKey hash / compare
// ---------------------------------------------------------------------------

size_t Solver::XKeyHash::operator()(const XKey& k) const
{
	uint64_t h = 0x9E3779B97F4A7C15ULL ^ k.w[0];
	for (int i = 1; i < 4; i++)
	{
		h ^= k.w[i] + 0x9E3779B97F4A7C15ULL + (h << 6) + (h >> 2);
		h *= 0xff51afd7ed558ccdULL;
		h ^= h >> 33;
	}
	return (size_t)h;
}

bool Solver::XKeyEq::operator()(const XKey& a, const XKey& b) const
{
	return a.w[0] == b.w[0] && a.w[1] == b.w[1] && a.w[2] == b.w[2] && a.w[3] == b.w[3];
}

// ---------------------------------------------------------------------------
// Life cycle
// ---------------------------------------------------------------------------

Solver::Solver(const SolverConfig& cfg, LogFn log, StatsFn stats, DoneFn done)
	: cfg_(cfg), log_(std::move(log)), stats_(std::move(stats)), done_(std::move(done)),
	stop_(false), running_(false)
{
	Q_.x.Set(&cfg_.Qx);
	Q_.y.Set(&cfg_.Qy);
	Q_.infinity = false;

	// Fresh seed per run from the selected source (RDRAND by default when the
	// CPU has it), so two runs never repeat the same starts/offsets.
	rng_.init(cfg_.rngMode);

	circleSamples_.store(cfg_.circleSamples > 0 ? cfg_.circleSamples
		: kCircleAutoSamples);
}

void Solver::setCircleSamples(int n)
{
	if (n <= 0)
		n = kCircleAutoSamples;
	if (n < 64)
		n = 64;
	if (n > 262144)
		n = 262144;
	circleSamples_.store(n);
}

Int Solver::randomBelow(const Int& w)
{
	Int r;
	for (int i = 0; i < 4; i++)
		r.bits64[i] = rng_.next();
	r.bits64[4] = 0;
	r.Mod((Int*)&w);
	if (r.IsNegative())
		r.Add((Int*)&w);
	return r;
}

Solver::~Solver()
{
	stop();
	if (thread_.joinable())
		thread_.join();
}

void Solver::start()
{
	if (running_.exchange(true))
		return;
	stop_ = false;
	thread_ = std::thread([this]()
	{
		SolverResult r = execute();
		running_ = false;
		if (done_)
			done_(r);
	});
}

void Solver::stop()
{
	stop_ = true;
}

void Solver::log(const string& s, int cls) const
{
	if (!log_)
		return;
	// The report is written in Russian; when the UI language is English it is
	// translated once, here, so every log/report line is localized.
	string msg = s;
	I18n::ruToEn(msg, cfg_.lang);
	log_(msg, cls);
}


// ---------------------------------------------------------------------------
// Auto-tuning (birthday-bound sizing), shared by GUI and selftest
// ---------------------------------------------------------------------------

void AutoTuneParams(int bits, long long kangaroos, int& K, int& dpBits,
	int& jumpsPerStep, uint64_t& maxIter)
{
	if (bits < 4) bits = 4;
	const double sqrtW = std::pow(2.0, bits / 2.0);          // sqrt(2^bits)
	const double n = (double)std::max(1LL, kangaroos);

	// Birthday bound: total work ~2*sqrt(W) with mean jump ~= N*sqrt(W)/2 and
	// a walk of ~2*sqrt(W)/N jumps per kangaroo.
	double muCap = (bits <= 62) ? std::pow(2.0, (double)bits) / 4.0 : sqrtW * 1024.0;
	double muOpt = std::min(n * sqrtW / 2.0, muCap);

	K = 4;
	while (K < 64 && std::pow(2.0, (double)K) / (double)K < muOpt)
		K++;

	double walk = 2.0 * sqrtW / n;

	// DP: the CPU funnel (map insert + readback) is ~2000x slower than the GPU,
	// so keep the number of hits per launch in the hundreds. dp ~= log2(walk)
	// costs about one extra walk of tail work but cuts hits by the same factor.
	int d = (walk >= 16.0) ? (int)std::floor(std::log2(walk)) : 2;
	if (d < 0) d = 0;
	if (d > 14) d = 14;
	dpBits = d;

	double eIter = walk;
	double dpTail = 10.0 * std::pow(2.0, (double)dpBits);
	double mi = std::ceil(std::max(std::max(eIter * 20.0, dpTail), 1000.0));
	if (mi > 5e8) mi = 5e8;
	maxIter = (uint64_t)mi;

	// Bound the DP hits per engine call (J jumps per kangaroo per call).
	double j = 131072.0 / n;
	if (j < 2) j = 2;
	if (j > 256) j = 256;
	jumpsPerStep = (int)j;
}


// Default jump exponents for K buckets: several construction shapes
// (see SolverConfig::tableShape). Shapes that only randomise the mapping keep the
// same multiset of exponents, so the mean jump and the search geometry match.
void DefaultTableExps(int K, int shape, std::vector<uint32_t>& out)
{
	if (K < 4) K = 4;
	out.assign((size_t)K, 0);

	const double target = std::pow(2.0, (double)K) / (double)K;   // mean of 2^i table
	auto clampE = [](double v) -> uint32_t
	{
		if (v < 0.0) return 0u;
		if (v > 255.0) return 255u;
		return (uint32_t)v;
	};

	if (shape == 1)
	{
		// geometric picks (rule = leading zeros): exp[i] = base + i, base chosen so
		// that the mean jump equals the classic 2^i table of the same K
		double S = 0.0;
		for (int i = 0; i < K; i++)
		{
			double p = (i + 1 < K) ? std::pow(0.5, (double)(i + 1)) : std::pow(0.5, (double)(K - 1));
			S += p * std::pow(2.0, (double)i);
		}
		int base = 0;
		if (S > 1e-9)
			base = (int)std::floor(std::log2(target / S) + 0.5);
		if (base < 0) base = 0;
		for (int i = 0; i < K; i++)
			out[(size_t)i] = clampE((double)(base + i));
		return;
	}
	if (shape == 2)
	{
		// random assignment of the same exponents 0..K-1 (fixed seed)
		for (int i = 0; i < K; i++)
			out[(size_t)i] = (uint32_t)i;
		uint64_t s = 0x9E3779B97F4A7C15ULL;
		for (int i = K - 1; i > 0; i--)
		{
			s ^= s << 13; s ^= s >> 7; s ^= s << 17;
			int j = (int)(s % (uint64_t)(i + 1));
			std::swap(out[(size_t)i], out[(size_t)j]);
		}
		return;
	}
	if (shape == 3)
	{
		// inverted: the same multiset 0..K-1, low buckets get the biggest jumps
		for (int i = 0; i < K; i++)
			out[(size_t)i] = (uint32_t)(K - 1 - i);
		return;
	}
	if (shape == 4)
	{
		// random exponents in [base, base+K-1] with the mean of the 2^i table
		double S = (std::pow(2.0, (double)K) - 1.0) / (double)K;
		int base = 0;
		if (S > 1e-9)
			base = (int)std::floor(std::log2(target / S) + 0.5);
		if (base < 0) base = 0;
		uint64_t s = 0xC2B2AE3D27D4EB4FULL;
		for (int i = 0; i < K; i++)
		{
			s ^= s << 13; s ^= s >> 7; s ^= s << 17;
			out[(size_t)i] = clampE((double)(base + (int)(s % (uint64_t)K)));
		}
		return;
	}
	// shape 0: classic powers of two; shape 6: the same but with a ceiling so the
	// very large jumps are capped (K-4)
	for (int i = 0; i < K; i++)
	{
		int e = (shape == 6) ? std::min(i, std::max(2, K - 4)) : i;
		out[(size_t)i] = clampE((double)e);
	}
}

// Default jump scalars (4 limbs each). Shapes 0..4 and 6 go through the exponent
// table (powers of two); shape 5 draws uniform scalars in [mu/2, 3mu/2) where
// mu = 2^K/K is the mean jump of the classic table, so the jumps are bounded
// (no 2^(K) monsters) and are not powers of two.
void DefaultTableScalars(int K, int shape, std::vector<uint64_t>& out)
{
	if (K < 4) K = 4;
	out.assign((size_t)K * 4, 0);

	if (shape != 5)
	{
		std::vector<uint32_t> exps;
		DefaultTableExps(K, shape, exps);
		for (int i = 0; i < K; i++)
		{
			// 2^e is a full 256-bit value: the bit may sit in any of the 4 limbs
			// (e.g. K = 100 needs 2^64..2^99). Earlier this was clamped to limb 0,
			// so every bucket from 2^64 on became the same 2^63 jump.
			uint32_t e = exps[(size_t)i];
			if (e > 255) e = 255;
			out[(size_t)i * 4 + (e >> 6)] = 1ULL << (e & 63u);
		}
		return;
	}

	// uniform scalars: mu = 2^K / K, range [mu/2, 3*mu/2)
	double mu = std::pow(2.0, (double)std::min(K, 58)) / (double)K;
	double lo = mu * 0.5;
	double span = mu;
	uint64_t s = 0x2545F4914F6CDD1DULL;       // fixed seed: reproducible table
	for (int i = 0; i < K; i++)
	{
		s ^= s << 13; s ^= s >> 7; s ^= s << 17;
		double r = (double)(s >> 11) / 9007199254740992.0;   // [0,1)
		double v = lo + r * span;
		uint64_t iv = (uint64_t)v;
		if (iv == 0) iv = 1;
		out[(size_t)i * 4] = iv;
	}
}


void Solver::buildJumpTable()
{
	const int K = cfg_.K;
	tableShape_ = cfg_.tableShape;
	if (tableShape_ < 0 || tableShape_ > 6)
		tableShape_ = 0;
	bucketMode_ = cfg_.bucketRule;
	if (bucketMode_ < 0 || bucketMode_ > 7)
		bucketMode_ = 0;

	jumpScalar_.clear();
	bool explicitScalar = ((int)cfg_.tableScalar.size() == K * 4);
	if (explicitScalar)
	{
		// arbitrary scalars (jumps need not be powers of two)
		jumpScalar_.assign(cfg_.tableScalar.begin(), cfg_.tableScalar.end());
		jumpExp_.assign((size_t)K, 0);
	}
	else if ((int)cfg_.tableExp.size() == K)
	{
		// explicit exponents (edited in the GUI)
		jumpExp_.assign((size_t)K, 0);
		for (int i = 0; i < K; i++)
		{
			int e = cfg_.tableExp[(size_t)i];
			if (e < 0) e = 0;
			if (e > 255) e = 255;
			jumpExp_[(size_t)i] = (uint32_t)e;
		}
	}
	else
	{
		DefaultTableExps(K, tableShape_, jumpExp_);
	}

	if (!jumpScalar_.empty())
	{
		// points = scalar * G for every entry (no doubling chain possible)
		jumpInt_.assign((size_t)K, Int());
		jumpX_.assign((size_t)K * 4, 0);
		jumpY_.assign((size_t)K * 4, 0);
		for (int i = 0; i < K; i++)
		{
			Int s;
			memcpy(s.bits64, &jumpScalar_[(size_t)i * 4], 32);
			s.bits64[4] = 0;
			if (s.IsZero() || !s.IsLower(&secp::N))
			{
				s.SetInt32(1);                    // safety: keep it a valid scalar
				memset(&jumpScalar_[(size_t)i * 4], 0, 32);
				jumpScalar_[(size_t)i * 4] = 1;
			}
			ECPoint P = secp::GetPub(s);
			ECPoint q = cfg_.dirR ? P : secp::Neg(P);
			for (int l = 0; l < 4; l++)
			{
				jumpX_[(size_t)i * 4 + l] = q.x.bits64[l];
				jumpY_[(size_t)i * 4 + l] = q.y.bits64[l];
			}
			jumpInt_[i].Set(&s);
		}
		return;
	}

	// chain 2^0*G .. 2^maxExp*G (negated for the L direction), then per bucket
	uint32_t maxExp = 0;
	for (uint32_t e : jumpExp_)
		if (e > maxExp) maxExp = e;
	std::vector<uint64_t> chainX((size_t)(maxExp + 1) * 4), chainY((size_t)(maxExp + 1) * 4);

	ECPoint p = secp::G;
	for (uint32_t e = 0; e <= maxExp; e++)
	{
		ECPoint q = cfg_.dirR ? p : secp::Neg(p);
		for (int l = 0; l < 4; l++)
		{
			chainX[(size_t)e * 4 + l] = q.x.bits64[l];
			chainY[(size_t)e * 4 + l] = q.y.bits64[l];
		}
		if (e < maxExp)
			p = secp::Double(p);
	}

	jumpInt_.assign((size_t)K, Int());
	jumpX_.assign((size_t)K * 4, 0);
	jumpY_.assign((size_t)K * 4, 0);
	for (int i = 0; i < K; i++)
	{
		const uint32_t e = jumpExp_[(size_t)i];
		jumpInt_[i].SetInt32(1);
		if (e > 0)
			jumpInt_[i].ShiftL(e);                    // scalar 2^e
		for (int l = 0; l < 4; l++)
		{
			jumpX_[(size_t)i * 4 + l] = chainX[(size_t)e * 4 + l];
			jumpY_[(size_t)i * 4 + l] = chainY[(size_t)e * 4 + l];
		}
	}
}

void Solver::tameWindow(Int& lo, Int& hi)
{
	Int W;
	W.Sub(&cfg_.rangeMax, &cfg_.rangeMin);

	int span = cfg_.tameSpanEighths;
	if (span < 1) span = 1;
	if (span > 8) span = 8;
	int start = cfg_.tameStartEighths;
	if (start < 0) start = 0;
	if (start > 7) start = 7;

	Int eight((uint64_t)8);
	Int width(&W);
	width.Mult((uint64_t)span);
	width.Div(&eight);

	Int off(&W);
	off.Mult((uint64_t)start);
	off.Div(&eight);

	lo.Set(&cfg_.rangeMin);
	lo.Add(&off);
	hi.Set(&lo);
	hi.Add(&width);

	// slide the window left so it always stays inside [min, max)
	if (hi.IsGreater(&cfg_.rangeMax))
	{
		hi.Set(&cfg_.rangeMax);
		lo.Sub(&cfg_.rangeMax, &width);
		if (lo.IsLower(&cfg_.rangeMin))
			lo.Set(&cfg_.rangeMin);
	}
	if (!hi.IsGreater(&lo))
		hi.Set(&lo);
}

void Solver::buildStarts()
{
	const int tc = cfg_.tameCount;
	const int wc = cfg_.wildCount;

	Int W;
	W.Sub(&cfg_.rangeMax, &cfg_.rangeMin);

	kangs_.clear();
	kangs_.reserve((size_t)tc + wc);

	// ---- Tame kangaroos ----
	// The herd starts inside the window [lo, hi): the whole range by default,
	// or a narrowed part of it ("Шаг Tame" + "Старт Tame" in the GUI).
	Int tameLo, tameHi, tameW;
	tameWindow(tameLo, tameHi);
	tameW.Sub(&tameHi, &tameLo);
	if (!tameW.IsStrictPositive())
		tameW.Set(&W);
	if (cfg_.tameSpanEighths < 8 || cfg_.tameStartEighths > 0)
		log("  Tame: окно [" + tameLo.GetBase10() + ", " + tameHi.GetBase10() + ") = " +
			std::to_string(cfg_.tameSpanEighths) + "/8 диапазона, старт " +
			std::to_string(cfg_.tameStartEighths) + "/8", SLOG_LINE);

	if (cfg_.tameMode == 0)
	{
		// Evenly spaced inside the window with a fixed step
		Int tstep;
		tstep.SetInt32(0);
		if (tc > 1)
		{
			tstep.Set(&tameW);
			Int dv((uint64_t)tc);
			tstep.Div(&dv);
		}
		for (int i = 0; i < tc; i++)
		{
			Kangaroo k;
			k.wild = false;
			Int off(&tstep);
			if (i > 0)
				off.Mult((uint64_t)i);
			if (cfg_.dirR)
			{
				k.scalar.Set(&tameLo);
				k.scalar.Add(&off);
			}
			else
			{
				k.scalar.Set(&tameHi);
				k.scalar.SubOne();
				k.scalar.Sub(&off);
			}
			k.offset.SetInt32(0);
			kangs_.push_back(k);
		}
	}
	else
	{
		// Independent random starts inside the window
		for (int i = 0; i < tc; i++)
		{
			Kangaroo k;
			k.wild = false;
			Int r = randomBelow(tameW);
			k.scalar.Set(&tameLo);
			k.scalar.Add(&r);
			k.offset.SetInt32(0);
			kangs_.push_back(k);
		}
	}

	// ---- Wild kangaroos ----
	vector<Int> offs;
	wildDelta_.SetInt32(0);        // step between neighbouring starts (0 = random)
	if (cfg_.wildMode == 0)
	{
		// Symmetric offsets around Q: 0, +d, -d, +2d, -2d, ... The step is
		//   * cfg_.wildStepAbs, when set: d itself (absolute units), e.g. d = 2
		//     puts the starts at x, x±2, x±4, …;
		//   * otherwise the classic d = W / ceil(Wild/2) (same rule as the web
		//     version) or an explicit d = W / wildStepDiv from the dropdown.
		offs.push_back(Int((int64_t)0));
		if (wc > 1)
		{
			int half = (wc + 1) / 2;
			if (half < 1) half = 1;
			int div = (cfg_.wildStepDiv > 0) ? cfg_.wildStepDiv : half;
			Int delta;
			if (!cfg_.wildStepAbs.IsZero())
			{
				delta.Set(&cfg_.wildStepAbs);
				log("  Wild: смещения 0, ±d, ±2d… от Q, d = " + delta.GetBase10() +
					" (свой шаг)", SLOG_LINE);
				if (delta.IsGreater(&W))
					log("⚠ свой шаг больше диапазона W — стадо уходит далеко за "
						"[min,max)", SLOG_WARN);
			}
			else
			{
				delta.Set(&W);
				Int dv((uint64_t)div);
				delta.Div(&dv);
				if (delta.IsZero())
					delta.SetInt32(1);           // tiny range: keep starts distinct
				log("  Wild: смещения 0, ±d, ±2d… от Q, d = " + delta.GetBase10() +
					" (= W/" + std::to_string(div) + ")", SLOG_LINE);
			}
			wildDelta_.Set(&delta);      // regular step: points can be walked
			int step = 1;
			while ((int)offs.size() < wc)
			{
				Int d1(&delta);
				d1.Mult((uint64_t)step);
				offs.push_back(d1);
				if ((int)offs.size() < wc)
				{
					Int d2(&d1);
					d2.Neg();
					offs.push_back(d2);
				}
				step++;
			}
		}
	}
	else
	{
		// Independent random offsets in [0, W)
		for (int i = 0; i < wc; i++)
			offs.push_back(randomBelow(W));
	}

	for (int i = 0; i < wc; i++)
	{
		Kangaroo k;
		k.wild = true;
		k.offset.Set(&offs[i]);          // signed, used for the circle
		Int o(&offs[i]);
		o.Mod(&secp::N);
		if (o.IsNegative())
			o.Add(&secp::N);
		k.scalar.Set(&o);                // normalized, used for collision math
		kangs_.push_back(k);
	}

	// Print a few of the drawn values: two runs must never repeat them
	// (the seed comes from RDRAND / the OS CSPRNG, see Rng.h).
	rngTame_.clear();
	rngWild_.clear();
	if (cfg_.tameMode != 0)
	{
		int shown = 0;
		for (size_t i = 0; i < kangs_.size() && shown < 2; i++)
			if (!kangs_[i].wild)
			{
				rngTame_ += (rngTame_.empty() ? "" : ", ") + kangs_[i].scalar.GetBase10();
				shown++;
			}
	}
	if (cfg_.wildMode != 0)
	{
		int shown = 0;
		for (size_t i = 0; i < kangs_.size() && shown < 2; i++)
			if (kangs_[i].wild)
			{
				rngWild_ += (rngWild_.empty() ? "" : ", ") + kangs_[i].offset.GetBase10();
				shown++;
			}
	}
}

bool Solver::uploadEngine(string& err)
{
	engine_.reset();
	engineIsGpu_ = false;

	if (cfg_.useGpu)
	{
		string gerr;
		IJumper* g = CreateGpuJumper(cfg_.deviceId, (int)kangs_.size(),
			cfg_.jumpsPerStep > 0 ? cfg_.jumpsPerStep : 256, gerr);
		if (g)
		{
			engine_.reset(g);
			engineIsGpu_ = true;
		}
		else
		{
			log("⚠ GPU недоступен (" + gerr + "). Используется CPU.", SLOG_WARN);
		}
	}
	if (!engine_)
		engine_.reset(CreateCpuJumper());

	vector<KangState> st(kangs_.size());
	for (size_t i = 0; i < kangs_.size(); i++)
	{
		memcpy(st[i].x, kangs_[i].x, 32);
		memcpy(st[i].y, kangs_[i].y, 32);
	}

	if (!engine_->setTable(jumpExp_.data(), (int)jumpExp_.size(), bucketMode_))
		log(" движок не поддерживает выборку по таблице — используется low32(x) mod K", SLOG_WARN);
	if (!jumpScalar_.empty() &&
		!engine_->setScalars(jumpScalar_.data(), (int)jumpExp_.size()))
		log(" движок не поддерживает произвольные скаляры — прыжки будут как 2^e", SLOG_WARN);
	if (!engine_->upload(st.data(), (int)st.size(), jumpX_.data(), jumpY_.data(), cfg_.K, err))
		return false;

	gpuDp_ = engineIsGpu_ && cfg_.dpOnGpu;
	if (engineIsGpu_)
		engine_->setBatchMode(cfg_.gpuBatch);
	return true;
}

bool Solver::init(string& err)
{
	secp::Init();

	Q_.x.Set(&cfg_.Qx);
	Q_.y.Set(&cfg_.Qy);
	Q_.infinity = false;
	secp::Normalize(Q_.x);
	secp::Normalize(Q_.y);

	if (!secp::OnCurve(Q_))
	{
		err = "точка Q не лежит на кривой secp256k1";
		return false;
	}

	Int W;
	W.Sub(&cfg_.rangeMax, &cfg_.rangeMin);
	if (!W.IsStrictPositive())
	{
		err = "некорректный диапазон: требуется max > min";
		return false;
	}
	if (cfg_.hasXHint)
	{
		if (cfg_.xHint.IsLower(&cfg_.rangeMin) || cfg_.xHint.IsGreaterOrEqual(&cfg_.rangeMax))
		{
			err = "приватный ключ вне диапазона [min, max)";
			return false;
		}
	}

	if (cfg_.K < 2 || cfg_.K > 256)
	{
		err = "K должно быть в диапазоне 2..256";
		return false;
	}
	if (cfg_.dpBits < 0) cfg_.dpBits = 0;
	if (cfg_.dpBits > 63) cfg_.dpBits = 63;
	if (cfg_.jumpsPerStep < 1) cfg_.jumpsPerStep = 1;
	if (cfg_.jumpsPerStep > 2000000000) cfg_.jumpsPerStep = 2000000000;

	if (cfg_.tameCount < 1) cfg_.tameCount = 1;
	if (cfg_.wildCount < 1) cfg_.wildCount = 1;
	// No 65536 herd cap any more: the herds are only bounded by memory. The
	// guard below is a sanity limit (~4M kangaroos, ~1 GB of host state).
	if ((int64_t)cfg_.tameCount + (int64_t)cfg_.wildCount > 4000000)
	{
		log(" стадо больше 4 000 000 кенгуру — лишние Wild отброшены (память)", SLOG_WARN);
		cfg_.wildCount = 4000000 - cfg_.tameCount;
		if (cfg_.wildCount < 1) { cfg_.wildCount = 1; cfg_.tameCount = 3999999; }
	}

	// GPU-DP: keep the number of DP hits per launch reasonable, otherwise the
	// CPU would drown in map insertions (especially with dpBit = 0).
	if (cfg_.dpOnGpu && cfg_.useGpu)
	{
		uint64_t pts = (uint64_t)(cfg_.tameCount + cfg_.wildCount) * (uint64_t)cfg_.jumpsPerStep;
		int minDp = 0;
		while (minDp < 32 && (pts >> minDp) > 1000000ULL)
			minDp++;
		if (cfg_.dpBits < minDp)
		{
			log(" dpBit поднят до " + std::to_string(minDp) +
				" для GPU-DP (иначе слишком много DP-точек на шаг)", SLOG_WARN);
			cfg_.dpBits = minDp;
		}
	}

	// With "split J" off one kernel launch performs N*J jumps: warn when that is
	// likely to trip the driver watchdog (default TDR limit ~2 s).
	if (cfg_.useGpu && cfg_.dpOnGpu && !cfg_.tdrSplit)
	{
		double perStep = (double)((int64_t)cfg_.tameCount + (int64_t)cfg_.wildCount) *
			(double)cfg_.jumpsPerStep;
		double est = perStep / 4.0e8;            // ~400 M jumps/s, mid-range GPU
		if (est > 1.5)
			log(" один запуск ядра = " + fmtNum(perStep) + " прыжков ≈ " + fmtTime(est) +
				" — возможен таймаут драйвера (TDR): уменьшите прыж/шаг или включите «дробить J»",
				SLOG_WARN);
	}

	buildJumpTable();
	buildStarts();

	// clz sees 64 bits of x => buckets 0..64 (позиции 1..65); a longer table can
	// not be reached, so say it out loud instead of silently wasting entries.
	if (bucketMode_ == 1 && cfg_.K > 65)
		log(" правило clz покрывает только 65 позиций (0…64) — позиции 66…" +
			std::to_string(cfg_.K) + " не используются (меньше средний прыжок)",
			SLOG_WARN);

	K_ = (uint32_t)cfg_.K;
	Kmagic_ = (0x100000000ULL + (uint64_t)K_ - 1ULL) / (uint64_t)K_;

	// Build the initial affine points.
	// Points are generated incrementally (one EC addition per kangaroo) so a
	// herd of hundreds of kangaroos is initialized in a few milliseconds.
	vector<KangState> states(kangs_.size());

	if (cfg_.tameMode != 0 || cfg_.wildMode != 0)
	{
		log(" Инициализация случайных стартов (" + std::to_string(kangs_.size()) +
			" кенгуру) — может занять несколько секунд…", SLOG_INFO);
	}

	auto fillState = [&](size_t idx, ECPoint& P) -> bool
	{
		if (P.infinity)
			return false;
		secp::Normalize(P.x);
		secp::Normalize(P.y);
		for (int l = 0; l < 4; l++)
		{
			states[idx].x[l] = P.x.bits64[l];
			states[idx].y[l] = P.y.bits64[l];
			kangs_[idx].x[l] = states[idx].x[l];
			kangs_[idx].y[l] = states[idx].y[l];
		}
		memset(kangs_[idx].track, 0, 32);
		return true;
	};

	// Tame: tameLo + i*step*G (evenly spaced inside the window) or s_i*G
	// (random starts, kangs_[i].scalar already inside the window)
	const int tc = cfg_.tameCount;
	if (cfg_.tameMode == 0)
	{
		Int tameLo, tameHi;
		tameWindow(tameLo, tameHi);
		Int winW;
		winW.Sub(&tameHi, &tameLo);

		Int base;
		base.Set(&tameLo);
		if (!cfg_.dirR)
		{
			base.Set(&tameHi);
			base.SubOne();
		}
		Int tstep;
		tstep.SetInt32(0);
		if (tc > 1)
		{
			tstep.Set(&winW);
			Int dv((uint64_t)tc);
			tstep.Div(&dv);
		}
		ECPoint P = secp::GetPub(base);
		ECPoint S = secp::GetPub(tstep);
		if (!cfg_.dirR)
			S = secp::Neg(S);
		for (int i = 0; i < tc; i++)
		{
			if (i > 0)
				P = secp::Add(P, S);
			if (!fillState((size_t)i, P))
			{
				err = "стартовая точка Tame равна бесконечности";
				return false;
			}
		}
	}
	else
	{
		for (int i = 0; i < tc; i++)
		{
			ECPoint P = secp::GetPub(kangs_[i].scalar);
			if (!fillState((size_t)i, P))
			{
				err = "стартовая точка Tame равна бесконечности";
				return false;
			}
		}
	}

	// Wild: Q + offset*G. The offsets are built above (symmetric around x inside
	// the range, or random) - one source of truth for both the engine and the
	// collision math. For a regular layout the start points are walked with one
	// EC addition per kangaroo instead of a full k*G each (that was the main cost
	// of "Initializing..." with big herds).
	const int wc = cfg_.wildCount;
	if (!wildDelta_.IsZero() && wc > 1)
	{
		ECPoint dG = secp::GetPub(wildDelta_);
		ECPoint ndG = secp::Neg(dG);
		ECPoint pPos = Q_;
		ECPoint pNeg = Q_;
		ECPoint q0 = Q_;
		if (!fillState((size_t)tc, q0))         // offset 0
		{
			err = "стартовая точка Wild равна бесконечности";
			return false;
		}
		for (int i = 1; i < wc; )
		{
			pPos = secp::Add(pPos, dG);         // +k*d
			if (!fillState((size_t)tc + (size_t)i, pPos))
			{
				err = "стартовая точка Wild равна бесконечности";
				return false;
			}
			i++;
			if (i < wc)
			{
				pNeg = secp::Add(pNeg, ndG);    // -k*d
				if (!fillState((size_t)tc + (size_t)i, pNeg))
				{
					err = "стартовая точка Wild равна бесконечности";
					return false;
				}
				i++;
			}
		}
	}
	else
	{
		for (int i = 0; i < wc; i++)
		{
			ECPoint og = secp::GetPub(kangs_[(size_t)tc + (size_t)i].offset);
			ECPoint P = secp::Add(Q_, og);
			if (!fillState((size_t)tc + (size_t)i, P))
			{
				err = "стартовая точка Wild равна бесконечности";
				return false;
			}
		}
	}

	tameMap_.clear();
	wildMap_.clear();

	// Starting points can be distinguished points too.
	for (size_t i = 0; i < kangs_.size(); i++)
	{
		if (!isDP(states[i].x))
			continue;
		XKey key;
		memcpy(key.w, states[i].x, 32);
		TrackEntry e;
		memcpy(e.track, kangs_[i].track, 32);
		e.idx = (int32_t)i;
		if (kangs_[i].wild)
			wildMap_[key] = e;
		else
			tameMap_[key] = e;
	}

	// Theory / estimates
	int bits = W.GetBitLength();
	if (bits <= 53)
		sqrtW_ = std::sqrt(W.ToDouble());
	else
		sqrtW_ = std::pow(2.0, bits / 2.0);

	const int n = (int)kangs_.size();
	// Birthday bound: total ~2*sqrt(W) jumps plus the DP tail.
	expJumps_ = 2.0 * sqrtW_ + 0.5 * (double)n * std::pow(2.0, (double)cfg_.dpBits);
	expIter_ = expJumps_ / (double)n;
	expMem_ = 2.0 * sqrtW_ * std::sqrt((double)n) / std::pow(2.0, (double)cfg_.dpBits);

	return uploadEngine(err);
}

// ---------------------------------------------------------------------------
// Per-point CPU work: track update, DP filter, DP maps, collisions
// ---------------------------------------------------------------------------

bool Solver::isDP(const uint64_t* x) const
{
	const int dp = cfg_.dpBits;
	if (dp <= 0) return true;
	if (dp >= 256)
		return (x[0] | x[1] | x[2] | x[3]) == 0;
	int full = dp / 64;
	int rem = dp % 64;
	for (int i = 0; i < full; i++)
		if (x[i]) return false;
	if (rem)
	{
		uint64_t mask = (1ULL << rem) - 1ULL;
		if (x[full] & mask) return false;
	}
	return true;
}

void Solver::addJumpScalar(uint64_t* track, uint32_t bucket) const
{
	if (!jumpScalar_.empty() && (size_t)bucket * 4 + 4 <= jumpScalar_.size())
	{
		add4(track, track, &jumpScalar_[(size_t)bucket * 4]);
		return;
	}
	uint32_t e = ((size_t)bucket < jumpExp_.size()) ? jumpExp_[(size_t)bucket] : bucket;
	int limb = (int)(e >> 6);
	int off = (int)(e & 63);
	uint64_t carry = 1ULL << off;
	for (int i = limb; i < 4 && carry; i++)
	{
		uint64_t old = track[i];
		track[i] = old + carry;
		carry = (track[i] < old) ? 1ULL : 0ULL;
	}
}

uint32_t Solver::bucketOf(const uint64_t* x, int64_t j) const
{
	const uint32_t lo = (uint32_t)(x[0] & 0xFFFFFFFFULL);
	switch (bucketMode_)
	{
	case 1:
	{
		// geometric: bucket = leading zeros of the low 64 bits (0..64), so K up
		// to 65 is fully reachable; P(b) = 2^-(b+1)
		uint64_t v = x[0];
		uint32_t z = 64;
		if (v != 0)
		{
			z = 0;
			while ((v & 0x8000000000000000ULL) == 0)
			{
				v <<= 1;
				z++;
			}
		}
		return (z < K_) ? z : (K_ - 1);
	}
	case 2:
	{
		// hash of x (same mix as the CUDA kernel)
		uint64_t h = x[0] ^ (x[0] >> 29) ^ (x[1] * 0x9E3779B97F4A7C15ULL);
		h ^= h >> 33;
		h *= 0xFF51AFD7ED558CCDULL;
		h ^= h >> 29;
		return (uint32_t)(h % (uint64_t)K_);
	}
	case 3:
	{
		// two halves of the table alternate by jump parity
		uint32_t half = (uint32_t)(K_ / 2);
		if (half < 1) half = 1;
		return (lo % half) + ((j & 1) ? half : 0u);
	}
	case 4:
		// bits 32..63: do not intersect the DP filter (which uses the low bits)
		return (uint32_t)((x[0] >> 32) % (uint64_t)K_);
	case 5:
		return (uint32_t)((x[0] ^ x[1] ^ x[2] ^ x[3]) % (uint64_t)K_);
	case 6:
		return (uint32_t)((uint64_t)(popcount64(x[0]) + popcount64(x[1]) +
			popcount64(x[2]) + popcount64(x[3])) % (uint64_t)K_);
	case 7:
	{
		// golden-ratio (Fibonacci) hashing of the low limb
		uint64_t h = x[0] * 0x9E3779B97F4A7C15ULL;
		h ^= h >> 32;
		return (uint32_t)(h % (uint64_t)K_);
	}
	default:
		break;
	}
	uint64_t q = ((uint64_t)lo * Kmagic_) >> 32;
	int64_t r = (int64_t)lo - (int64_t)(q * (uint64_t)K_);
	if (r < 0)
		r += (int64_t)K_;
	return (uint32_t)r;
}

// Returns v as a fraction of [min, max): 0..1. Values outside are pinned to
// the edges (0 below min, 1 at/above max) - the same clamping the web version
// does in scalarToAngle(), so a kangaroo that walked out of the range is still
// visible on the circle (at the "min"/"max" seam) instead of disappearing.
double Solver::fracPos(Int& v)
{
	if (v.IsLower(&cfg_.rangeMin))
		return 0.0;
	if (v.IsGreaterOrEqual(&cfg_.rangeMax))
		return 1.0;

	Int num;
	num.Sub(&v, &cfg_.rangeMin);
	Int W;
	W.Sub(&cfg_.rangeMax, &cfg_.rangeMin);

	int bits = W.GetBitLength();
	int shift = bits > 50 ? bits - 50 : 0;
	Int n2(&num);
	Int w2(&W);
	if (shift > 0)
	{
		n2.ShiftR((uint32_t)shift);
		w2.ShiftR((uint32_t)shift);
	}
	double dw = w2.ToDouble();
	if (!(dw > 0.0))
		return -1.0;
	double f = n2.ToDouble() / dw;
	if (!(f >= 0.0)) f = 0.0;
	if (f > 1.0) f = 1.0;
	return f;
}

void Solver::fillPositions(SolverStats& s)
{
	const size_t n = kangs_.size();
	s.tamePos.clear();
	s.wildPos.clear();

	// Only a sample is computed: the circle cannot show more than a few thousand
	// dots anyway, and this keeps the solver thread responsive. The sample is
	// *compacted* (no "-1 holes"), so the GUI can draw every entry it gets —
	// previously the GUI thinned the (partly empty) array again with its own
	// stride, and whenever the two strides did not line up the circle looked
	// randomly sparse. The stride must be ODD: the symmetric Wild offsets
	// alternate +/- by parity, so an even stride would always pick the same wing.
	const int budget = circleSamples_.load();
	// The budget is "per herd": kangs_ holds tame + wild together, so the stride
	// is derived from the bigger herd (normally both are equal).
	size_t herd = (size_t)std::max(cfg_.tameCount, cfg_.wildCount);
	if (herd == 0)
		herd = n / 2;
	size_t stride = (budget > 0 && herd > (size_t)budget) ? (herd / (size_t)budget) : 1;
	if ((stride & 1) == 0)
		stride++;

	const size_t est = (n + stride - 1) / stride;
	s.tamePos.reserve(est);
	s.wildPos.reserve(est);

	for (size_t i = 0; i < n; i += stride)
	{
		Int t;
		limbsToInt(kangs_[i].track, t);

		if (!kangs_[i].wild)
		{
			// tame position = start + sign*track
			Int pos(&kangs_[i].scalar);
			if (cfg_.dirR)
				pos.Add(&t);
			else
				pos.Sub(&t);
			s.tamePos.push_back((float)fracPos(pos));
		}
		else if (cfg_.hasXHint)
		{
			// wild position = x + offset + sign*track
			Int pos(&cfg_.xHint);
			pos.Add(&kangs_[i].offset);
			if (cfg_.dirR)
				pos.Add(&t);
			else
				pos.Sub(&t);
			s.wildPos.push_back((float)fracPos(pos));
		}
	}

	if (cfg_.hasXHint)
	{
		Int xh(&cfg_.xHint);
		s.xPos = (float)fracPos(xh);
	}

	// ---- absolute position modulo the group order N (power-of-two sectors) ----
	// Sector k contains values with bit length k (2^(k-1) <= pos < 2^k), so the
	// bar covers the whole group [1, N) from end to end. Walks in the L
	// direction go below 0 and wrap around to the top of the axis (near N) —
	// exactly as in the group.
	const uint64_t* N4 = secp::N.bits64;
	s.gTame.assign(256, 0);
	s.gWild.assign(256, 0);
	for (size_t i = 0; i < n; i++)
	{
		uint64_t v[4];
		bool known = true;
		if (kangs_[i].wild)
		{
			if (cfg_.hasXHint)
			{
				add4(v, cfg_.xHint.bits64, kangs_[i].offset.bits64);
				if (v[3] & 0x8000000000000000ULL)
					add4(v, v, N4);          // negative offset -> back into [0, N)
			}
			else
			{
				// no public key: only the walk length is known
				memcpy(v, kangs_[i].offset.bits64, 32);
				known = false;
			}
		}
		else
		{
			memcpy(v, kangs_[i].scalar.bits64, 32);
		}

		if (cfg_.dirR)
		{
			add4(v, v, kangs_[i].track);
			if (known && cmp4(v, N4) >= 0)
				sub4(v, v, N4);              // keep it inside [0, N)
		}
		else
		{
			if (sub4(v, v, kangs_[i].track) && known)
				add4(v, v, N4);              // crossed 0 -> wrap to the top
		}

		int b = bitLen4(v);
		if (b > 255) b = 255;
		{
			// out-of-range counter (mod N position vs [min, max)) for the legend
			Int vInt;
			limbsToInt(v, vInt);
			bool outside = vInt.IsLower(&cfg_.rangeMin) ||
				vInt.IsGreaterOrEqual(&cfg_.rangeMax);
			if (kangs_[i].wild)
			{
				if (outside && known) s.wildOutside++;
				s.gWild[(size_t)b]++;
			}
			else
			{
				if (outside) s.tameOutside++;
				s.gTame[(size_t)b]++;
			}
		}
	}
}

void Solver::postStats(uint64_t iterations, uint64_t jumps, double elapsed, bool force)
{
	(void)force;
	SolverStats s;
	s.iterations = iterations;
	s.jumps = jumps;
	s.elapsed = elapsed;
	s.speed = elapsed > 1e-9 ? jumps / elapsed : 0.0;
	s.tameEntries = tameMap_.size();
	s.wildEntries = wildMap_.size();
	s.gpu = engineIsGpu_;
	double target = expIter_ > 0 ? expIter_ : (double)cfg_.maxIter;
	if (target < 1.0) target = 1.0;
	s.percent = 100.0 * (double)iterations / target;
	if (s.percent > 100.0) s.percent = 100.0;
	if (s.speed > 1.0)
	{
		double remain = target - (double)iterations;
		if (remain < 0) remain = 0;
		s.etaSec = remain * (double)kangs_.size() / s.speed;
	}
	else
	{
		s.etaSec = -1.0;
	}
	if (gpuDp_ && engine_)
	{
		// the device owns the tracks in GPU-DP mode: refresh for the circle
		std::vector<uint64_t> tr(kangs_.size() * 4);
		if (engine_->readTracks(tr.data(), (int)kangs_.size()))
		{
			for (size_t i = 0; i < kangs_.size(); i++)
				memcpy(kangs_[i].track, tr.data() + i * 4, 32);
		}
	}
	fillPositions(s);
	if (stats_)
		stats_(s);
}

static void orderNormalize(Int& v)
{
	v.Mod(&secp::N);
}

bool Solver::processPoint(int idx, const uint64_t* x, const uint64_t* track)
{
	if (!isDP(x))
		return false;
	return processDpHit(idx, x, track);
}

bool Solver::processDpHit(int idx, const uint64_t* x, const uint64_t* track)
{
	XKey key;
	memcpy(key.w, x, 32);

	TrackEntry e;
	memcpy(e.track, track, 32);
	e.idx = (int32_t)idx;

	if (kangs_[idx].wild)
	{
		auto it = tameMap_.find(key);
		if (it != tameMap_.end())
		{
			if (verifyHit(it->second.track, it->second.idx, track, idx))
				return true;
		}
		wildMap_[key] = e;
	}
	else
	{
		auto it = wildMap_.find(key);
		if (it != wildMap_.end())
		{
			if (verifyHit(track, idx, it->second.track, it->second.idx))
				return true;
		}
		tameMap_[key] = e;
	}
	return false;
}

bool Solver::verifyHit(const uint64_t* tameTrack, int tameIdx,
	const uint64_t* wildTrack, int wildIdx)
{
	// tEff = tameStart + sign * tameTrack   (mod N)
	Int tEff(&kangs_[tameIdx].scalar);
	Int tr;
	limbsToInt(tameTrack, tr);
	tr.Mod(&secp::N);
	if (cfg_.dirR)
		tEff.ModAddK1order(&tr);
	else
		tEff.ModSubK1order(&tr);
	orderNormalize(tEff);

	// sign * wildTrack
	Int wtr;
	limbsToInt(wildTrack, wtr);
	wtr.Mod(&secp::N);
	Int signedW(&wtr);
	if (!cfg_.dirR)
		signedW.ModNegK1order();
	orderNormalize(signedW);

	Int woff(&kangs_[wildIdx].scalar);   // offset in [0,N)

	// x = tEff - sign*wTrack - offset            (same Y)
	Int c1(&tEff);
	c1.ModSubK1order(&signedW);
	c1.ModSubK1order(&woff);
	orderNormalize(c1);

	// x = -tEff - sign*wTrack - offset           (opposite Y)
	Int c2(&tEff);
	c2.ModNegK1order();
	c2.ModSubK1order(&signedW);
	c2.ModSubK1order(&woff);
	orderNormalize(c2);

	for (int i = 0; i < 2; i++)
	{
		Int& cand = (i == 0) ? c1 : c2;
		if (cand.IsZero())
			continue;
		ECPoint P = secp::GetPub(cand);
		if (!P.infinity && P.equals(Q_))
		{
			foundKey_.Set(&cand);
			return true;
		}
	}
	return false;
}
// ---------------------------------------------------------------------------
// Self test of the curve arithmetic
// ---------------------------------------------------------------------------

static bool ecSelfTest(std::string& why)
{
	ECPoint g2 = secp::Double(secp::G);
	Int ex, ey;
	ex.SetBase16("C6047F9441ED7D6D3045406E95C07CD85C778E4B8CEF3CA7ABAC09B95C709EE5");
	ey.SetBase16("1AE168FEA63DC339A3C58419466CEAEEF7F632653266D0E1236431A950CFE52A");
	if (!g2.x.IsEqual(&ex) || !g2.y.IsEqual(&ey))
	{
		why = "2G mismatch: x=0x" + g2.x.GetBase16() + " y=0x" + g2.y.GetBase16();
		return false;
	}
	if (!secp::OnCurve(g2))
	{
		why = "2G not on curve";
		return false;
	}

	ECPoint g4a = secp::Add(g2, g2);
	ECPoint g4b = secp::GetPub(Int((int64_t)4));
	if (!g4a.equals(g4b))
	{
		why = "2G+2G != 4G: x=0x" + g4a.x.GetBase16() + " vs 0x" + g4b.x.GetBase16();
		return false;
	}
	if (!secp::OnCurve(g4a))
	{
		why = "4G not on curve";
		return false;
	}

	Int y;
	if (!secp::GetY(secp::G.x, true, y))
	{
		why = "GetY(G.x, even) failed";
		return false;
	}
	if (y.IsEqual(&secp::G.y))
		return true;
	if (y.IsEven())
		return true;
	why = "GetY(G.x, even) returned odd y=0x" + y.GetBase16();
	return false;
}

// ---------------------------------------------------------------------------
// Report
// ---------------------------------------------------------------------------

void Solver::logReport()
{
	log("═══ ЛЕГЕНДА ═══", SLOG_LEGEND);
	log("  x        приватный ключ (скаляр), Q = x·G", SLOG_LEGEND);
	log("  K        размер таблицы прыжков, ср. прыжок = 2^K / K", SLOG_LEGEND);
	log("  dpBit    фильтр DP: младшие dpBit бит X должны быть нулевыми", SLOG_LEGEND);
	log("  Tame     «ручные» кенгуру (стартуют из диапазона)", SLOG_LEGEND);
	log("  Wild     «дикие» кенгуру (стартуют из Q + offset·G)", SLOG_LEGEND);
	log("  GPU      считает точки (прыжки), CPU — DP и коллизии", SLOG_LEGEND);
	log("", SLOG_LINE);

	Int W;
	W.Sub(&cfg_.rangeMax, &cfg_.rangeMin);
	int bits = W.GetBitLength();

	log(line('-', 60), SLOG_SEP);
	log(" 1. ВХОДНЫЕ ДАННЫЕ", SLOG_HEAD);
	log(line('-', 60), SLOG_SEP);
	log("  Q.X          = " + hex0x(Q_.x), SLOG_LINE);
	log("  Q.Y          = " + hex0x(Q_.y), SLOG_LINE);
	log("  Q.Y чётность = " + string(Q_.y.IsEven() ? "чётный" : "нечётный"), SLOG_LINE);
	log("  Q на кривой  = ✓", SLOG_OK);
	if (cfg_.hasXHint)
	{
		Int xh(&cfg_.xHint);
		log("  x (подсказка)= " + xh.GetBase10() + "  (0x" + xh.GetBase16() + ", бит: " +
			std::to_string(xh.GetBitLength()) + ")", SLOG_LINE);
	}

	log("", SLOG_LINE);
	log(line('-', 60), SLOG_SEP);
	log(" 2. ДИАПАЗОН ПОИСКА", SLOG_HEAD);
	log(line('-', 60), SLOG_SEP);
	log("  min = " + cfg_.rangeMin.GetBase10(), SLOG_LINE);
	log("  max = " + cfg_.rangeMax.GetBase10() + "  (не включая)", SLOG_LINE);
	log("  W   = " + W.GetBase10() + "  (≈ 2^" + std::to_string(bits) + ")", SLOG_LINE);
	char buf[128];
	snprintf(buf, sizeof(buf), "  √W  ≈ %.4e", sqrtW_);
	log(buf, SLOG_LINE);

	log("", SLOG_LINE);
	log(line('-', 60), SLOG_SEP);
	log(" 3. ПАРАМЕТРЫ АЛГОРИТМА", SLOG_HEAD);
	log(line('-', 60), SLOG_SEP);
	log(string("  направление  = ") + (cfg_.dirR ? "R (вверх)" : "L (вниз)"), SLOG_LINE);
	log("  K            = " + std::to_string(cfg_.K), SLOG_LINE);
	snprintf(buf, sizeof(buf), "  ср. прыжок   = 2^%d/%d = %.1f", cfg_.K, cfg_.K,
		std::pow(2.0, (double)cfg_.K) / (double)cfg_.K);
	log(buf, SLOG_LINE);
	log("  dpBit        = " + std::to_string(cfg_.dpBits) +
		"  (вероятность DP = 1/" + fmtNum(std::pow(2.0, (double)cfg_.dpBits)) + ")", SLOG_LINE);
	log("  MAX_ITER     = " + std::to_string(cfg_.maxIter), SLOG_LINE);
	log("  Tame / Wild  = " + std::to_string(cfg_.tameCount) + " / " + std::to_string(cfg_.wildCount), SLOG_LINE);
	{
		std::string tameModeText = (cfg_.tameMode == 0) ? "равномерно" : "случайные старты";
		if (cfg_.tameSpanEighths < 8 || cfg_.tameStartEighths > 0)
			tameModeText += ", окно " + std::to_string(cfg_.tameSpanEighths) +
				"/8 диапазона от " + std::to_string(cfg_.tameStartEighths) + "/8";
		else
			tameModeText += " по всему диапазону";
		log("  режим Tame   = " + tameModeText, SLOG_LINE);
	}
	{
		std::string wildModeText;
		if (cfg_.wildMode != 0)
			wildModeText = "случайные смещения";
		else if (!cfg_.wildStepAbs.IsZero())
			wildModeText = "симметрично, свой шаг d = " + cfg_.wildStepAbs.GetBase10();
		else if (cfg_.wildStepDiv > 0)
			wildModeText = "симметрично, свой шаг d = W/" +
				std::to_string(cfg_.wildStepDiv);
		else
			wildModeText = "симметричные смещения от Q (0, ±d, ±2d…; d = W/ceil(Wild/2))";
		log("  режим Wild   = " + wildModeText, SLOG_LINE);
	}
	log("  прыжков/шаг  = " + std::to_string(cfg_.jumpsPerStep), SLOG_LINE);
	{
		char rbuf[96];
		snprintf(rbuf, sizeof(rbuf), "0x%016llX", (unsigned long long)rng_.seed());
		log("  ГСЧ          = " + string(rng_.sourceName()) + " (" +
			string(RngModeName(rng_.mode())) + "), seed = " + rbuf, SLOG_LINE);
	}
	if (!rngTame_.empty())
		log("  ГСЧ tame     = " + rngTame_, SLOG_LINE);
	if (!rngWild_.empty())
		log("  ГСЧ wild off = " + rngWild_, SLOG_LINE);
	log("  таблица      = " + string(tableShapeText(tableShape_)) +
		", выбор = " + bucketRuleText(bucketMode_) +
		", позиций " + std::to_string((int)jumpExp_.size()) +
		(jumpScalar_.empty() ? "" : ", произвольные скаляры") +
		(cfg_.tableExp.size() == jumpExp_.size() || !cfg_.tableScalar.empty() ?
			" (правка вручную)" : ""), SLOG_LINE);
	{
		// sanity: a jump bigger than the whole interval throws the herd out of
		// [min,max) (classic choice: 2^K ~ sqrt(W), i.e. K ~ bits/2 - 1)
		Int W;
		W.Sub(&cfg_.rangeMax, &cfg_.rangeMin);
		const int wb = W.GetBitLength();
		int mb = 0;
		for (Int& s : jumpInt_)
		{
			const int b = s.GetBitLength();
			if (b > mb) mb = b;
		}
		if (mb > 0 && wb > 0 && mb > wb && jumpScalar_.empty())
			log(" ⚠ прыжок 2^" + std::to_string(mb - 1) + " больше диапазона 2^" +
				std::to_string(wb) + " — кенгуру выпрыгивают из [min,max); K ≈ " +
				std::to_string(std::max(4, wb / 2 - 1)) +
				" или таблица «2^i с потолком»", SLOG_WARN);
	}

	log("", SLOG_LINE);
	log(line('-', 60), SLOG_SEP);
	log(" 4. ОЖИДАНИЕ (теория)", SLOG_HEAD);
	log(line('-', 60), SLOG_SEP);
	log("  E[jumps]   ≈ " + fmtNum(expJumps_), SLOG_LINE);
	log("  E[iter]    ≈ " + fmtNum(expIter_), SLOG_LINE);
	log("  E[memory]  ≈ " + fmtNum(expMem_) + " записей (~" + fmtBytes(expMem_ * 120.0) + ")", SLOG_LINE);
	log("", SLOG_LINE);
}


void Solver::logResult(const SolverResult& r)
{
	char buf[256];
	log("", SLOG_LINE);
	log(line('-', 60), SLOG_SEP);
	log(" 5. РЕЗУЛЬТАТ", SLOG_HEAD);
	log(line('-', 60), SLOG_SEP);
	log("  tameMap = " + std::to_string(r.tameEntries) + " записей", SLOG_LINE);
	log("  wildMap = " + std::to_string(r.wildEntries) + " записей", SLOG_LINE);

	if (r.error)
	{
		log("✗ ОШИБКА: " + r.errorMsg, SLOG_ERR);
		return;
	}
	if (!r.found)
	{
		log("✗ НЕ НАЙДЕНО", SLOG_ERR);
		log("  итераций = " + fmtNum((double)r.iterations) +
			", прыжков = " + fmtNum((double)r.jumps), SLOG_LINE);
		snprintf(buf, sizeof(buf), "  время = %s, скорость = %s/с",
			fmtTime(r.elapsed).c_str(), fmtNum(r.speed).c_str());
		log(buf, SLOG_LINE);
		log("  причина: " + string(r.stopped ? "остановлено пользователем" : "исчерпан MAX_ITER"), SLOG_WARN);
		log("  что делать: увеличить MAX_ITER, перезапустить, проверить x и [min,max)", SLOG_INFO);
		return;
	}

	Int k((Int*)&r.key);
	log("✓ НАЙДЕНО", SLOG_FOUND);
	log("  x (dec) = " + k.GetBase10(), SLOG_FOUND);
	log("  x (hex) = 0x" + k.GetBase16(), SLOG_FOUND);
	log(string("  GetPub(x) = Q : ") + (r.verifyOK ? "✓" : "✗"), r.verifyOK ? SLOG_OK : SLOG_ERR);
	if (cfg_.hasXHint)
		log(string("  x == подсказка : ") + (r.hintMatch ? "✓" : "✗"), r.hintMatch ? SLOG_OK : SLOG_WARN);
	log(string("  x в [min,max)  : ") + (r.inRange ? "✓" : "✗"), r.inRange ? SLOG_OK : SLOG_WARN);

	log("", SLOG_LINE);
	log("  итераций = " + fmtNum((double)r.iterations) +
		", прыжков = " + fmtNum((double)r.jumps), SLOG_LINE);
	snprintf(buf, sizeof(buf), "  время = %s, скорость = %s/с",
		fmtTime(r.elapsed).c_str(), fmtNum(r.speed).c_str());
	log(buf, SLOG_LINE);

	if (expIter_ > 0)
	{
		double rIter = (double)r.iterations / expIter_;
		double rJumps = (double)r.jumps / expJumps_;
		log("", SLOG_LINE);
		log(line('-', 60), SLOG_SEP);
		log(" 6. СРАВНЕНИЕ С ТЕОРИЕЙ", SLOG_HEAD);
		log(line('-', 60), SLOG_SEP);
		snprintf(buf, sizeof(buf), "  итерации: ожидалось %s, факт %s (×%.2f)",
			fmtNum(expIter_).c_str(), fmtNum((double)r.iterations).c_str(), rIter);
		log(buf, SLOG_LINE);
		snprintf(buf, sizeof(buf), "  прыжки  : ожидалось %s, факт %s (×%.2f)",
			fmtNum(expJumps_).c_str(), fmtNum((double)r.jumps).c_str(), rJumps);
		log(buf, SLOG_LINE);
		bool okI = rIter > 0.2 && rIter < 5.0;
		log(string("  вердикт: ") + (okI ? "✓ в пределах ожидаемого" : "⚠ вне ожидаемого диапазона"),
			okI ? SLOG_OK : SLOG_WARN);
	}
}


// ---------------------------------------------------------------------------
// Main loop
// ---------------------------------------------------------------------------

SolverResult Solver::execute()
{
	SolverResult r;
	string err;
	double tInit = nowSeconds();
	std::string ecWhy;

	if (!ecSelfTest(ecWhy))
	{
		r.error = true;
		r.errorMsg = "self-test кривой secp256k1 не пройден: " + ecWhy;
		log("✗ " + r.errorMsg, SLOG_ERR);
		return r;
	}

	if (!init(err))
	{
		r.error = true;
		r.errorMsg = err;
		log("✗ " + err, SLOG_ERR);
		postStats(0, 0, nowSeconds() - tInit, true);
		return r;
	}

	logReport();
	log(" Движок: " + string(engine_->name()), SLOG_INFO);
	if (engineIsGpu_)
	{
		if (gpuDp_)
		{
			string g = cfg_.gpuBatch < 0 ? string("auto") : std::to_string(cfg_.gpuBatch);
			log(" GPU считает прыжки и проверяет DP; на CPU идут только DP-точки, G=" + g, SLOG_OK);
		}
		else
			log(" GPU считает прыжки, CPU проверяет DP (шлются все точки)", SLOG_OK);
	}
	else
		log(" CPU выполняет и прыжки, и проверку DP (GPU отключён)", SLOG_WARN);
	log("", SLOG_LINE);

	const int n = (int)kangs_.size();
	const int J = cfg_.jumpsPerStep;
	// "jumps per step" is used exactly as set. By default a huge step is split
	// into several kernel launches (anti-TDR) and the CPU-DP buffer is capped at
	// 128 MB per call; the "split J" checkbox turns the GPU splitting off, then
	// one kernel launch performs all J jumps (watch out for the driver watchdog).
	int nSafe = n > 0 ? n : 1;
	int chunkGpu = cfg_.tdrSplit ? (int)(60000000ULL / (uint64_t)nSafe) : J;
	if (chunkGpu < 1) chunkGpu = 1;
	int chunkCpu = (int)((128ULL << 20) / (32ULL * (uint64_t)nSafe));
	if (chunkCpu < 1) chunkCpu = 1;
	uint64_t iterations = 0;
	double tStart = nowSeconds();
	double lastStats = -1e9;
	found_ = false;

	while (!stop_.load() && iterations < cfg_.maxIter)
	{
		if (gpuDp_)
		{
			// GPU filters DP and returns only hits (x + track + index); the launch
			// is split into chunks only to stay below the driver watchdog.
			int done = 0;
			bool fellBack = false;
			while (done < J && !stop_.load())
			{
				int cj = J - done;
				if (cj > chunkGpu) cj = chunkGpu;
				const DpHit* hits = nullptr;
				int cnt = engine_->stepDp(cj, cfg_.dpBits, &hits, err);
				if (cnt == -1)
				{
					log("⚠ GPU-DP недоступен (" + err + "), переключаюсь на DP на CPU", SLOG_WARN);
					gpuDp_ = false;
					fellBack = true;
					break;
				}
				if (cnt == -2)
				{
					r.error = true;
					r.errorMsg = err;
					break;
				}
				for (int h = 0; h < cnt; h++)
				{
					const DpHit& hit = hits[h];
					if (processDpHit((int)hit.idx, hit.x, hit.track))
					{
						found_ = true;
						iterations += (uint64_t)done + (uint64_t)hit.step + 1;
						break;
					}
				}
				done += cj;
				if (found_ || r.error)
					break;
			}
			if (fellBack)
				continue;                 // restart with DP on the CPU
			if (found_ || r.error)
				break;
			iterations += (uint64_t)J;
		}
		else
		{
		int done = 0;
		while (done < J && !stop_.load())
		{
		int cj = J - done;
		if (cj > chunkCpu) cj = chunkCpu;
		const uint64_t* out = engine_->step(cj, err);
		if (!out)
		{
			r.error = true;
			r.errorMsg = err;
			break;
		}

		for (int i = 0; i < n; i++)
		{
			uint64_t xprev[4];
			memcpy(xprev, kangs_[i].x, 32);
			const uint64_t* base = out + (size_t)i * (size_t)cj * 4;

			for (int j = 0; j < cj; j++)
			{
				const uint64_t* xa = base + (size_t)j * 4;
				if (limbsDead(xa))
				{
					r.error = true;
					r.errorMsg = "вырожденный прыжок (P == ±J)";
					break;
				}

				uint32_t b = bucketOf(xprev, (int64_t)done + (int64_t)j);
				addJumpScalar(kangs_[i].track, b);

				if (processPoint(i, xa, kangs_[i].track))
				{
					found_ = true;
					iterations += (uint64_t)(done + j + 1);
					break;
				}
				memcpy(xprev, xa, 32);
			}

			memcpy(kangs_[i].x, xprev, 32);
			if (found_ || r.error)
				break;
		}

		done += cj;
		if (found_ || r.error || stop_.load())
			break;
		}

		if (found_ || r.error)
			break;

		iterations += (uint64_t)J;
		}

		double now = nowSeconds();
		if (now - lastStats > 0.15)
		{
			lastStats = now;
			postStats(iterations, iterations * (uint64_t)n, now - tStart, true);
		}
	}

	double elapsed = nowSeconds() - tStart;
	if (elapsed < 1e-6) elapsed = 1e-6;

	r.iterations = iterations;
	r.jumps = iterations * (uint64_t)n;
	r.elapsed = elapsed;
	r.speed = (double)r.jumps / elapsed;
	r.tameEntries = tameMap_.size();
	r.wildEntries = wildMap_.size();
	r.stopped = stop_.load() && !found_ && !r.error;

	if (found_)
	{
		r.found = true;
		r.hasKey = true;
		r.key.Set(&foundKey_);
		ECPoint P = secp::GetPub(r.key);
		r.verifyOK = (!P.infinity && P.equals(Q_));
		r.inRange = !r.key.IsLower(&cfg_.rangeMin) && r.key.IsLower(&cfg_.rangeMax);
		if (cfg_.hasXHint)
			r.hintMatch = r.key.IsEqual(&cfg_.xHint);
	}

	postStats(iterations, r.jumps, elapsed, true);
	logResult(r);
	return r;
}


