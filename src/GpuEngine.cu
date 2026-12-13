// CUDA engine for Pollard kangaroo point walking.
//
// The GPU only performs elliptic-curve point additions (jumps). Every jump
// output x-coordinate is copied back to the host, where the CPU checks the
// distinguished-point filter and maintains the DP maps / collision logic.
#include <cuda_runtime.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "Jumper.h"
#include "GpuInfo.h"

// Modular inverse strategy inside the walk kernel:
//   1 = binary GCD (_ModInv from GPUMath.h)  -> fastest in practice
//   0 = Fermat a^(P-2)                       -> kept for experiments
#ifndef KANG_USE_GCD_INV
#define KANG_USE_GCD_INV 1
#endif

#include "GPU/GPUMath.h"

// ---------------------------------------------------------------------------
// Device helpers
// ---------------------------------------------------------------------------

__device__ __forceinline__ void ModNormalize4(uint64_t r[4])
{
	// If r >= P then r -= P (r < 2^256 < 2P).
	uint64_t n[4];
	uint64_t borrow;
	USUBO(n[0], r[0], 0xFFFFFFFEFFFFFC2FULL);
	USUBC(n[1], r[1], 0xFFFFFFFFFFFFFFFFULL);
	USUBC(n[2], r[2], 0xFFFFFFFFFFFFFFFFULL);
	USUBC(n[3], r[3], 0xFFFFFFFFFFFFFFFFULL);
	USUB(borrow, 0ULL, 0ULL);   // all-ones when the subtraction borrowed
	if (borrow == 0ULL)
	{
		r[0] = n[0];
		r[1] = n[1];
		r[2] = n[2];
		r[3] = n[3];
	}
}

// Modular inverse mod P via Fermat: a^(P-2).
// NOTE: measured ~7x slower than the binary-GCD _ModInv on GTX 1660 (each
// 256-bit multiply has a long serial carry chain), so it is disabled by default.
__device__ __forceinline__ bool ExpBitPMinus2(int bit)
{
	uint64_t limb = (bit < 64) ? 0xFFFFFFFEFFFFFC2DULL : 0xFFFFFFFFFFFFFFFFULL;
	return ((limb >> (bit & 63)) & 1ULL) != 0ULL;
}

__device__ __forceinline__ void ModInvFermat(uint64_t r[4], uint64_t a[4])
{
	uint64_t base[4];
	Load256(base, a);
	r[0] = 1; r[1] = 0; r[2] = 0; r[3] = 0;

	for (int bit = 255; bit >= 0; --bit)
	{
		uint64_t t[4];
		_ModSqr(t, r);
		ModNormalize4(t);
		Load256(r, t);
		if (ExpBitPMinus2(bit))
		{
			_ModMult(t, r, base);
			ModNormalize4(t);
			Load256(r, t);
		}
	}
}

// Full 256-bit track increment (jumps that are not powers of two).
__device__ __forceinline__ void AddScalar4Dev(uint64_t* track, const uint64_t* s)
{
	uint64_t carry = 0;
	for (int i = 0; i < 4; i++)
	{
		uint64_t a = track[i], b = s[i];
		uint64_t r = a + b;
		uint64_t c1 = (r < a) ? 1ULL : 0ULL;
		uint64_t r2 = r + carry;
		uint64_t c2 = (r2 < r) ? 1ULL : 0ULL;
		track[i] = r2;
		carry = c1 | c2;
	}
}

// Full 256-bit track decrement (down jumps with custom scalars).
__device__ __forceinline__ void SubScalar4Dev(uint64_t* track, const uint64_t* s)
{
	uint64_t borrow = 0;
	for (int i = 0; i < 4; i++)
	{
		uint64_t a = track[i], b = s[i];
		uint64_t r = a - b;
		uint64_t b1 = (a < b) ? 1ULL : 0ULL;
		uint64_t r2 = r - borrow;
		uint64_t b2 = (r < borrow) ? 1ULL : 0ULL;
		track[i] = r2;
		borrow = b1 | b2;
	}
}

// Direction of the next jump (same rule as JumpDown() on the host):
//   dirMode 0 = up, 1 = down, 2 = even y -> up, 3 = even y -> down.
__device__ __forceinline__ bool JumpDownDev(int dirMode, const uint64_t* y)
{
	if (dirMode == 1)
		return true;
	if (dirMode < 2)
		return false;
	const bool odd = (y[0] & 1ULL) != 0ULL;
	return (dirMode == 2) ? odd : !odd;
}

// track -= 1: the parity modes jump down with -(J + G), so the track loses one
// extra unit (keeps the mean jump and breaks the P -> P+J -> P 2-cycle).
__device__ __forceinline__ void Dec1Dev(uint64_t* track)
{
	uint64_t borrow = 1ULL;
	for (int i = 0; i < 4 && borrow; i++)
	{
		uint64_t o = track[i];
		track[i] = o - borrow;
		borrow = (o < borrow) ? 1ULL : 0ULL;
	}
}

// Bucket selection (declared here, defined below):
//   mode 0 = low32(x) mod K, 1 = leading-zero count (geometric),
//   mode 2 = hash(x) mod K,  3 = two table halves alternating by jump parity.
__device__ __forceinline__ uint32_t JumpBucket(const uint64_t* x, int K, int mode, int j);


// ---------------------------------------------------------------------------
// Kernel: J sequential jumps per kangaroo
// ---------------------------------------------------------------------------

__global__ void kangaroo_step_kernel(const uint64_t* __restrict__ jx,
	const uint64_t* __restrict__ jy,
	const uint64_t* __restrict__ jx2,
	const uint64_t* __restrict__ jy2,
	int K, int J, int n,
	uint64_t* __restrict__ sx,
	uint64_t* __restrict__ sy,
	uint64_t* __restrict__ out,
	const uint32_t* __restrict__ jexp, int mode, int dirMode)
{
	int i = blockIdx.x * blockDim.x + threadIdx.x;
	if (i >= n)
		return;

	uint64_t x[4];
	uint64_t y[4];
	Load256(x, sx + 4 * (size_t)i);
	Load256(y, sy + 4 * (size_t)i);

	uint64_t* o = out + (size_t)i * (size_t)J * 8;

	for (int j = 0; j < J; j++)
	{
		uint32_t bucket = JumpBucket(x, K, mode, j);
		// down jumps use the precomputed -(J) / -(J + G) points
		const bool down = JumpDownDev(dirMode, y);
		const bool useDown = down && jx2 != nullptr;
		uint64_t* jxp = (uint64_t*)(useDown ? jx2 : jx) + 4 * bucket;
		uint64_t* jyp = (uint64_t*)(useDown ? jy2 : jy) + 4 * bucket;

		uint64_t dx[4];
		ModSub256(dx, jxp, x);
		if ((dx[0] | dx[1] | dx[2] | dx[3]) == 0ULL)
		{
			// P == +/-J : degenerate jump. Mark the kangaroo as dead.
			for (int k = 0; k < 4; k++)
			{
				o[8 * j + k] = 0xFFFFFFFFFFFFFFFFULL;
				sx[4 * (size_t)i + k] = 0xFFFFFFFFFFFFFFFFULL;
			}
			return;
		}

		uint64_t dy[4];
		ModSub256(dy, jyp, y);

#if KANG_USE_GCD_INV
		uint64_t inv[5];
		Load256(inv, dx);
		inv[4] = 0;
		_ModInv(inv);
#else
		uint64_t inv[4];
		ModInvFermat(inv, dx);
#endif

		uint64_t s[4];
		_ModMult(s, dy, inv);
		ModNormalize4(s);

		uint64_t t[4];
		_ModSqr(t, s);
		ModSub256(t, t, x);
		uint64_t nx[4];
		ModSub256(nx, t, jxp);
		ModNormalize4(nx);

		ModSub256(t, x, nx);
		_ModMult(t, t, s);
		uint64_t ny[4];
		ModSub256(ny, t, y);
		ModNormalize4(ny);

		Load256(x, nx);
		Load256(y, ny);
		Load256(o + 8 * j, x);
		Load256(o + 8 * j + 4, y);
	}

	for (int k = 0; k < 4; k++)
	{
		sx[4 * (size_t)i + k] = x[k];
		sy[4 * (size_t)i + k] = y[k];
	}
}

__device__ __forceinline__ void AddJumpScalarDev(uint64_t* track, uint32_t bucket)
{
	int limb = (int)(bucket >> 6);
	uint64_t carry = 1ULL << (bucket & 63);
	for (int i = limb; i < 4 && carry; i++)
	{
		uint64_t o = track[i];
		track[i] = o + carry;
		carry = (track[i] < o) ? 1ULL : 0ULL;
	}
}

__device__ __forceinline__ void SubJumpScalarDev(uint64_t* track, uint32_t bucket)
{
	int limb = (int)(bucket >> 6);
	uint64_t borrow = 1ULL << (bucket & 63);
	for (int i = limb; i < 4 && borrow; i++)
	{
		uint64_t o = track[i];
		track[i] = o - borrow;
		borrow = (o < borrow) ? 1ULL : 0ULL;
	}
}

// Bucket selection: mode 0 = low32(x) mod K, mode 1 = leading-zero count of
// low32(x) clamped to K-1 (geometric law: bucket b has probability 2^-(b+1)).
__device__ __forceinline__ uint32_t JumpBucket(const uint64_t* x, int K, int mode, int j)
{
	uint32_t lo = (uint32_t)(x[0] & 0xFFFFFFFFULL);
	if (mode >= 8)
	{
		// per-word rules: 8..15 = clz x[w] (32 bits), 16..22 = clz x[w][w+1]
		// (two words = 64 bits), 23..30 = x[w] mod K
		int w = mode - 8;
		if (w < 8)
		{
			const uint32_t v = (uint32_t)(x[w >> 1] >> ((w & 1) * 32));
			const uint32_t z = (uint32_t)__clz(v);        // 32 for v == 0
			return (z < (uint32_t)K) ? z : (uint32_t)(K - 1);
		}
		if (mode < 23)
		{
			w = mode - 16;
			const uint64_t a = (uint32_t)(x[w >> 1] >> ((w & 1) * 32));
			const uint64_t b2 = (uint32_t)(x[(w + 1) >> 1] >> (((w + 1) & 1) * 32));
			const uint64_t v = a | (b2 << 32);
			const uint32_t z = (uint32_t)__clzll(v);      // 64 for v == 0
			return (z < (uint32_t)K) ? z : (uint32_t)(K - 1);
		}
		w = mode - 23;
		return (uint32_t)((uint32_t)(x[w >> 1] >> ((w & 1) * 32)) % (uint32_t)K);
	}
	if (mode == 1)
	{
		// geometric: bucket = leading zeros of the low 64 bits (0..64), so K up to
		// 65 is fully reachable; P(z) = 2^-(z+1)
		uint32_t z = (x[0] == 0ULL) ? 64u : (uint32_t)__clzll(x[0]);
		return (z < (uint32_t)K) ? z : (uint32_t)(K - 1);
	}
	if (mode == 2)
	{
		uint64_t h = x[0] ^ (x[0] >> 29) ^ (x[1] * 0x9E3779B97F4A7C15ULL);
		h ^= h >> 33;
		h *= 0xFF51AFD7ED558CCDULL;
		h ^= h >> 29;
		return (uint32_t)(h % (uint64_t)K);
	}
	if (mode == 3)
	{
		uint32_t half = (uint32_t)(K / 2);
		if (half < 1) half = 1;
		return (lo % half) + ((j & 1) ? half : 0u);
	}
	if (mode == 4)
		return (uint32_t)((x[0] >> 32) % (uint64_t)K);          // bits 32..63
	if (mode == 5)
		return (uint32_t)((x[0] ^ x[1] ^ x[2] ^ x[3]) % (uint64_t)K);
	if (mode == 6)
	{
		uint64_t c = (uint64_t)(__popcll(x[0]) + __popcll(x[1]) +
			__popcll(x[2]) + __popcll(x[3]));
		return (uint32_t)(c % (uint64_t)K);
	}
	if (mode == 7)
	{
		uint64_t h = x[0] * 0x9E3779B97F4A7C15ULL;
		h ^= h >> 32;
		return (uint32_t)(h % (uint64_t)K);
	}
	return lo % (uint32_t)K;
}

// GPU-DP kernel: jumps + distinguished-point filter + track accumulation on
// the device. Only DP hits (x + track + kangaroo/time index) go to the host.
__global__ void kangaroo_step_dp_kernel(const uint64_t* __restrict__ jx,
	const uint64_t* __restrict__ jy,
	const uint64_t* __restrict__ jx2,
	const uint64_t* __restrict__ jy2,
	int K, int J, int n,
	uint64_t* __restrict__ sx,
	uint64_t* __restrict__ sy,
	uint64_t* __restrict__ trk,
	uint64_t dpMask,
	DpHit* __restrict__ out,
	uint32_t* __restrict__ outCount,
	uint32_t dpMax,
	const uint32_t* __restrict__ jexp, int mode,
	const uint64_t* __restrict__ jscal, int dirMode,
	const uint64_t* __restrict__ eskx,
	const uint64_t* __restrict__ esky,
	const uint64_t* __restrict__ eskscal)
{
	int i = blockIdx.x * blockDim.x + threadIdx.x;
	if (i >= n)
		return;

	uint64_t x[4];
	uint64_t y[4];
	uint64_t track[4];
	Load256(x, sx + 4 * (size_t)i);
	Load256(y, sy + 4 * (size_t)i);
	Load256(track, trk + 4 * (size_t)i);

	// history for the cycle detection (RCKangaroo-style loop handling)
	uint32_t hist[4] = { (uint32_t)x[0], 0u, 0u, 0u };

	for (int j = 0; j < J; j++)
	{
		uint32_t bucket = JumpBucket(x, K, mode, j);
		const bool down = JumpDownDev(dirMode, y);
		const bool useDown = down && jx2 != nullptr;
		uint64_t* jxp = (uint64_t*)(useDown ? jx2 : jx) + 4 * bucket;
		uint64_t* jyp = (uint64_t*)(useDown ? jy2 : jy) + 4 * bucket;

		uint64_t dx[4];
		ModSub256(dx, jxp, x);
		if ((dx[0] | dx[1] | dx[2] | dx[3]) == 0ULL)
		{
			for (int k = 0; k < 4; k++)
				sx[4 * (size_t)i + k] = 0xFFFFFFFFFFFFFFFFULL;
			return;
		}

		uint64_t dy[4];
		ModSub256(dy, jyp, y);

		uint64_t inv[5];
		Load256(inv, dx);
		inv[4] = 0;
		_ModInv(inv);

		uint64_t s[4];
		_ModMult(s, dy, inv);
		ModNormalize4(s);

		uint64_t t[4];
		_ModSqr(t, s);
		ModSub256(t, t, x);
		uint64_t nx[4];
		ModSub256(nx, t, jxp);
		ModNormalize4(nx);

		ModSub256(t, x, nx);
		_ModMult(t, t, s);
		uint64_t ny[4];
		ModSub256(ny, t, y);
		ModNormalize4(ny);

		// RCKangaroo-style loop handling: a repeated point means a short cycle,
		// so one huge escape jump is appended (track += escape scalar)
		if (eskscal != nullptr)
		{
			bool cyc = false;
			const uint32_t h = (uint32_t)nx[0];
			for (int q = 0; q < 4; q++)
				if (hist[q] == h) { cyc = true; break; }
			if (cyc)
			{
				uint64_t dx2[4];
				ModSub256(dx2, (uint64_t*)eskx, nx);
				if ((dx2[0] | dx2[1] | dx2[2] | dx2[3]) != 0ULL)
				{
					uint64_t dy2[4];
					ModSub256(dy2, (uint64_t*)esky, ny);
					uint64_t inv2[5];
					Load256(inv2, dx2);
					inv2[4] = 0;
					_ModInv(inv2);
					uint64_t s2[4];
					_ModMult(s2, dy2, inv2);
					ModNormalize4(s2);
					uint64_t t2[4];
					_ModSqr(t2, s2);
					ModSub256(t2, t2, nx);
					uint64_t ex2[4];
					ModSub256(ex2, t2, (uint64_t*)eskx);
					ModNormalize4(ex2);
					ModSub256(t2, nx, ex2);
					_ModMult(t2, t2, s2);
					uint64_t ey2[4];
					ModSub256(ey2, t2, ny);
					ModNormalize4(ey2);
					Load256(nx, ex2);
					Load256(ny, ey2);
					AddScalar4Dev(track, eskscal);
				}
			}
			for (int q = 3; q > 0; q--)
				hist[q] = hist[q - 1];
			hist[0] = (uint32_t)nx[0];
		}

		if (down)
		{
			if (jscal) SubScalar4Dev(track, jscal + 4 * bucket);
			else SubJumpScalarDev(track, jexp ? jexp[bucket] : bucket);
			if (dirMode >= 2)
				Dec1Dev(track);          // down = -(J + G)
		}
		else
		{
			if (jscal) AddScalar4Dev(track, jscal + 4 * bucket);
			else AddJumpScalarDev(track, jexp ? jexp[bucket] : bucket);
		}
		Load256(x, nx);
		Load256(y, ny);

		if ((x[0] & dpMask) == 0ULL)
		{
			uint32_t pos = atomicAdd(outCount, 1u);
			if (pos < dpMax)
			{
				DpHit h;
				Load256(h.x, x);
				Load256(h.track, track);
				h.idx = (uint32_t)i;
				h.step = (uint32_t)j;
				out[pos] = h;
			}
		}
	}

	for (int k = 0; k < 4; k++)
	{
		sx[4 * (size_t)i + k] = x[k];
		sy[4 * (size_t)i + k] = y[k];
		trk[4 * (size_t)i + k] = track[k];
	}
}


// ---------------------------------------------------------------------------
// Batch-inversion kernel: one thread owns G kangaroos and inverts all their dx
// values with a single _ModInv (Montgomery trick), so the modular inverse is
// amortized over 32*G jumps per warp instead of 32.
// ---------------------------------------------------------------------------

template <int G>
__global__ void kangaroo_step_dp_batch_kernel(const uint64_t* __restrict__ jx,
	const uint64_t* __restrict__ jy,
	const uint64_t* __restrict__ jx2,
	const uint64_t* __restrict__ jy2,
	int K, int J, int n,
	uint64_t* __restrict__ sx,
	uint64_t* __restrict__ sy,
	uint64_t* __restrict__ trk,
	uint64_t dpMask,
	DpHit* __restrict__ out,
	uint32_t* __restrict__ outCount,
	uint32_t dpMax,
	const uint32_t* __restrict__ jexp, int mode,
	const uint64_t* __restrict__ jscal, int dirMode)
{
	int tid = blockIdx.x * blockDim.x + threadIdx.x;
	int base = tid * G;
	if (base >= n)
		return;

	uint64_t x[G][4];
	uint64_t y[G][4];
	uint64_t tk[G][4];
	bool alive[G];

	for (int g = 0; g < G; g++)
	{
		alive[g] = (base + g) < n;
		size_t src = alive[g] ? (size_t)(base + g) : 0;
		Load256(x[g], sx + 4 * src);
		Load256(y[g], sy + 4 * src);
		Load256(tk[g], trk + 4 * src);
	}

	for (int j = 0; j < J; j++)
	{
		uint64_t dx[G][4];
		uint64_t dy[G][4];
		uint64_t* jxp[G];
		uint64_t* jyp[G];
		uint32_t bucket[G];
		bool bad[G];
		bool down[G];

		for (int g = 0; g < G; g++)
		{
			bucket[g] = JumpBucket(x[g], K, mode, j);
			down[g] = JumpDownDev(dirMode, y[g]);
			const bool ud = down[g] && jx2 != nullptr;
			jxp[g] = (uint64_t*)(ud ? jx2 : jx) + 4 * bucket[g];
			jyp[g] = (uint64_t*)(ud ? jy2 : jy) + 4 * bucket[g];

			ModSub256(dx[g], jxp[g], x[g]);
			bad[g] = (dx[g][0] | dx[g][1] | dx[g][2] | dx[g][3]) == 0ULL;
			if (bad[g])
			{
				dx[g][0] = 1ULL;
				dx[g][1] = 0ULL;
				dx[g][2] = 0ULL;
				dx[g][3] = 0ULL;
			}
			ModSub256(dy[g], jyp[g], y[g]);
		}

		// Montgomery: prefix products, one inverse, then recover each 1/dx
		uint64_t prefix[G][4];
		Load256(prefix[0], dx[0]);
		for (int g = 1; g < G; g++)
		{
			uint64_t t[4];
			_ModMult(t, prefix[g - 1], dx[g]);
			ModNormalize4(t);
			Load256(prefix[g], t);
		}
		uint64_t inv[5];
		Load256(inv, prefix[G - 1]);
		inv[4] = 0;
		_ModInv(inv);

		uint64_t invdx[G][4];
		uint64_t cur[4];
		Load256(cur, inv);
		for (int g = G - 1; g >= 0; g--)
		{
			if (g == 0)
			{
				Load256(invdx[0], cur);
			}
			else
			{
				uint64_t t[4];
				_ModMult(t, cur, prefix[g - 1]);
				ModNormalize4(t);
				Load256(invdx[g], t);
			}
			uint64_t t2[4];
			_ModMult(t2, cur, dx[g]);
			ModNormalize4(t2);
			Load256(cur, t2);
		}

		for (int g = 0; g < G; g++)
		{
			if (!alive[g] || bad[g])
				continue;

			uint64_t s[4];
			_ModMult(s, dy[g], invdx[g]);
			ModNormalize4(s);

			uint64_t t[4];
			_ModSqr(t, s);
			ModSub256(t, t, x[g]);
			uint64_t nx[4];
			ModSub256(nx, t, jxp[g]);
			ModNormalize4(nx);

			ModSub256(t, x[g], nx);
			_ModMult(t, t, s);
			uint64_t ny[4];
			ModSub256(ny, t, y[g]);
			ModNormalize4(ny);

			if (down[g])
			{
				if (jscal) SubScalar4Dev(tk[g], jscal + 4 * bucket[g]);
				else SubJumpScalarDev(tk[g], jexp ? jexp[bucket[g]] : bucket[g]);
				if (dirMode >= 2)
					Dec1Dev(tk[g]);      // down = -(J + G)
			}
			else
			{
				if (jscal) AddScalar4Dev(tk[g], jscal + 4 * bucket[g]);
				else AddJumpScalarDev(tk[g], jexp ? jexp[bucket[g]] : bucket[g]);
			}
			Load256(x[g], nx);
			Load256(y[g], ny);

			if ((nx[0] & dpMask) == 0ULL)
			{
				uint32_t pos = atomicAdd(outCount, 1u);
				if (pos < dpMax)
				{
					DpHit h;
					Load256(h.x, nx);
					Load256(h.track, tk[g]);
					h.idx = (uint32_t)(base + g);
					h.step = (uint32_t)j;
					out[pos] = h;
				}
			}
		}
	}

	for (int g = 0; g < G; g++)
	{
		if (!alive[g])
			continue;
		for (int k = 0; k < 4; k++)
		{
			sx[4 * (size_t)(base + g) + k] = x[g][k];
			sy[4 * (size_t)(base + g) + k] = y[g][k];
			trk[4 * (size_t)(base + g) + k] = tk[g][k];
		}
	}
}

namespace
{
	struct GpuJumper : public IJumper
	{
		int device = -1;
		int maxN = 0;
		int stateCap = 0;
		int jumpsCap = 0;
		int n = 0;
		int K = 0;

		uint64_t* djx = nullptr;
		uint64_t* djy = nullptr;
		uint64_t* djx2 = nullptr;      // down points (per-point direction modes)
		uint64_t* djy2 = nullptr;
		uint64_t* desx = nullptr;      // escape point (cycle breaking)
		uint64_t* desy = nullptr;
		uint64_t* descal = nullptr;    // escape scalar (track increment)
		uint64_t* dsx = nullptr;
		uint64_t* dsy = nullptr;
		uint64_t* dout = nullptr;
		uint64_t* hout = nullptr;

		// GPU-DP mode
		uint64_t* dtrk = nullptr;
		DpHit* ddp = nullptr;
		uint32_t* ddpCount = nullptr;
		DpHit* hdp = nullptr;
		uint32_t* hdpCount = nullptr;
		uint32_t dpCap = 0;
		int batch_ = 0;

		// jump table layout
		uint32_t* djexp = nullptr;
		uint64_t* djscal = nullptr;
		int tblMode_ = 0;
		int tblK_ = 0;
		int dirMode_ = 0;          // 0/1 = up/down, 2/3 = by the parity of y
		bool escape_ = false;      // escape point loaded (DP on GPU)

		std::string name_;

		~GpuJumper()
		{
			if (djx) cudaFree(djx);
			if (djy) cudaFree(djy);
			if (djx2) cudaFree(djx2);
			if (djy2) cudaFree(djy2);
			if (desx) cudaFree(desx);
			if (desy) cudaFree(desy);
			if (descal) cudaFree(descal);
			if (dsx) cudaFree(dsx);
			if (dsy) cudaFree(dsy);
			if (dout) cudaFree(dout);
			if (hout) cudaFreeHost(hout);
			if (dtrk) cudaFree(dtrk);
			if (ddp) cudaFree(ddp);
			if (ddpCount) cudaFree(ddpCount);
			if (hdp) cudaFreeHost(hdp);
			if (hdpCount) cudaFreeHost(hdpCount);
			if (djexp) cudaFree(djexp);
			if (djscal) cudaFree(djscal);
		}

		bool setScalars(const uint64_t* scal, int k) override
		{
			if (!scal)
				return true;                 // powers of two: bit path stays in use
			if (k < 2 || k > 256)
				return false;
			if (!djscal)
			{
				cudaError_t e = cudaMalloc((void**)&djscal, 256 * 4 * sizeof(uint64_t));
				if (e != cudaSuccess)
				{
					djscal = nullptr;
					return false;
				}
			}
			cudaError_t e = cudaMemcpy(djscal, scal, (size_t)k * 4 * sizeof(uint64_t),
				cudaMemcpyHostToDevice);
			return e == cudaSuccess;
		}

		bool setTable(const uint32_t* exps, int k, int mode) override
		{
			if (k < 2 || k > 256)
				return false;
			tblMode_ = (mode >= 0 && mode <= 7) ? mode : 0;
			tblK_ = k;
			if (!djexp)
			{
				cudaError_t e = cudaMalloc((void**)&djexp, 256 * sizeof(uint32_t));
				if (e != cudaSuccess)
				{
					exps = nullptr;
					djexp = nullptr;
					return false;
				}
			}
			std::vector<uint32_t> def;
			if (!exps)
			{
				def.resize((size_t)k);
				for (int i = 0; i < k; i++)
					def[(size_t)i] = (uint32_t)i;
				exps = def.data();
			}
			cudaError_t e = cudaMemcpy(djexp, exps, (size_t)k * sizeof(uint32_t), cudaMemcpyHostToDevice);
			return e == cudaSuccess;
		}

		const char* name() const override { return name_.c_str(); }

		bool allocateOut(int nKang, int J, std::string& err)
		{
			if (dout && jumpsCap >= J && maxN >= nKang)
				return true;
			if (dout) { cudaFree(dout); dout = nullptr; }
			if (hout) { cudaFreeHost(hout); hout = nullptr; }
			size_t bytes = (size_t)nKang * (size_t)J * 64;   // x and y per jump
			cudaError_t e = cudaMalloc((void**)&dout, bytes);
			if (e != cudaSuccess) { err = std::string("cudaMalloc(out): ") + cudaGetErrorString(e); return false; }
			e = cudaHostAlloc((void**)&hout, bytes, cudaHostAllocDefault);
			if (e != cudaSuccess) { err = std::string("cudaHostAlloc(out): ") + cudaGetErrorString(e); return false; }
			jumpsCap = J;
			maxN = nKang;
			return true;
		}

		bool upload(const KangState* states, int count,
			const uint64_t* jx, const uint64_t* jy, int k, std::string& err) override
		{
			if (count <= 0 || k < 2 || k > 256)
			{
				err = "GPU engine: invalid parameters";
				return false;
			}
			if (count > stateCap)
			{
				if (dsx) { cudaFree(dsx); dsx = nullptr; }
				if (dsy) { cudaFree(dsy); dsy = nullptr; }
				if (dtrk) { cudaFree(dtrk); dtrk = nullptr; }
				cudaError_t e = cudaMalloc((void**)&dsx, (size_t)count * 32);
				if (e != cudaSuccess) { err = std::string("cudaMalloc(state): ") + cudaGetErrorString(e); return false; }
				e = cudaMalloc((void**)&dsy, (size_t)count * 32);
				if (e != cudaSuccess) { err = std::string("cudaMalloc(state): ") + cudaGetErrorString(e); return false; }
				e = cudaMalloc((void**)&dtrk, (size_t)count * 32);
				if (e != cudaSuccess) { err = std::string("cudaMalloc(track): ") + cudaGetErrorString(e); return false; }
				stateCap = count;
			}

			n = count;
			K = k;

			// fresh herd: tracks start at zero
			cudaMemset(dtrk, 0, (size_t)n * 32);

			if (!ddpCount)
			{
				cudaError_t e0 = cudaMalloc((void**)&ddpCount, sizeof(uint32_t));
				if (e0 != cudaSuccess) { err = std::string("cudaMalloc(dpCount): ") + cudaGetErrorString(e0); return false; }
				e0 = cudaHostAlloc((void**)&hdpCount, sizeof(uint32_t), cudaHostAllocDefault);
				if (e0 != cudaSuccess) { err = std::string("cudaHostAlloc(dpCount): ") + cudaGetErrorString(e0); return false; }
			}

			std::vector<uint64_t> hx((size_t)n * 4), hy((size_t)n * 4);
			for (int i = 0; i < n; i++)
			{
				for (int l = 0; l < 4; l++)
				{
					hx[(size_t)i * 4 + l] = states[i].x[l];
					hy[(size_t)i * 4 + l] = states[i].y[l];
				}
			}
			cudaError_t e = cudaMemcpy(dsx, hx.data(), (size_t)n * 32, cudaMemcpyHostToDevice);
			if (e != cudaSuccess) { err = std::string("cudaMemcpy(state): ") + cudaGetErrorString(e); return false; }
			e = cudaMemcpy(dsy, hy.data(), (size_t)n * 32, cudaMemcpyHostToDevice);
			if (e != cudaSuccess) { err = std::string("cudaMemcpy(state): ") + cudaGetErrorString(e); return false; }

			if (!djx)
			{
				e = cudaMalloc((void**)&djx, 256 * 32);
				if (e != cudaSuccess) { err = std::string("cudaMalloc(jump): ") + cudaGetErrorString(e); return false; }
				e = cudaMalloc((void**)&djy, 256 * 32);
				if (e != cudaSuccess) { err = std::string("cudaMalloc(jump): ") + cudaGetErrorString(e); return false; }
			}
			e = cudaMemcpy(djx, jx, (size_t)K * 32, cudaMemcpyHostToDevice);
			if (e != cudaSuccess) { err = std::string("cudaMemcpy(jump): ") + cudaGetErrorString(e); return false; }
			e = cudaMemcpy(djy, jy, (size_t)K * 32, cudaMemcpyHostToDevice);
			if (e != cudaSuccess) { err = std::string("cudaMemcpy(jump): ") + cudaGetErrorString(e); return false; }

			return true;
		}

		const uint64_t* step(int jumps, std::string& err) override
		{
			if (n <= 0)
			{
				err = "GPU engine: not initialized";
				return nullptr;
			}
			if (!allocateOut(n, jumps, err))
				return nullptr;

			int threads = 128;
			int blocks = (n + threads - 1) / threads;
			kangaroo_step_kernel<<<blocks, threads>>>(djx, djy, djx2, djy2, K, jumps, n, dsx, dsy, dout, djexp, tblMode_, dirMode_);
			cudaError_t e = cudaGetLastError();
			if (e != cudaSuccess)
			{
				err = std::string("kernel launch: ") + cudaGetErrorString(e);
				return nullptr;
			}
			e = cudaMemcpy(hout, dout, (size_t)n * (size_t)jumps * 64, cudaMemcpyDeviceToHost);
			if (e != cudaSuccess)
			{
				err = std::string("cudaMemcpy(out): ") + cudaGetErrorString(e);
				return nullptr;
			}
			return hout;
		}

		bool setBatchMode(int batch) override
		{
			if (batch >= -1 && batch <= 8)
			{
				batch_ = batch;
				return true;
			}
			return false;
		}

		bool setEscape(const uint64_t* jx, const uint64_t* jy, const uint64_t* scal) override
		{
			if (!jx || !jy || !scal)
				return false;
			if (!desx)
			{
				cudaError_t e = cudaMalloc((void**)&desx, 32);
				if (e != cudaSuccess) { desx = nullptr; return false; }
				e = cudaMalloc((void**)&desy, 32);
				if (e != cudaSuccess) { desy = nullptr; return false; }
				e = cudaMalloc((void**)&descal, 32);
				if (e != cudaSuccess) { descal = nullptr; return false; }
			}
			cudaError_t e = cudaMemcpy(desx, jx, 32, cudaMemcpyHostToDevice);
			if (e != cudaSuccess) return false;
			e = cudaMemcpy(desy, jy, 32, cudaMemcpyHostToDevice);
			if (e != cudaSuccess) return false;
			e = cudaMemcpy(descal, scal, 32, cudaMemcpyHostToDevice);
			escape_ = (e == cudaSuccess);
			return escape_;
		}

		bool setDirection(int mode) override
		{
			if (mode < 0 || mode > 3)
				return false;
			dirMode_ = mode;
			return true;
		}

		bool setDownTable(const uint64_t* jx, const uint64_t* jy, int k) override
		{
			if (!jx || !jy || k < 2 || k > 256)
				return false;
			if (!djx2)
			{
				cudaError_t e = cudaMalloc((void**)&djx2, 256 * 32);
				if (e != cudaSuccess) { djx2 = nullptr; return false; }
				e = cudaMalloc((void**)&djy2, 256 * 32);
				if (e != cudaSuccess) { djy2 = nullptr; return false; }
			}
			cudaError_t e = cudaMemcpy(djx2, jx, (size_t)k * 32, cudaMemcpyHostToDevice);
			if (e != cudaSuccess)
				return false;
			e = cudaMemcpy(djy2, jy, (size_t)k * 32, cudaMemcpyHostToDevice);
			return e == cudaSuccess;
		}

		int stepDp(int jumps, int dpBits, const DpHit** hits, std::string& err) override
		{
			if (n <= 0 || !dtrk)
			{
				err = "GPU engine: not initialized";
				return -1;
			}
			if (dpBits < 0 || dpBits > 63)
			{
				err = "GPU DP: dpBit должен быть 0..63";
				return -1;
			}

			// Buffer sizing: expected DP hits = n*J / 2^dp, with headroom.
			double expected = (double)n * (double)jumps / std::pow(2.0, (double)dpBits);
			double capD = expected * 4.0 + 1024.0;
			if (capD > 2000000.0) capD = 2000000.0;
			if (capD < 1024.0) capD = 1024.0;
			uint32_t need = (uint32_t)capD;

			if (!ddp || dpCap < need)
			{
				if (ddp) { cudaFree(ddp); ddp = nullptr; }
				if (hdp) { cudaFreeHost(hdp); hdp = nullptr; }
				cudaError_t e = cudaMalloc((void**)&ddp, (size_t)need * sizeof(DpHit));
				if (e != cudaSuccess) { err = std::string("cudaMalloc(dp): ") + cudaGetErrorString(e); return -1; }
				e = cudaHostAlloc((void**)&hdp, (size_t)need * sizeof(DpHit), cudaHostAllocDefault);
				if (e != cudaSuccess) { err = std::string("cudaHostAlloc(dp): ") + cudaGetErrorString(e); return -1; }
				dpCap = need;
			}

			cudaMemset(ddpCount, 0, sizeof(uint32_t));
			uint64_t dpMask = (dpBits <= 0) ? 0ULL : ((1ULL << dpBits) - 1ULL);

			int threads = 128;
			int blocks = (n + threads - 1) / threads;
			// G = kangaroos per thread in the batch-inversion kernel.
			// Auto: keep at least ~2k threads so the SMs stay busy.
			int G = batch_;
			if (G < 0)
			{
				if (n >= 32768)
					G = 8;
				else if (n >= 16384)
					G = 4;
				else if (n >= 4096)
					G = 2;
				else
					G = 0;
			}
			if (G > 0)
			{
				int groups = (n + G - 1) / G;
				int gblocks = (groups + threads - 1) / threads;
				switch (G)
				{
				case 2:
					kangaroo_step_dp_batch_kernel<2><<<gblocks, threads>>>(djx, djy, djx2, djy2, K, jumps, n,
						dsx, dsy, dtrk, dpMask, ddp, ddpCount, dpCap, djexp, tblMode_, djscal, dirMode_);
					break;
				case 4:
					kangaroo_step_dp_batch_kernel<4><<<gblocks, threads>>>(djx, djy, djx2, djy2, K, jumps, n,
						dsx, dsy, dtrk, dpMask, ddp, ddpCount, dpCap, djexp, tblMode_, djscal, dirMode_);
					break;
				case 8:
					kangaroo_step_dp_batch_kernel<8><<<gblocks, threads>>>(djx, djy, djx2, djy2, K, jumps, n,
						dsx, dsy, dtrk, dpMask, ddp, ddpCount, dpCap, djexp, tblMode_, djscal, dirMode_);
					break;
				default:
					G = 0;
					break;
				}
			}
			if (G == 0)
			{
				kangaroo_step_dp_kernel<<<blocks, threads>>>(djx, djy, djx2, djy2, K, jumps, n, dsx, dsy,
					dtrk, dpMask, ddp, ddpCount, dpCap, djexp, tblMode_, djscal, dirMode_,
					escape_ ? desx : nullptr, escape_ ? desy : nullptr,
					escape_ ? descal : nullptr);
			}
			cudaError_t e = cudaGetLastError();
			if (e != cudaSuccess)
			{
				err = std::string("kernel launch (DP): ") + cudaGetErrorString(e);
				return -1;
			}
			e = cudaMemcpy(hdpCount, ddpCount, sizeof(uint32_t), cudaMemcpyDeviceToHost);
			if (e != cudaSuccess)
			{
				err = std::string("cudaMemcpy(dpCount): ") + cudaGetErrorString(e);
				return -1;
			}
			uint32_t total = *hdpCount;
			uint32_t cnt = total;
			if (cnt > dpCap)
				cnt = dpCap;
			if (cnt > 0)
			{
				e = cudaMemcpy(hdp, ddp, (size_t)cnt * sizeof(DpHit), cudaMemcpyDeviceToHost);
				if (e != cudaSuccess)
				{
					err = std::string("cudaMemcpy(dp): ") + cudaGetErrorString(e);
					return -1;
				}
			}
			*hits = hdp;
			if (total > dpCap)
			{
				err = "буфер DP переполнен (слишком мал dpBit)";
				return -2;
			}
			return (int)cnt;
		}

		bool readTracks(uint64_t* tracks, int count) override
		{
			if (!dtrk || count != n || !tracks)
				return false;
			return cudaMemcpy(tracks, dtrk, (size_t)n * 32, cudaMemcpyDeviceToHost) == cudaSuccess;
		}

		bool readStates(KangState* out, int count) override
		{
			if (count != n || !out)
				return false;
			std::vector<uint64_t> hx((size_t)n * 4), hy((size_t)n * 4);
			if (cudaMemcpy(hx.data(), dsx, (size_t)n * 32, cudaMemcpyDeviceToHost) != cudaSuccess)
				return false;
			if (cudaMemcpy(hy.data(), dsy, (size_t)n * 32, cudaMemcpyDeviceToHost) != cudaSuccess)
				return false;
			for (int i = 0; i < n; i++)
			{
				for (int l = 0; l < 4; l++)
				{
					out[i].x[l] = hx[(size_t)i * 4 + l];
					out[i].y[l] = hy[(size_t)i * 4 + l];
				}
			}
			return true;
		}
	};
}
IJumper* CreateGpuJumper(int deviceId, int maxKangaroos, int jumpsPerStep, std::string& err)
{
	int count = 0;
	cudaError_t e = cudaGetDeviceCount(&count);
	if (e != cudaSuccess)
	{
		err = std::string("CUDA runtime: ") + cudaGetErrorString(e);
		return nullptr;
	}
	if (count <= 0)
	{
		err = "CUDA devices not found";
		return nullptr;
	}
	if (deviceId < 0 || deviceId >= count)
	{
		err = "CUDA device index out of range";
		return nullptr;
	}

	e = cudaSetDevice(deviceId);
	if (e != cudaSuccess)
	{
		err = std::string("cudaSetDevice: ") + cudaGetErrorString(e);
		return nullptr;
	}

	cudaDeviceProp prop;
	e = cudaGetDeviceProperties(&prop, deviceId);
	if (e != cudaSuccess)
	{
		err = std::string("cudaGetDeviceProperties: ") + cudaGetErrorString(e);
		return nullptr;
	}

	GpuJumper* j = new GpuJumper();
	j->device = deviceId;

	// The output buffer for the CPU-DP mode is allocated lazily in step().
	// In GPU-DP mode it is not needed at all, so huge herds cost nothing extra.
	(void)maxKangaroos;
	(void)jumpsPerStep;

	char buf[512];
	snprintf(buf, sizeof(buf), "GPU #%d: %s (%d SM, CC %d.%d)",
		deviceId, prop.name, prop.multiProcessorCount, prop.major, prop.minor);
	j->name_ = buf;
	return j;
}

extern "C" int kgpu_device_count()
{
	int count = 0;
	if (cudaGetDeviceCount(&count) != cudaSuccess)
		return 0;
	return count;
}

extern "C" int kgpu_device_info(int device, char* name, int nameLen, int* sms, int* major, int* minor)
{
	cudaDeviceProp prop;
	if (cudaGetDeviceProperties(&prop, device) != cudaSuccess)
		return -1;
	if (name && nameLen > 0)
	{
		strncpy(name, prop.name, nameLen - 1);
		name[nameLen - 1] = 0;
	}
	if (sms) *sms = prop.multiProcessorCount;
	if (major) *major = prop.major;
	if (minor) *minor = prop.minor;
	return 0;
}

