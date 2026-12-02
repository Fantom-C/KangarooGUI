// Pollard kangaroo solver: DP filter + DP maps + collision verification on CPU,
// point (jump) computation on GPU (CUDA) or CPU fallback.
#ifndef KANGAROO_SOLVER_H
#define KANGAROO_SOLVER_H

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "Int.h"
#include "EC.h"
#include "Jumper.h"
#include "Rng.h"
#include "I18n.h"

// Log line classes (used by the GUI to pick a color).
enum SolverLogClass
{
	SLOG_INFO = 0,
	SLOG_OK,
	SLOG_WARN,
	SLOG_ERR,
	SLOG_FOUND,
	SLOG_HEAD,
	SLOG_SEP,
	SLOG_LINE,
	SLOG_PROGRESS,
	SLOG_BOX,
	SLOG_LEGEND
};

struct SolverConfig
{
	Int Qx;
	Int Qy;
	bool hasXHint = false;
	Int xHint;
	Int rangeMin;
	Int rangeMax;
	int K = 18;
	int dpBits = 8;
	// Table shape: exp[i] for entry i (point 2^exp[i]*G, track gets +2^exp[i]):
	//   0 = 2^i, 1 = geometric 2^(base+i), 2 = random permutation of 2^i,
	//   3 = inversion, 4 = random exponents, 5 = uniform scalars (no huge jumps),
	//   6 = 2^i with a ceiling (largest jump capped at 2^(K-4))
	int tableShape = 0;
	// Bucket (table entry) selection rule, always a function of x (and of the jump
	// parity for rule 3) so that paths merge after a collision:
	//   0 = low32(x) mod K,        1 = leading-zero count of x[0] (0..64),
	//   2 = hash64(x) mod K,       3 = table halves alternating by jump parity,
	//   4 = bits 32..63 of x,      5 = xor-fold of all limbs,
	//   6 = popcount of limbs,     7 = golden-ratio multiply (Fibonacci hash)
	int bucketRule = 0;
	std::vector<int> tableExp;         // explicit exponents 0..255 (size K)
	std::vector<uint64_t> tableScalar; // explicit scalars, 4 limbs per entry (4*K),
	                                   // wins over tableExp: jumps need not be 2^e
	uint64_t maxIter = 1000000;   // one iteration == one jump per kangaroo
	int jumpsPerStep = 256;       // jumps per kangaroo per engine call (clamped
	                              // by the engine: GPU ~2e8/N, CPU 256 MB/N)
	int rngMode = RNG_AUTO;       // random source for random starts/offsets
	int lang = LANG_EN;           // report/log language (EN by default)
	bool dirR = true;
	int tameCount = 1;
	int wildCount = 1;
	int tameMode = 0;             // 0 = evenly spaced, 1 = random
	int wildMode = 0;
	// Symmetric Wild step: 0 = W/ceil(Wild/2) (web layout), else d = W/wildStepDiv,
	// which narrows the herd around Q (offsets stay 0, ±d, ±2d…).
	int wildStepDiv = 0;
	// Custom symmetric Wild step in absolute units (d itself, 0 = not set). Wins
	// over wildStepDiv: e.g. d = 2 puts the Wild starts at x±0, x±2, x±4, …
	// (Int() does not clear the limbs, so the zero has to be explicit!)
	Int wildStepAbs = Int((int64_t)0);
	// Tame placement window: the herd starts inside [lo, hi) where
	//   width = W * tameSpanEighths / 8   (8 = whole range, the default)
	//   lo    = min + W * tameStartEighths / 8  (slid left if the window overflows)
	int tameSpanEighths = 8;
	int tameStartEighths = 0;
	bool dpOnGpu = true;          // let the GPU filter DP and send only hits
	bool tdrSplit = true;         // split a huge step into several kernel launches
	                              // (anti-TDR); false = one launch per step, J as is
	int circleSamples = 0;        // scalar-circle visualization: kangaroos sampled
	                              // per herd (0 = auto, see kCircleAutoSamples)
	int gpuBatch = -1;            // kangaroos per thread in the batch-inverse kernel (-1 = auto, 0 = off)
	bool useGpu = true;
	int deviceId = 0;
};

// Auto-tuning shared by the GUI ("Auto") and the selftest: birthday-bound sizing.
// K   - mean jump ~= kangaroos * sqrt(W) / 2 (capped at W/4)
// dp  - coarse enough for the CPU funnel, ~sqrt of the walk length
// jumps - bounds the number of DP hits per engine call
void AutoTuneParams(int bits, long long kangaroos, int& K, int& dpBits,
	int& jumpsPerStep, uint64_t& maxIter);

// Default jump exponents for K buckets (shared by the solver and the GUI editor).
// shape: 0 = 2^i, 1 = geometric with the same mean, 2 = random permutation,
// 3 = inversion, 4 = random exponents, 6 = 2^i with a ceiling.
void DefaultTableExps(int K, int shape, std::vector<uint32_t>& out);

// Default jump scalars for K buckets, 4 limbs each (size 4*K). Shapes 0..4,6 are
// powers of two; shape 5 gives uniform scalars in [mu/2, 3mu/2) (mu = 2^K/K), so
// the jumps are bounded and are not powers of two.
void DefaultTableScalars(int K, int shape, std::vector<uint64_t>& out);

// Default number of kangaroos sampled per herd for the scalar circle when the
// GUI leaves the "points" setting on auto.
const int kCircleAutoSamples = 2000;

struct SolverStats
{
	uint64_t iterations = 0;
	uint64_t jumps = 0;
	double speed = 0.0;        // jumps / second
	double etaSec = 0.0;
	double elapsed = 0.0;
	double percent = 0.0;
	uint64_t tameEntries = 0;
	uint64_t wildEntries = 0;
	bool gpu = false;
	// Sampled kangaroo positions for the scalar circle: fraction of [min,max)
	// in 0..1, pinned to the edges when outside. Only the sample is stored
	// (compacted, no holes) — the GUI draws every entry it gets.
	std::vector<float> tamePos;
	std::vector<float> wildPos;
	// How many kangaroos (of the whole herd) sit outside [min, max) right now
	// (true for both herds once the walk leaves the range).
	uint32_t tameOutside = 0;
	uint32_t wildOutside = 0;
	float xPos = -1.0f;
	// Kangaroo positions for the bottom bar: signed deviation from rangeMin,
	// bucketed by 2^k (column 128 = min, right = R, left = L).
	std::vector<uint32_t> gTame;
	std::vector<uint32_t> gWild;
};

struct SolverResult
{
	bool found = false;
	bool stopped = false;
	bool error = false;
	std::string errorMsg;
	bool hasKey = false;
	Int key;
	bool verifyOK = false;
	bool hintMatch = false;
	bool inRange = false;
	uint64_t iterations = 0;
	uint64_t jumps = 0;
	double elapsed = 0.0;
	double speed = 0.0;
	uint64_t tameEntries = 0;
	uint64_t wildEntries = 0;
};

class Solver
{
public:
	using LogFn = std::function<void(const std::string&, int)>;
	using StatsFn = std::function<void(const SolverStats&)>;
	using DoneFn = std::function<void(const SolverResult&)>;

	Solver(const SolverConfig& cfg, LogFn log, StatsFn stats, DoneFn done);
	~Solver();

	void start();          // spawns a worker thread
	void stop();           // requests stop
	bool isRunning() const { return running_.load(); }

	// Blocking run (used by the self-test).
	SolverResult execute();

	// Scalar-circle visualization: how many kangaroos to sample per herd
	// (0 = auto). Can be called while the solver is running — the next stats
	// tick re-samples with the new budget.
	void setCircleSamples(int n);
	int circleSamples() const { return circleSamples_.load(); }

private:
	struct XKey
	{
		uint64_t w[4];
	};
	struct XKeyHash
	{
		size_t operator()(const XKey& k) const;
	};
	struct XKeyEq
	{
		bool operator()(const XKey& a, const XKey& b) const;
	};
	struct TrackEntry
	{
		uint64_t track[4];
		int32_t idx;
	};
	struct Kangaroo
	{
		bool wild = false;
		Int scalar;             // tame start scalar or wild offset (mod N)
		Int offset;             // wild: signed offset used for positions
		uint64_t track[4] = { 0,0,0,0 };
		uint64_t x[4] = { 0,0,0,0 };  // state before the next jump
		uint64_t y[4] = { 0,0,0,0 };
	};

	bool init(std::string& err);
	void buildJumpTable();
	void buildStarts();
	// [lo, hi): where the Tame herd starts (window = tameSpanEighths/8 of W,
	// starting at tameStartEighths/8 of W, slid left when it would overflow).
	void tameWindow(Int& lo, Int& hi);
	bool uploadEngine(std::string& err);

	bool processPoint(int idx, const uint64_t* x, const uint64_t* track);
	bool processDpHit(int idx, const uint64_t* x, const uint64_t* track);
	bool verifyHit(const uint64_t* tameTrack, int tameIdx,
		const uint64_t* wildTrack, int wildIdx);

	bool isDP(const uint64_t* x) const;
	void addJumpScalar(uint64_t* track, uint32_t bucket) const;
	uint32_t bucketOf(const uint64_t* x, int64_t j) const;
	Int randomBelow(const Int& w);
	double fracPos(Int& v);
	void fillPositions(SolverStats& s);
	void postStats(uint64_t iterations, uint64_t jumps, double elapsed, bool force);
	void logReport();
	void logResult(const SolverResult& r);

	void log(const std::string& s, int cls) const;

	SolverConfig cfg_;
	LogFn log_;
	StatsFn stats_;
	DoneFn done_;

	std::thread thread_;
	std::atomic<bool> stop_;
	std::atomic<bool> running_;
	std::atomic<int> circleSamples_{kCircleAutoSamples};

	ECPoint Q_;
	std::vector<Kangaroo> kangs_;
	Int wildDelta_ = Int((int64_t)0);      // step between neighbouring Wild starts
	                                       // (0 = irregular/random offsets)
	std::vector<Int> jumpInt_;             // 2^exp[b]
	std::vector<uint32_t> jumpExp_;        // exponent per bucket (table editor)
	std::vector<uint64_t> jumpScalar_;     // per-bucket scalars (4*K) when jumps are
	                                       // not powers of two (empty = bit path)
	int tableShape_ = 0;                   // table shape 0..6
	int bucketMode_ = 0;                   // bucket selection rule 0..7
	std::vector<uint64_t> jumpX_, jumpY_;  // 4 limbs per jump
	std::unique_ptr<IJumper> engine_;

	std::unordered_map<XKey, TrackEntry, XKeyHash, XKeyEq> tameMap_;
	std::unordered_map<XKey, TrackEntry, XKeyHash, XKeyEq> wildMap_;

	bool found_ = false;
	Int foundKey_;

	// theory / stats
	double sqrtW_ = 0.0;
	double expJumps_ = 0.0;
	double expIter_ = 0.0;
	double expMem_ = 0.0;
	double lastStatsMs_ = 0.0;
	bool engineIsGpu_ = false;
	bool gpuDp_ = false;

	uint32_t K_ = 2;
	uint64_t Kmagic_ = 0;
	Rng rng_;
	std::string rngTame_, rngWild_;   // first random starts/offsets (reported)
	double lastPosMs_ = 0.0;
};

#endif // KANGAROO_SOLVER_H

