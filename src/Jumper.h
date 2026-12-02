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

	// CPU-DP mode: performs "jumps" jumps for every kangaroo.
	// Returns a pointer to n*jumps*4 uint64 values (x coordinate after each jump,
	// layout: kangaroo-major), or nullptr on error.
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
