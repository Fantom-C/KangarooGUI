// Common interface for the point engines (GPU via CUDA / CPU fallback).
#ifndef KANGAROO_JUMPER_H
#define KANGAROO_JUMPER_H

#include <cstdint>
#include <string>

// One CUDA thread = one kangaroo: affine point in 4x64 little-endian limbs.
struct KangState
{
	uint64_t x[4];
	uint64_t y[4];
};

// Direction of the next jump by the parity of y (direction modes 2 and 3).
// Shared by the solver and the CPU engine so both always agree.
inline bool JumpDownByParity(int dirMode, const uint64_t* y)
{
	const bool odd = (y[0] & 1ULL) != 0ULL;
	return (dirMode == 2) ? odd : !odd;     // 2: even -> up, 3: even -> down
}

// Full rule: 0 = up (P + J), 1 = down (P - J), 2/3 = by the parity of y.
inline bool JumpDown(int dirMode, const uint64_t* y)
{
	if (dirMode == 1)
		return true;
	if (dirMode >= 2)
		return JumpDownByParity(dirMode, y);
	return false;
}

// Distinguished point produced by the GPU (only these are sent to the host in
// GPU-DP mode). track = accumulated jump scalar at that point.
struct DpHit
{
	uint64_t x[4];
	uint64_t track[4];
	uint32_t idx;    // kangaroo index
	uint32_t step;   // jump index inside the batch
};

class IJumper
{
public:
	virtual ~IJumper() {}

	virtual const char* name() const = 0;

	// states: n points (x||y limbs). jx/jy: K jump points (4 limbs each).
	virtual bool upload(const KangState* states, int n,
		const uint64_t* jx, const uint64_t* jy, int K, std::string& err) = 0;

	// Jump table layout: exps[b] = exponent of bucket b (point = 2^exps[b]*G) and
	// mode = bucket selection rule:
	//   0 = low32(x) mod K, 1 = leading-zero count of x[0] (0..64, geometric),
	//   2 = hash(x) mod K, 3 = table halves alternating by jump parity.
	// Must be called before upload(). Returns false if the engine ignores it.
	virtual bool setTable(const uint32_t* exps, int K, int mode)
	{
		(void)exps; (void)K; (void)mode;
		return false;
	}

	// Per-bucket scalars (4 limbs each, size 4*K) when the jumps are not powers of
	// two: the track must get +scalar[b] instead of +2^e. Call before upload().
	virtual bool setScalars(const uint64_t* scal, int K)
	{
		(void)scal; (void)K;
		return false;
	}

	// Direction of every jump (P + J or P - J):
	//   0 = always up   (track += 2^e),
	//   1 = always down (track -= 2^e),
	//   2 = by the parity of y: even y -> up,   odd y -> down,
	//   3 = by the parity of y: even y -> down, odd y -> up.
	// The choice is a function of the current point only, so walks that meet at
	// the same point keep walking together. Engines that ignore this call keep
	// walking in the direction of the uploaded jump points.
	virtual bool setDirection(int mode)
	{
		(void)mode;
		return false;
	}

	// Down-jump points for the per-point direction modes (4 limbs each, K
	// entries): a down jump must use these instead of -J. Jumping back with
	// exactly -J creates a 2-cycle (P -> P+J -> P), which freezes half of the
	// herd, so the solver passes -(J + G) instead. Must be called before upload().
	// Returns false if the engine ignores it.
	virtual bool setDownTable(const uint64_t* jx, const uint64_t* jy, int K)
	{
		(void)jx; (void)jy; (void)K;
		return false;
	}

	// Escape jump for the per-point direction modes (RCKangaroo calls it
	// "loop handling"): when the walk returns to a point it has just visited, an
	// engine appends one huge jump so the kangaroo leaves the short cycle.
	// jx/jy: one point (4 limbs); scal: its scalar (4 limbs) for the track.
	// Must be called before upload(). Returns false if unsupported.
	virtual bool setEscape(const uint64_t* jx, const uint64_t* jy, const uint64_t* scal)
	{
		(void)jx; (void)jy; (void)scal;
		return false;
	}

	// Per-jump escape flags for the CPU-DP mode (n*jumps bytes, 1 = the jump
	// ended with an escape jump, so the host must add the escape scalar).
	// nullptr when the engine does not report it.
	virtual const uint8_t* stepEscape() const
	{
		return nullptr;
	}

	// CPU-DP mode: performs "jumps" jumps for every kangaroo.
	// Returns a pointer to n*jumps*8 uint64 values (x||y after each jump, layout
	// kangaroo-major: 4 limbs of x followed by 4 limbs of y), or nullptr on error.
	virtual const uint64_t* step(int jumps, std::string& err) = 0;

	// GPU-DP mode: performs "jumps" jumps for every kangaroo on the device,
	// filters distinguished points there and returns only DP hits.
	// Returns the number of hits (>=0) and sets *hits, or -1 if unsupported.
	virtual int stepDp(int jumps, int dpBits, const DpHit** hits, std::string& err)
	{
		(void)jumps; (void)dpBits; (void)hits;
		err = "GPU DP is not supported by this engine";
		return -1;
	}

	// Copies the current per-kangaroo track (4 limbs each) back (GPU-DP mode).
	virtual bool readTracks(uint64_t* tracks, int n)
	{
		(void)tracks; (void)n;
		return false;
	}

	// Copies current points back (used for reporting / restart).
	virtual bool readStates(KangState* out, int n) = 0;

	// Optional: kangaroos per thread for the batch-inversion kernel
	// (0 = per-jump inverse). Returns false if unsupported.
	virtual bool setBatchMode(int batch)
	{
		(void)batch;
		return false;
	}
};

IJumper* CreateCpuJumper();
IJumper* CreateGpuJumper(int deviceId, int maxKangaroos, int jumpsPerStep, std::string& err);

#endif // KANGAROO_JUMPER_H
