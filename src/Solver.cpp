#include "Solver.h"
#include "GpuInfo.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <chrono>
#include <sstream>
#include <mutex>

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
		static string dyn[31];
		if (rule >= 8 && rule <= 30)      // per-word rules (same numbering as the GUI)
		{
			if (dyn[rule].empty())
			{
				if (rule < 16)
					dyn[rule] = "clz x[" + std::to_string(rule - 8) + "] (32 бита)";
				else if (rule < 23)
					dyn[rule] = "clz x[" + std::to_string(rule - 16) + "][" +
						std::to_string(rule - 15) + "] (64 бита)";
				else
					dyn[rule] = "x[" + std::to_string(rule - 23) + "] mod K";
			}
			return dyn[rule].c_str();
		}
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

	// track -= 1 (borrow chain); used by the parity modes: down = -(J + G)
	void dec1(uint64_t* v)
	{
		uint64_t borrow = 1;
		for (int i = 0; i < 4 && borrow; i++)
		{
			uint64_t o = v[i];
			v[i] = o - borrow;
			borrow = (o < borrow) ? 1ULL : 0ULL;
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

	const unsigned hc = std::thread::hardware_concurrency();
	cpuThreads_ = (int)(hc > 1 ? hc : 1);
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

	if (shape == 5)
	{
		// "Uniform scalars" are not powers of two, so there are no exponents for
		// them (DefaultTableScalars builds the values). Returning zeros instead of
		// the classic 2^i set matters: with K = 160 the 2^i fallback produced
		// jumps up to 2^159, which fly far outside any real range.
		out.assign((size_t)K, 0u);
		return;
	}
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
	if (bucketMode_ < 0 || bucketMode_ > 30)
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
	else if (tableShape_ == 5)
	{
		// "Uniform scalars": the jump values are not powers of two, so build the
		// scalars directly (2^min(K,58)/K each). Doing it here means every caller
		// - GUI, self-test - gets the same table the editor shows.
		std::vector<uint64_t> scal;
		DefaultTableScalars(K, 5, scal);
		jumpScalar_.assign(scal.begin(), scal.end());
		jumpExp_.assign((size_t)K, 0);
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
			// the table always holds +2^e*G: the direction of every jump is
			// chosen by the engine (setDirection), see IJumper
			ECPoint q = P;
			for (int l = 0; l < 4; l++)
			{
				jumpX_[(size_t)i * 4 + l] = q.x.bits64[l];
				jumpY_[(size_t)i * 4 + l] = q.y.bits64[l];
			}
			jumpInt_[i].Set(&s);
		}
		buildDownTable();
		return;
	}

	// chain 2^0*G .. 2^maxExp*G, then per bucket. The table holds +2^e*G for
	// every direction mode: a down jump is P + (-J) inside the engine, so the
	// track can subtract on a per-jump basis.
	uint32_t maxExp = 0;
	for (uint32_t e : jumpExp_)
		if (e > maxExp) maxExp = e;
	std::vector<uint64_t> chainX((size_t)(maxExp + 1) * 4), chainY((size_t)(maxExp + 1) * 4);

	ECPoint p = secp::G;
	for (uint32_t e = 0; e <= maxExp; e++)
	{
		ECPoint q = p;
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
	buildDownTable();
}

// Points used when a jump goes down. P - J would jump straight back to the
// previous point whenever the parity rule flips between P and P+J, i.e. half of
// the herd would freeze in a 2-cycle (P -> P+J -> P). The parity modes therefore
// use -(J + G): the mean jump stays the same (one extra unit) and the walk can
// not return, while the choice of the side remains a function of the point only
// (so meeting walks still merge). The pure L mode keeps the classic -J.
void Solver::buildDownTable()
{
	jumpXDown_.clear();
	jumpYDown_.clear();
	downTable_ = false;
	if (cfg_.dirMode == 0 || jumpX_.empty())
		return;

	const int K = (int)jumpX_.size() / 4;
	jumpXDown_.assign((size_t)K * 4, 0);
	jumpYDown_.assign((size_t)K * 4, 0);
	for (int i = 0; i < K; i++)
	{
		ECPoint P;
		memcpy(P.x.bits64, &jumpX_[(size_t)i * 4], 32);
		P.x.bits64[4] = 0;
		memcpy(P.y.bits64, &jumpY_[(size_t)i * 4], 32);
		P.y.bits64[4] = 0;
		P.infinity = false;
		ECPoint Q = P;
		if (cfg_.dirParity())
			Q = secp::Add(Q, secp::G);        // J + G
		Q = secp::Neg(Q);                     // -(J) or -(J + G)
		if (Q.infinity)
			Q = secp::Neg(P);                 // safety: keep a valid point
		for (int l = 0; l < 4; l++)
		{
			jumpXDown_[(size_t)i * 4 + l] = Q.x.bits64[l];
			jumpYDown_[(size_t)i * 4 + l] = Q.y.bits64[l];
		}
	}
	buildEscape();
}

// Escape jump for the y-parity modes ("loop handling", the same idea as
// JmpTable3 in RCKangaroo, see src31/RCGpuCore.cu): when the walk returns to a
// point it has just visited, one huge step (W/2) is appended, so the kangaroo
// cannot stay inside a short cycle. The step is a function of the point, so
// meeting walks still merge.
void Solver::buildEscape()
{
	jumpXEsc_.clear();
	jumpYEsc_.clear();
	jumpScalarEsc_.clear();
	if (!cfg_.dirParity())
		return;

	Int w;
	w.Sub(&cfg_.rangeMax, &cfg_.rangeMin);
	w.ShiftR(10);                            // W/1024 (like JmpTable3 in RCKangaroo)
	if (w.IsZero())
		w.SetInt32(1);
	ECPoint P = secp::GetPub(w);
	if (P.infinity)
		return;

	jumpXEsc_.assign(4, 0);
	jumpYEsc_.assign(4, 0);
	jumpScalarEsc_.assign(4, 0);
	for (int l = 0; l < 4; l++)
	{
		jumpXEsc_[(size_t)l] = P.x.bits64[l];
		jumpYEsc_[(size_t)l] = P.y.bits64[l];
		jumpScalarEsc_[(size_t)l] = w.bits64[l];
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
			Int off;
			off.SetInt32(0);
			if (i > 0)
			{
				off.Set(&tstep);
				off.Mult((uint64_t)i);        // i = 0 starts exactly at tameLo / tameHi-1
			}
			if (!cfg_.dirDown())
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
		Int o;
		OffsetToOrder(offs[i], o);       // scalar in [0,N) used by verifyHit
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
	if (!engine_->setDirection(cfg_.dirMode))
		log(" движок не умеет выбирать направление на каждом прыжке — направление берётся из таблицы", SLOG_WARN);
	if (!engine_->upload(st.data(), (int)st.size(), jumpX_.data(), jumpY_.data(), cfg_.K, err))
		return false;
	if (!jumpXDown_.empty())
	{
		downTable_ = engine_->setDownTable(jumpXDown_.data(), jumpYDown_.data(), cfg_.K);
		if (!downTable_)
			log(" движок не поддерживает таблицу «вниз» — направление по y недоступно", SLOG_WARN);
	}
	if (!jumpXEsc_.empty() &&
		!engine_->setEscape(jumpXEsc_.data(), jumpYEsc_.data(), jumpScalarEsc_.data()))
		log(" движок не умеет выходить из цикла — чётностный режим может «залипать»", SLOG_WARN);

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
		// A start point must not coincide with a jump point: the bucket is a
		// function of x, so the walk would select the same jump forever (dx = 0,
		// "singular jump"). This is easy to hit when the range starts at 2^a and
		// the table is 2^i (the first Tame point IS a jump point). The down table
		// is checked as well: in the parity modes it is used half of the time.
		for (int pass = 0; pass < 2; pass++)
		{
			const std::vector<uint64_t>& tab = pass ? jumpXDown_ : jumpX_;
			if (tab.empty())
				continue;
			for (size_t k = 0; k + 4 <= tab.size(); k += 4)
			{
				bool same = true;
				for (int l = 0; l < 4; l++)
					if (P.x.bits64[l] != tab[k + (size_t)l]) { same = false; break; }
				if (same)
				{
					kangs_[idx].scalar.Add(1);
					kangs_[idx].scalar.Mod(&secp::N);
					if (kangs_[idx].wild)
						kangs_[idx].offset.Add(1);
					P = secp::Add(P, secp::G);
					secp::Normalize(P.x);
					secp::Normalize(P.y);
					break;
				}
			}
		}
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
		if (cfg_.dirDown())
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
		if (cfg_.dirDown())
			S = secp::Neg(S);
		for (int i = 0; i < tc; i++)
		{
			// fillState may shift the point by +G (start == jump point); the next
			// start must still be built from the unshifted one
			ECPoint Pn = (i + 1 < tc) ? secp::Add(P, S) : P;
			if (!fillState((size_t)i, P))
			{
				err = "стартовая точка Tame равна бесконечности";
				return false;
			}
			P = Pn;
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
		// fillState may shift a start by +G; keep the walk (pPos/pNeg) unshifted
		if (!fillState((size_t)tc, q0))         // offset 0
		{
			err = "стартовая точка Wild равна бесконечности";
			return false;
		}
		for (int i = 1; i < wc; )
		{
			pPos = secp::Add(pPos, dG);         // +k*d
			ECPoint savePos = pPos;
			if (!fillState((size_t)tc + (size_t)i, pPos))
			{
				err = "стартовая точка Wild равна бесконечности";
				return false;
			}
			pPos = savePos;
			i++;
			if (i < wc)
			{
				pNeg = secp::Add(pNeg, ndG);    // -k*d
				ECPoint saveNeg = pNeg;
				if (!fillState((size_t)tc + (size_t)i, pNeg))
				{
					err = "стартовая точка Wild равна бесконечности";
					return false;
				}
				pNeg = saveNeg;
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

// Track conversion: the engines keep the track in a 256-bit two's complement
// register (a down jump subtracts), so a negative track looks like a huge
// unsigned value. This returns the signed value reduced mod N.
void TrackToOrder(const uint64_t* track, Int& out)
{
	limbsToInt(track, out);
	if (track[3] >> 63)
	{
		// value = track - 2^256 (negative). 2^256 fits in limb 4 of Int.
		Int two256;
		two256.SetInt32(1);
		two256.ShiftL(256);
		Int absv(&two256);
		absv.Sub(&out);                      // 2^256 - track  (< 2^256 < 2N)
		absv.Mod(&secp::N);
		if (absv.IsZero())
		{
			out.SetInt32(0);
			return;
		}
		out.Set(&secp::N);
		out.Sub(&absv);                      // N - (2^256 - track) == track (mod N)
		return;
	}
	out.Mod(&secp::N);
}

// Signed offset -> scalar in [0, N). The offsets built by buildStarts can be
// negative; Int keeps them as a 5-limb two's complement (2^320 - |v|), and
// 2^320 mod N != 0, so Mod() on such a value gives garbage instead of N - |v|.
// That bug made verifyHit fail for every wild kangaroo with a negative offset
// (dpX grew while the key was not found).
void OffsetToOrder(Int& off, Int& out)
{
	Int v(&off);                        // copy: v is modified below
	if (!v.IsNegative())
	{
		v.Mod(&secp::N);
		out.Set(&v);
		return;
	}
	v.Neg();                            // |offset| (positive, fits in 256 bits)
	v.Mod(&secp::N);
	if (v.IsZero())
	{
		out.SetInt32(0);
		return;
	}
	out.Set(&secp::N);
	out.Sub(&v);                        // N - |offset|
}

void Solver::addEscScalar(uint64_t* track) const
{
	if (jumpScalarEsc_.size() == 4)
		add4(track, track, jumpScalarEsc_.data());
}

void Solver::addJumpScalar(uint64_t* track, uint32_t bucket, bool down) const
{
	// the parity modes use -(J + G), so a down jump also subtracts one unit
	const bool minusOne = down && cfg_.dirParity();
	if (!jumpScalar_.empty() && (size_t)bucket * 4 + 4 <= jumpScalar_.size())
	{
		if (down)
		{
			sub4(track, track, &jumpScalar_[(size_t)bucket * 4]);
			if (minusOne)
				dec1(track);
		}
		else
			add4(track, track, &jumpScalar_[(size_t)bucket * 4]);
		return;
	}
	uint32_t e = ((size_t)bucket < jumpExp_.size()) ? jumpExp_[(size_t)bucket] : bucket;
	int limb = (int)(e >> 6);
	int off = (int)(e & 63);
	uint64_t carry = 1ULL << off;
	if (down)
	{
		// track -= 2^e (borrow chain)
		for (int i = limb; i < 4 && carry; i++)
		{
			uint64_t old = track[i];
			track[i] = old - carry;
			carry = (old < carry) ? 1ULL : 0ULL;
		}
		if (minusOne)
			dec1(track);
		return;
	}
	for (int i = limb; i < 4 && carry; i++)
	{
		uint64_t old = track[i];
		track[i] = old + carry;
		carry = (track[i] < old) ? 1ULL : 0ULL;
	}
}

// x as 8 * 32-bit words: word w = (x[w/2] >> (w%2*32)) & 0xFFFFFFFF
static inline uint32_t wordOf(const uint64_t* x, int w)
{
	return (uint32_t)(x[w >> 1] >> ((w & 1) * 32));
}

// two adjacent 32-bit words (w, w+1) as one 64-bit value
static inline uint64_t pairOf(const uint64_t* x, int w)
{
	return (uint64_t)wordOf(x, w) | ((uint64_t)wordOf(x, w + 1) << 32);
}

static inline uint32_t clz32v(uint32_t v)
{
	if (!v)
		return 32;
	uint32_t z = 0;
	while (!(v & 0x80000000u))
	{
		v <<= 1;
		z++;
	}
	return z;
}

static inline uint32_t clz64v(uint64_t v)
{
	if (!v)
		return 64;
	uint32_t z = 0;
	while (!(v & 0x8000000000000000ULL))
	{
		v <<= 1;
		z++;
	}
	return z;
}

uint32_t Solver::bucketOf(const uint64_t* x, int64_t j) const
{
	// rules 8..30: per-word variants (see Solver.h)
	//   8..15  clz of x[0]..x[7]        (32-bit word, 0..32)
	//  16..22  clz of x[0][1]..[6][7]   (two words = 64 bits, 0..64)
	//  23..30  x[0] mod K .. x[7] mod K
	if (bucketMode_ >= 8)
	{
		if (bucketMode_ < 16)
		{
			const uint32_t z = clz32v(wordOf(x, bucketMode_ - 8));
			return (z < K_) ? z : (K_ - 1);
		}
		if (bucketMode_ < 23)
		{
			const uint32_t z = clz64v(pairOf(x, bucketMode_ - 16));
			return (z < K_) ? z : (K_ - 1);
		}
		return wordOf(x, bucketMode_ - 23) % K_;
	}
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
		// signed track (mod N): +2^e for an up jump, -2^e for a down jump
		Int t;
		TrackToOrder(kangs_[i].track, t);

		if (!kangs_[i].wild)
		{
			// tame position = start + track (mod N)
			Int pos(&kangs_[i].scalar);
			pos.Add(&t);
			pos.Mod(&secp::N);
			s.tamePos.push_back((float)fracPos(pos));
		}
		else if (cfg_.hasXHint)
		{
			// wild position = x + offset + track (mod N)
			Int pos(&cfg_.xHint);
			pos.Add(&kangs_[i].offset);
			pos.Add(&t);
			pos.Mod(&secp::N);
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
	// bar covers the whole group [1, N) from end to end. A walk that goes below 0
	// wraps around to the top of the axis (near N) — exactly as in the group.
	// The track is signed (a down jump subtracts), so the same two lines serve
	// every direction mode.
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

		Int trk;
		TrackToOrder(kangs_[i].track, trk);   // signed track, reduced mod N
		add4(v, v, trk.bits64);
		if (known && cmp4(v, N4) >= 0)
			sub4(v, v, N4);                       // v < N and track < N => < 2N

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
	s.dpCollisions = hitTries_;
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
	hitTries_++;
	// tEff = tameStart + tameTrack   (mod N; the track is signed, so a down jump
	// is already a negative value)
	Int tEff(&kangs_[tameIdx].scalar);
	Int tr;
	TrackToOrder(tameTrack, tr);
	tEff.ModAddK1order(&tr);
	orderNormalize(tEff);

	// wildTrack, signed (mod N)
	Int wtr;
	TrackToOrder(wildTrack, wtr);

	Int woff(&kangs_[wildIdx].scalar);   // offset in [0,N)

	// x = tEff - wTrack - offset            (same Y)
	Int c1(&tEff);
	c1.ModSubK1order(&wtr);
	c1.ModSubK1order(&woff);
	orderNormalize(c1);

	// x = -tEff - wTrack - offset           (opposite Y)
	Int c2(&tEff);
	c2.ModNegK1order();
	c2.ModSubK1order(&wtr);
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
			foundTameIdx_ = tameIdx;
			foundWildIdx_ = wildIdx;
			memcpy(foundTameTrack_, tameTrack, 32);
			memcpy(foundWildTrack_, wildTrack, 32);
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
	log("  dpX      DP-точки, чей x уже был в другом стаде (проверено коллизий)", SLOG_LEGEND);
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
	{
		std::string dirText;
		switch (cfg_.dirMode)
		{
		case 1: dirText = "L (вниз)"; break;
		case 2: dirText = "по чётности y: чётный → вверх, нечётный → вниз"; break;
		case 3: dirText = "по чётности y: чётный → вниз, нечётный → вверх"; break;
		default: dirText = "R (вверх)"; break;
		}
		log(string("  направление  = ") + dirText, SLOG_LINE);
		if (cfg_.dirParity())
			log("  вниз идёт по -(J+G): тот же прыжок плюс 1 — иначе кенгуру может "
				"вернуться в предыдущую точку (2-цикл)", SLOG_LINE);
	}
	log("  K            = " + std::to_string(cfg_.K), SLOG_LINE);
	{
		// mean jump of the table that is actually used (custom scalars differ from
		// the theoretical 2^K/K, e.g. the "uniform scalars" shape is capped)
		double muSum = 0.0;
		for (Int& s : jumpInt_)
			muSum += s.ToDouble();
		const double muUsed = jumpInt_.empty() ? 0.0 : muSum / (double)jumpInt_.size();
		snprintf(buf, sizeof(buf), "  ср. прыжок   = 2^%d/%d = %.1f", cfg_.K, cfg_.K, muUsed);
		log(buf, SLOG_LINE);
	}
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
		(cfg_.tableEdited ? " (правка вручную)" : ""), SLOG_LINE);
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
		if (mb > 0 && wb > 0 && mb > wb)
			log(string(" ⚠ прыжок ") + (jumpScalar_.empty() ? "2^" : "~2^") +
				std::to_string(mb - 1) + " больше диапазона 2^" +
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
	if (escCount_ > 0)
		log("  выход из цикла = " + std::to_string(escCount_) +
			" раз (loop handling: +W/1024)", SLOG_LINE);
	if (hitTries_ > 0)
		log("  проверено коллизий = " + std::to_string(hitTries_), SLOG_LINE);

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
	if (r.tameIdx >= 0 && r.wildIdx >= 0)
	{
		Int tt, wt;
		TrackToOrder(r.tameTrack, tt);
		TrackToOrder(r.wildTrack, wt);
		log("  коллизия    = tame #" + std::to_string(r.tameIdx) +
			" ↔ wild #" + std::to_string(r.wildIdx), SLOG_FOUND);
		log("  track tame  = 0x" + tt.GetBase16(), SLOG_LINE);
		log("  track wild  = 0x" + wt.GetBase16(), SLOG_LINE);
	}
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

struct DpHitCpu
{
	uint64_t x[4];
	uint64_t track[4];
	int idx;
};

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
	int chunkCpu = (int)((128ULL << 20) / (64ULL * (uint64_t)nSafe));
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
			{
				// the device owns the points and the tracks in GPU-DP mode: take
				// them back, otherwise the host-side walk (CPU-DP) would start from
				// stale x/y and a zero track
				std::vector<KangState> st(kangs_.size());
				if (engine_->readStates(st.data(), (int)st.size()))
				{
					for (size_t q = 0; q < kangs_.size(); q++)
					{
						memcpy(kangs_[q].x, st[q].x, 32);
						memcpy(kangs_[q].y, st[q].y, 32);
					}
				}
				std::vector<uint64_t> tr(kangs_.size() * 4);
				if (engine_->readTracks(tr.data(), (int)kangs_.size()))
				{
					for (size_t q = 0; q < kangs_.size(); q++)
						memcpy(kangs_[q].track, tr.data() + q * 4, 32);
				}
				continue;                 // restart with DP on the CPU
			}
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

				// DP hits are collected per kangaroo range in parallel; the collision
				// maps are then updated on one thread (only 2^-dpBit of the points).
				const int T = cpuThreads_;
				const uint8_t* escFlags = engine_->stepEscape();
				std::vector<std::vector<DpHitCpu>> hits((size_t)T);
				std::atomic<int> dead(0);
				std::atomic<int> desync(0);
				std::mutex dbgMx;
				std::string dbgText;
				{
					std::vector<std::thread> th;
					const int per = (n >= T) ? n / T : 1;
					int from = 0;
					for (int t = 0; t < T; t++)
					{
						int to = (t + 1 == T) ? n : from + per;
						if (to > n) to = n;
						if (from >= to) break;
						th.emplace_back([&, from, to, t]
						{
							auto& hv = hits[(size_t)t];
							for (int i = from; i < to; i++)
							{
								uint64_t xprev[4];
								uint64_t yprev[4];
								memcpy(xprev, kangs_[i].x, 32);
								memcpy(yprev, kangs_[i].y, 32);
								const uint64_t* base = out + (size_t)i * (size_t)cj * 8;
								for (int j = 0; j < cj; j++)
								{
									const uint64_t* xa = base + (size_t)j * 8;
									const uint64_t* ya = xa + 4;
									if (limbsDead(xa))
									{
										dead.store(1);
										break;
									}
									const uint32_t b = bucketOf(xprev, (int64_t)j);
									const bool downNow = JumpDown(cfg_.dirMode, yprev);
									addJumpScalar(kangs_[i].track, b, downNow);
									// RCKangaroo-style loop handling: the engine appended a
									// huge escape jump if the walk closed into a cycle
									if (escFlags && escFlags[(size_t)i * (size_t)cj + (size_t)j])
									{
										addEscScalar(kangs_[i].track);
										escCount_++;
									}
									if (isDP(xa))
									{
										DpHitCpu h;
										memcpy(h.x, xa, 32);
										memcpy(h.track, kangs_[i].track, 32);
										h.idx = i;
										hv.push_back(h);
									}
									// one-shot self check: after the very first jump of the first Tame
				// kangaroo the track kept on the host must point to the position the
				// engine returned (catches a host/engine desync of the direction)
				if (!trackChecked_ && cfg_.dirParity() && i == 0)
				{
					trackChecked_ = true;
					// step 1: does the stored start scalar point to the start point?
					ECPoint P0 = secp::GetPub(kangs_[0].scalar);
					bool okS = !P0.infinity;
					for (int l = 0; okS && l < 4; l++)
						if (P0.x.bits64[l] != xprev[l])
							okS = false;
					if (!okS)
					{
						char dbgb[320];
						snprintf(dbgb, sizeof(dbgb),
							" (scalar=%s, x=%016llX.., P0.x=%016llX..)",
							kangs_[0].scalar.GetBase10().c_str(),
							(unsigned long long)xprev[0], (unsigned long long)P0.x.bits64[0]);
						{
							std::lock_guard<std::mutex> lk(dbgMx);
							dbgText = dbgb;
						}
						desync.store(-1);
						break;
					}
					// step 2: does the updated track point to the new position?
					Int tt;
					TrackToOrder(kangs_[0].track, tt);
					Int st(&kangs_[0].scalar);
					st.ModAddK1order(&tt);
					orderNormalize(st);
					ECPoint P = secp::GetPub(st);
					bool same = !P.infinity;
					for (int l = 0; same && l < 4; l++)
						if (P.x.bits64[l] != xa[l])
							same = false;
					if (!same)
					{
						desync.store(j + 1);
						char dbgb[320];
						snprintf(dbgb, sizeof(dbgb),
							", down=%d b=%u ypar=%d e=%u x0=%016llX x1=%016llX",
							downNow ? 1 : 0, b, (int)(yprev[0] & 1ULL),
							jumpExp_.empty() ? 0u : jumpExp_[b],
							(unsigned long long)xprev[0], (unsigned long long)xa[0]);
						{
							std::lock_guard<std::mutex> lk(dbgMx);
							dbgText = dbgb;
						}
						break;
					}
				}
				memcpy(xprev, xa, 32);
									memcpy(yprev, ya, 32);
								}
								memcpy(kangs_[i].x, xprev, 32);
								memcpy(kangs_[i].y, yprev, 32);
								if (dead.load())
									break;
							}
						});
						from = to;
					}
					for (auto& x : th)
						x.join();
				}
				if (dead.load())
				{
					r.error = true;
					r.errorMsg = "вырожденный прыжок (P == ±J)";
					break;
				}
				// one-shot self check: the track kept on the host must point to the
				// position the engine returned (catches a desync of the direction
				// rule between the host and the engine)
				if (desync.load())
				{
					r.error = true;
					if (desync.load() < 0)
						r.errorMsg = "scalar/x desync: стартовый скаляр не соответствует точке" + dbgText;
					else
						r.errorMsg = "track/x desync: хост и движок разошлись по направлению (jump=" +
							std::to_string(desync.load() - 1) + ", mode=" +
							std::to_string(cfg_.dirMode) + ", downTable=" +
							(downTable_ ? "1" : "0") + ", downPts=" +
							std::to_string((int)jumpXDown_.size() / 4) + dbgText + ")";
					break;
				}
				for (int t = 0; t < T && !found_; t++)
					for (const DpHitCpu& h : hits[(size_t)t])
					{
						if (processDpHit(h.idx, h.x, h.track))
						{
							found_ = true;
							iterations += (uint64_t)done;
							break;
						}
					}
				if (found_)
					break;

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
	r.dpCollisions = hitTries_;
	r.stopped = stop_.load() && !found_ && !r.error;

	if (found_)
	{
		r.found = true;
		r.hasKey = true;
		r.key.Set(&foundKey_);
		r.tameIdx = foundTameIdx_;
		r.wildIdx = foundWildIdx_;
		memcpy(r.tameTrack, foundTameTrack_, 32);
		memcpy(r.wildTrack, foundWildTrack_, 32);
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


