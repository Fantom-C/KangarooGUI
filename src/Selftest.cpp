// Non-GUI self test: runs the solver on a known key with the CPU engine and
// (if available) the CUDA engine. Report goes to selftest_report.txt.
#include <cstdio>
#include <cstring>
#include <chrono>
#include <memory>
#include <string>
#include <vector>

#include "Solver.h"
#include "GpuInfo.h"
#include "Jumper.h"
#include "Rng.h"

namespace
{
	std::string g_report;

	void rep(const std::string& s)
	{
		g_report += s;
		g_report += "\n";
	}

	bool runCase(const char* name, int tame, int wild, int dirMode, int dpBits,
		bool useGpu, std::string& why, int tameMode = 0, int wildMode = 0, bool dpGpu = false,
		int gpuBatch = -1, int kOverride = -1, int tblShape = -1, int tblShift = 0,
		uint64_t iterCap = 3000000, int tblRule = 0, int wildStepDiv = 0,
		int tameSpan = 8, int tameStart = 0, int rangeBits = 30,
		const char* keyDec = "1000000003")
	{
		Int x;
		x.SetBase10(keyDec);           // inside [2^(rangeBits-1), 2^rangeBits)
		ECPoint Q = secp::GetPub(x);
		if (Q.infinity)
		{
			why = "GetPub(x) = infinity";
			return false;
		}

		SolverConfig cfg;
		cfg.Qx.Set(&Q.x);
		cfg.Qy.Set(&Q.y);
		cfg.hasXHint = true;
		cfg.xHint.Set(&x);
		cfg.rangeMin.SetInt32(1);
		cfg.rangeMin.ShiftL(rangeBits - 1);
		cfg.rangeMax.SetInt32(1);
		cfg.rangeMax.ShiftL(rangeBits);
		cfg.K = (kOverride > 0) ? kOverride : 18;
		if (tblShape >= 0)
		{
			cfg.tableShape = tblShape;
			cfg.bucketRule = tblRule;
			if (tblShape != 5)             // shape 5 = uniform scalars (built by solver)
			{
				cfg.tableExp.resize((size_t)cfg.K, 0);
				for (int i = 0; i < cfg.K; i++)
					cfg.tableExp[(size_t)i] = i + tblShift;
			}
		}
		cfg.dpBits = dpBits;
		cfg.maxIter = iterCap;
		cfg.jumpsPerStep = 256;
		cfg.tameCount = tame;
		cfg.wildCount = wild;
		cfg.tameMode = tameMode;
		cfg.wildMode = wildMode;
		cfg.wildStepDiv = wildStepDiv;
		cfg.tameSpanEighths = tameSpan;
		cfg.tameStartEighths = tameStart;
		cfg.dpOnGpu = dpGpu;
		cfg.gpuBatch = gpuBatch;
		cfg.dirMode = dirMode;
		cfg.useGpu = useGpu;
		cfg.deviceId = 0;

		bool engineGpu = false;
		std::string errLine;

		Solver solver(cfg,
			[&](const std::string& t, int cls)
			{
				if (cls == SLOG_ERR)
					errLine = t;
			},
			[&](const SolverStats& s)
			{
				if (s.gpu)
					engineGpu = true;
			},
			[](const SolverResult&) {});

		SolverResult r = solver.execute();

		char buf[768];
		snprintf(buf, sizeof(buf),
			"%-10s tame=%d wild=%d dir=%d dp=%d reqGpu=%d engineGpu=%d tmode=%d wmode=%d dpGpu=%d -> found=%d key=%s verify=%d iter=%llu jumps=%llu time=%.3fs speed=%.0f/s dpX=%llu",
			name, tame, wild, dirMode, dpBits, useGpu ? 1 : 0, engineGpu ? 1 : 0,
			tameMode, wildMode, dpGpu ? 1 : 0,
			r.found ? 1 : 0, r.hasKey ? r.key.GetBase10().c_str() : "-",
			r.verifyOK ? 1 : 0, (unsigned long long)r.iterations,
			(unsigned long long)r.jumps, r.elapsed, r.speed,
			(unsigned long long)r.dpCollisions);
		rep(buf);

		// collision pair: which tame met which wild (indexes + 256-bit tracks)
		if (r.found && r.tameIdx >= 0 && r.wildIdx >= 0)
		{
			Int tt, wt;
			TrackToOrder(r.tameTrack, tt);
			TrackToOrder(r.wildTrack, wt);
			rep("  collide: tame #" + std::to_string(r.tameIdx) +
				" / wild #" + std::to_string(r.wildIdx) +
				"  track_t=0x" + tt.GetBase16() + "  track_w=0x" + wt.GetBase16());
		}
		else if (r.found)
		{
			rep("  FAIL: collision pair is not reported (tameIdx/wildIdx)");
			why = "no collision pair";
			return false;
		}

		if (r.error)
		{
			rep("  error: " + r.errorMsg);
			why = r.errorMsg;
			return false;
		}
		if (useGpu && !engineGpu)
		{
			rep("  FAIL: GPU engine was not used (fallback to CPU)");
			why = "gpu not used";
			return false;
		}
		if (!r.found)
		{
			rep("  FAIL: key not found");
			why = "not found";
			return false;
		}
		if (!r.verifyOK)
		{
			rep("  FAIL: GetPub(key) != Q");
			why = "verify";
			return false;
		}
		if (!r.hintMatch)
		{
			rep("  FAIL: key != expected");
			why = "key mismatch";
			return false;
		}
		if (!r.inRange)
		{
			rep("  FAIL: key outside range");
			why = "range";
			return false;
		}
		rep("  PASS");
		return true;
	}

	// Engine direction sanity: a chain of jumps must match the points computed
	// with secp::Add, for all four direction modes.
	bool jumpSanity(std::string& why)
	{
		secp::Init();
		ECPoint P = secp::GetPub(Int((int64_t)12345));
		ECPoint J = secp::GetPub(Int((int64_t)1000));
		if (P.infinity || J.infinity)
		{
			why = "GetPub(5G/2G) failed";
			return false;
		}

		const int STEPS = 8;
		for (int mode = 0; mode <= 3; mode++)
		{
			// down points: -(J) for L, -(J + G) for the parity modes
			ECPoint Jd = J;
			if (mode >= 2)
				Jd = secp::Add(Jd, secp::G);
			Jd = secp::Neg(Jd);

			// expected walk (same rule as JumpDown)
			ECPoint want[STEPS];
			ECPoint cur = P;
			for (int j = 0; j < STEPS; j++)
			{
				const bool oddY = (cur.y.bits64[0] & 1ULL) != 0ULL;
				bool down = (mode == 1) || (mode == 2 && oddY) || (mode == 3 && !oddY);
				cur = secp::Add(cur, down ? Jd : J);
				want[j] = cur;
			}

			KangState st[1];
			memcpy(st[0].x, P.x.bits64, 32);
			memcpy(st[0].y, P.y.bits64, 32);
			uint64_t jx[8], jy[8], jx2[8], jy2[8];
			for (int k = 0; k < 2; k++)
			{
				memcpy(jx + 4 * k, J.x.bits64, 32);
				memcpy(jy + 4 * k, J.y.bits64, 32);
				memcpy(jx2 + 4 * k, Jd.x.bits64, 32);
				memcpy(jy2 + 4 * k, Jd.y.bits64, 32);
			}

			std::unique_ptr<IJumper> e(CreateCpuJumper());
			std::string err;
			uint32_t exps[2] = { 1, 1 };
			e->setTable(exps, 2, 0);
			if (!e->setDirection(mode))
			{
				why = "setDirection failed";
				return false;
			}
			if (mode != 0 && !e->setDownTable(jx2, jy2, 2))
			{
				why = "setDownTable failed";
				return false;
			}
			if (!e->upload(st, 1, jx, jy, 2, err))
			{
				why = "upload: " + err;
				return false;
			}
			const uint64_t* out = e->step(STEPS, err);
			if (!out)
			{
				why = "step: " + err;
				return false;
			}
			for (int j = 0; j < STEPS; j++)
			{
				Int gx, gy;
				memcpy(gx.bits64, out + 8 * j, 32);
				gx.bits64[4] = 0;
				memcpy(gy.bits64, out + 8 * j + 4, 32);
				gy.bits64[4] = 0;
				if (!gx.IsEqual(&want[j].x) || !gy.IsEqual(&want[j].y))
				{
					why = "mode " + std::to_string(mode) + ", jump " + std::to_string(j) +
						": point does not match P +/- J (y parity " +
						std::to_string((int)(gy.bits64[0] & 1ULL)) + ")";
					return false;
				}
			}
		}
		return true;
	}

	// Host side sanity for the y-parity modes: (a) Tame and Wild that start at the
	// very same point must find the key, (b) the walk must really move (the
	// direction rule must not freeze it in a 2-cycle).
	bool paritySolveSanity(std::string& why)
	{
		Int x;
		x.SetBase10("1003");
		ECPoint Q = secp::GetPub(x);
		if (Q.infinity)
		{
			why = "GetPub(1003) = infinity";
			return false;
		}
		for (int mode = 2; mode <= 3; mode++)
		{
			// (a) both herds start inside [x, x+1): Tame = x*G, Wild = Q
			{
				SolverConfig cfg;
				cfg.Qx.Set(&Q.x);
				cfg.Qy.Set(&Q.y);
				cfg.hasXHint = true;
				cfg.xHint.Set(&x);
				cfg.rangeMin.SetInt32(1003);
				cfg.rangeMax.SetInt32(1004);
				cfg.K = 6;
				cfg.dpBits = 0;
				cfg.maxIter = 2000;
				cfg.jumpsPerStep = 32;
				cfg.tameCount = 1;
				cfg.wildCount = 1;
				cfg.dirMode = mode;
				cfg.useGpu = false;
				Solver solver(cfg, [](const std::string&, int) {},
					[](const SolverStats&) {}, [](const SolverResult&) {});
				SolverResult r = solver.execute();
				if (r.error)
				{
					why = "same-start mode " + std::to_string(mode) + ": " + r.errorMsg;
					return false;
				}
				if (!r.found || !r.verifyOK || !r.hintMatch)
				{
					why = "same-start mode " + std::to_string(mode) + ": key not found";
					return false;
				}
				rep("  mode " + std::to_string(mode) + ": same point -> key found");
			}

			// (b) the walk must visit several points (no frozen 2-cycle)
			{
				SolverConfig cfg;
				cfg.Qx.Set(&Q.x);
				cfg.Qy.Set(&Q.y);
				cfg.hasXHint = true;
				cfg.xHint.Set(&x);
				cfg.rangeMin.SetInt32(900);
				cfg.rangeMax.SetInt32(1100);
				cfg.K = 6;
				cfg.dpBits = 0;
				cfg.maxIter = 20000;
				cfg.jumpsPerStep = 32;
				cfg.tameCount = 4;
				cfg.wildCount = 4;
				cfg.dirMode = mode;
				cfg.useGpu = false;
				cfg.tableShape = 0;
				cfg.bucketRule = 2;             // hash64(x): well mixed steps
				Solver solver(cfg, [](const std::string&, int) {},
					[](const SolverStats&) {}, [](const SolverResult&) {});
				SolverResult r = solver.execute();
				if (r.error)
				{
					why = "walk mode " + std::to_string(mode) + ": " + r.errorMsg;
					return false;
				}
				if (r.tameEntries < 4)
				{
					why = "walk mode " + std::to_string(mode) + ": only " +
						std::to_string((unsigned long long)r.tameEntries) +
						" distinct points visited (frozen walk?)";
					return false;
				}
				rep("  mode " + std::to_string(mode) + ": walk visited " +
					std::to_string((unsigned long long)r.tameEntries) + " points");
			}
		}
		return true;
	}

	// The wild offsets may be negative (symmetric layout). OffsetToOrder must map
	// v to N - |v|; feeding a 5-limb two's complement value to Mod() gives a
	// garbage scalar, and every collision of that kangaroo then fails (that was
	// the reason dpX grew while the key was still not found).
	bool offsetNormalizeSanity(std::string& why)
	{
		const int64_t vals[] = { 0, 1, 100, 123456789, -1, -100, -123456789 };
		for (int64_t v0 : vals)
		{
			Int v(v0);
			Int got;
			OffsetToOrder(v, got);
			Int want;
			if (v0 < 0)
			{
				want.Set(&secp::N);
				Int a(-v0);
				want.Sub(&a);
			}
			else
				want.SetInt32((int32_t)v0);
			if (!got.IsEqual(&want))
			{
				why = "OffsetToOrder(" + std::to_string((long long)v0) + ") = 0x" +
					got.GetBase16() + ", expected 0x" + want.GetBase16();
				return false;
			}
		}
		rep("  offsets 0, +/-1, +/-100, +/-123456789 normalized: OK");
		return true;
	}
}

// ---------------------------------------------------------------------------
// GPU/CPU throughput benchmark (no solving, only engine speed)
// ---------------------------------------------------------------------------

int RunGpuBench()
{
	secp::Init();
	std::string rep;

	auto append = [&](const std::string& s) { rep += s; rep += "\n"; };

	char buf[256];
	int devs = kgpu_device_count();
	snprintf(buf, sizeof(buf), "CUDA devices: %d", devs);
	append(buf);

	// jump table 2^i*G
	const int K = 18;
	std::vector<uint64_t> jx((size_t)K * 4), jy((size_t)K * 4);
	{
		ECPoint p = secp::G;
		for (int i = 0; i < K; i++)
		{
			secp::Normalize(p.x);
			secp::Normalize(p.y);
			for (int l = 0; l < 4; l++)
			{
				jx[(size_t)i * 4 + l] = p.x.bits64[l];
				jy[(size_t)i * 4 + l] = p.y.bits64[l];
			}
			if (i + 1 < K)
				p = secp::Double(p);
		}
	}

		const int sizes[] = { 64, 256, 512, 1024, 1536, 2048 };
	if (devs > 0)
	{
		append("=== GPU engine (one thread = one kangaroo, J=256) ===");
		// Use k*S with S = 2^40*G as starting points: avoids degenerate jumps
		// (P == +/-J) and keeps the walk deterministic.
		ECPoint stepPt = secp::GetPub(Int((int64_t)4));   // placeholder
		{
			Int s40((int64_t)1);
			s40.ShiftL(40);
			stepPt = secp::GetPub(s40);
		}
		for (int si = 0; si < (int)(sizeof(sizes) / sizeof(sizes[0])); si++)
		{
			int n = sizes[si];
			std::vector<KangState> st((size_t)n);
			ECPoint acc = stepPt;
			for (int i = 0; i < n; i++)
			{
				secp::Normalize(acc.x);
				secp::Normalize(acc.y);
				for (int l = 0; l < 4; l++)
				{
					st[(size_t)i].x[l] = acc.x.bits64[l];
					st[(size_t)i].y[l] = acc.y.bits64[l];
				}
				acc = secp::Add(acc, stepPt);
			}

			std::string err;
			IJumper* j = CreateGpuJumper(0, n, 256, err);
			if (!j)
			{
				append("GPU create failed: " + err);
				break;
			}
			const int J = 256;
			if (!j->upload(st.data(), n, jx.data(), jy.data(), K, err))
			{
				append("GPU upload failed: " + err);
				delete j;
				break;
			}
			// warm-up
			j->step(J, err);
			int rounds = (int)std::max(3, (int)(4000000.0 / ((double)n * (double)J)));
			auto t0 = std::chrono::steady_clock::now();
			for (int r = 0; r < rounds; r++)
			{
				if (!j->step(J, err))
				{
					append("GPU step failed: " + err);
					break;
				}
			}
			double dt = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
			double jumps = (double)n * (double)J * (double)rounds;
			snprintf(buf, sizeof(buf), "n=%-5d rounds=%-5d jumps=%-10.0f time=%6.3f s  speed=%8.2f M jumps/s",
				n, rounds, jumps, dt, jumps / dt / 1e6);
			append(buf);
			delete j;
		}
	}
	else
	{
		append("GPU benchmark skipped (no CUDA device)");
	}

	// GPU-DP reference: how far does the herd scale with the new kernel?
	{
		ECPoint stepPt;
		{
			Int s40((int64_t)1);
			s40.ShiftL(40);
			stepPt = secp::GetPub(s40);
		}
		append("=== GPU engine, DP on GPU, J=256, dp=16: (herd, G) ===");
		struct BenchCase { int n; int g; };
		static const BenchCase cases[] = {
			{ 8192, 4 },
			{ 16384, 4 }, { 16384, 8 },
			{ 32768, 8 },
			{ 65536, 8 },
		};
		for (int ci = 0; ci < (int)(sizeof(cases) / sizeof(cases[0])); ci++)
		{
			int n = cases[ci].n;
			int batch = cases[ci].g;
			std::vector<KangState> st((size_t)n);
			ECPoint acc = stepPt;
			for (int i = 0; i < n; i++)
			{
				secp::Normalize(acc.x);
				secp::Normalize(acc.y);
				for (int l = 0; l < 4; l++)
				{
					st[(size_t)i].x[l] = acc.x.bits64[l];
					st[(size_t)i].y[l] = acc.y.bits64[l];
				}
				acc = secp::Add(acc, stepPt);
			}

			std::string err;
			IJumper* j = CreateGpuJumper(0, n, 1, err);
			if (!j)
			{
				append("GPU create failed: " + err);
				continue;
			}
			j->setBatchMode(batch);
			const int J = 256;
			if (!j->upload(st.data(), n, jx.data(), jy.data(), K, err))
			{
				append("GPU upload failed: " + err);
				delete j;
				continue;
			}
			const DpHit* hits = nullptr;
			int warm = j->stepDp(J, 16, &hits, err);
			if (warm < 0)
			{
				append("GPU-DP failed: " + err);
				delete j;
				continue;
			}
			int rounds = (int)std::max(2, (int)(6000000.0 / ((double)n * (double)J)));
			auto t0 = std::chrono::steady_clock::now();
			int cnt = 0;
			for (int r = 0; r < rounds; r++)
			{
				cnt = j->stepDp(J, 16, &hits, err);
				if (cnt < 0)
				{
					append("GPU-DP step failed: " + err);
					break;
				}
			}
			double dt = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
			double jumps = (double)n * (double)J * (double)rounds;
			snprintf(buf, sizeof(buf), "n=%-6d G=%-2d rounds=%-3d hits=%-4d time=%6.3f s  speed=%8.2f M jumps/s",
				n, batch, rounds, cnt, dt, jumps / dt / 1e6);
			append(buf);
			delete j;
		}
	}

	// CPU reference (small herd, batch inversion)
	{
		ECPoint stepPt;
		{
			Int s40((int64_t)1);
			s40.ShiftL(40);
			stepPt = secp::GetPub(s40);
		}
		std::vector<KangState> st(64);
		ECPoint acc = stepPt;
		for (int i = 0; i < 64; i++)
		{
			secp::Normalize(acc.x);
			secp::Normalize(acc.y);
			for (int l = 0; l < 4; l++)
			{
				st[(size_t)i].x[l] = acc.x.bits64[l];
				st[(size_t)i].y[l] = acc.y.bits64[l];
			}
			acc = secp::Add(acc, stepPt);
		}
		IJumper* j = CreateCpuJumper();
		std::string err;
		const int J = 256;
		if (j->upload(st.data(), 64, jx.data(), jy.data(), K, err))
		{
			j->step(J, err);
			int rounds = 8;
			auto t0 = std::chrono::steady_clock::now();
			bool ok = true;
			for (int r = 0; r < rounds; r++)
			{
				if (!j->step(J, err))
				{
					ok = false;
					break;
				}
			}
			double dt = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
			double jumps = 64.0 * J * rounds;
			if (ok && dt > 0)
			{
				snprintf(buf, sizeof(buf), "CPU n=64 (batch inversion): %8.2f M jumps/s", jumps / dt / 1e6);
				append(buf);
			}
			else
			{
				append("CPU step failed: " + err);
			}
		}
		delete j;
	}

	FILE* f = fopen("gpu_bench.txt", "wb");
	if (f)
	{
		fwrite(rep.data(), 1, rep.size(), f);
		fclose(f);
	}
	return 0;
}

// ---------------------------------------------------------------------------
// K sweep: measure how the optimal mean jump depends on the herd size.
// Solves a known key in [2^29, 2^30) with dp=0 (every point is a DP) for
// different K (jump table size) and herd sizes.
// ---------------------------------------------------------------------------

int RunKSweep()
{
	secp::Init();
	std::string rep;
	auto append = [&](const std::string& s) { rep += s; rep += "\n"; };

	Int x;
	x.SetBase10("1000000003");
	ECPoint Q = secp::GetPub(x);
	char buf[512];

	append("K sweep, range [2^29,2^30), dp=0, DP on CPU, J=8, key=1000000003");
	append("   m     K  avgJump  found/trials  bestIter  bestJumps   avgTime");

	const int herds[] = { 512, 2048, 8192 };
	const int ks[] = { 16, 18, 20, 22, 24, 26, 28, 30, 32, 34, 36 };
	const int TRIALS = 5;

	for (int hi = 0; hi < (int)(sizeof(herds) / sizeof(herds[0])); hi++)
	{
		int m = herds[hi];
		for (int ki = 0; ki < (int)(sizeof(ks) / sizeof(ks[0])); ki++)
		{
			int K = ks[ki];
			int found = 0;
			uint64_t bestIter = 0, bestJumps = 0;
			double sumTime = 0.0;
			std::string errMsg;
			for (int t = 0; t < TRIALS; t++)
			{
				SolverConfig cfg;
				cfg.Qx.Set(&Q.x);
				cfg.Qy.Set(&Q.y);
				cfg.hasXHint = true;
				cfg.xHint.Set(&x);
				cfg.rangeMin.SetInt32(1);
				cfg.rangeMin.ShiftL(29);
				cfg.rangeMax.SetInt32(1);
				cfg.rangeMax.ShiftL(30);
				cfg.K = K;
				cfg.dpBits = 0;
				cfg.maxIter = (uint64_t)std::max(20, 200000 / m);
				cfg.jumpsPerStep = 8;
				cfg.tameCount = m / 2;
				cfg.wildCount = m / 2;
				cfg.tameMode = 0;
				cfg.wildMode = 0;
				cfg.dirMode = 0;
				cfg.dpOnGpu = false;   // dp=0: let the CPU see every point
				cfg.useGpu = true;

				Solver solver(cfg,
					[](const std::string&, int) {},
					[](const SolverStats&) {},
					[](const SolverResult&) {});
				SolverResult r = solver.execute();
				sumTime += r.elapsed;
				if (r.error && errMsg.empty())
					errMsg = r.errorMsg;
				if (r.found)
				{
					found++;
					if (bestIter == 0 || r.iterations < bestIter)
					{
						bestIter = r.iterations;
						bestJumps = r.jumps;
					}
				}
			}

			double avgJump = std::pow(2.0, (double)K) / (double)K;
			snprintf(buf, sizeof(buf), "%6d  %2d  %8.0f  %5d/%d  %8llu  %10llu  %8.3f s",
				m, K, avgJump, found, TRIALS,
				(unsigned long long)bestIter, (unsigned long long)bestJumps,
				sumTime / TRIALS);
			append(buf);
			if (found == 0 && !errMsg.empty())
				append("      error: " + errMsg);
		}
		append("");
	}

	FILE* f = fopen("ksweep.txt", "wb");
	if (f)
	{
		fwrite(rep.data(), 1, rep.size(), f);
		fclose(f);
	}
	return 0;
}
	// One-jump check of the engine jump table: the point must move by 2^exp[b]*G
	// and the track must get exactly 2^exp[b], with b chosen from x by the same
	// rule the engine uses (mode 0 = x mod K, mode 1 = leading zeros).
	bool engTableCheck(int mode, std::string& why)
	{
		secp::Init();
		const int K = 8;
		std::vector<uint32_t> exps((size_t)K, 0);
		for (int i = 0; i < K; i++)
			exps[(size_t)i] = (uint32_t)(3 + i);       // deliberately != bucket index

		std::vector<uint64_t> jx((size_t)K * 4, 0), jy((size_t)K * 4, 0);
		for (int i = 0; i < K; i++)
		{
			Int e;
			e.SetInt32(1);
			e.ShiftL(exps[(size_t)i]);
			ECPoint P = secp::GetPub(e);
			for (int l = 0; l < 4; l++)
			{
				jx[(size_t)i * 4 + l] = P.x.bits64[l];
				jy[(size_t)i * 4 + l] = P.y.bits64[l];
			}
		}

		Int start;
		start.SetBase10("1234567891");
		ECPoint P0 = secp::GetPub(start);
		KangState st;
		for (int l = 0; l < 4; l++)
		{
			st.x[l] = P0.x.bits64[l];
			st.y[l] = P0.y.bits64[l];
		}

		std::string err;
		std::unique_ptr<IJumper> eng(CreateGpuJumper(0, 1, 32, err));
		if (!eng)
		{
			why = "gpu: " + err;
			return false;
		}
		if (!eng->setTable(exps.data(), K, mode))
		{
			why = "setTable failed";
			return false;
		}
		if (!eng->upload(&st, 1, jx.data(), jy.data(), K, err))
		{
			why = "upload: " + err;
			return false;
		}

		// host-side bucket rule (mirrors the engine, including the alternating mode)
		auto bucketOf = [&](const uint64_t* xa, int j) -> uint32_t
		{
			uint32_t lo = (uint32_t)(xa[0] & 0xFFFFFFFFULL);
			if (mode == 1)
			{
				uint64_t v = xa[0];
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
				return (z < (uint32_t)K) ? z : (uint32_t)(K - 1);
			}
			if (mode == 2)
			{
				uint64_t h = xa[0] ^ (xa[0] >> 29) ^ (xa[1] * 0x9E3779B97F4A7C15ULL);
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
				return (uint32_t)((xa[0] >> 32) % (uint64_t)K);
			if (mode == 5)
				return (uint32_t)((xa[0] ^ xa[1] ^ xa[2] ^ xa[3]) % (uint64_t)K);
			if (mode == 6)
			{
				uint64_t c = 0;
				for (int li = 0; li < 4; li++)
					for (uint64_t v = xa[li]; v; v &= v - 1)
						c++;
				return (uint32_t)(c % (uint64_t)K);
			}
			if (mode == 7)
			{
				uint64_t h = xa[0] * 0x9E3779B97F4A7C15ULL;
				h ^= h >> 32;
				return (uint32_t)(h % (uint64_t)K);
			}
			return lo % (uint32_t)K;
		};

		// expected chain of two jumps: point and accumulated track
		uint64_t wantX[2][4], wantT[2][4];
		uint64_t cur[4], acc[4] = { 0, 0, 0, 0 };
		for (int l = 0; l < 4; l++)
			cur[l] = P0.x.bits64[l];
		ECPoint pt = P0;
		for (int step = 0; step < 2; step++)
		{
			uint32_t b2 = bucketOf(cur, step);
			Int e2;
			e2.SetInt32(1);
			e2.ShiftL(exps[(size_t)b2]);
			pt = secp::Add(pt, secp::GetPub(e2));
			for (int l = 0; l < 4; l++)
				wantX[step][l] = pt.x.bits64[l];
			int limb = (int)(exps[(size_t)b2] >> 6);
			uint64_t carry = 1ULL << (exps[(size_t)b2] & 63);
			for (int l = limb; l < 4 && carry; l++)
			{
				uint64_t o = acc[l];
				acc[l] = o + carry;
				carry = (acc[l] < o) ? 1ULL : 0ULL;
			}
			for (int l = 0; l < 4; l++)
			{
				wantT[step][l] = acc[l];
				cur[l] = wantX[step][l];
			}
		}

		// GPU-DP path (what the solver uses): dpBit = 0 -> every jump is a hit with
		// its point and the accumulated track.
		const DpHit* hits = nullptr;
		int cnt = eng->stepDp(2, 0, &hits, err);
		if (cnt < 2 || !hits)
		{
			why = "stepDp: " + err;
			return false;
		}
		for (int step = 0; step < 2; step++)
		{
			for (int l = 0; l < 4; l++)
			{
				if (hits[step].x[l] != wantX[step][l])
				{
					why = "point mismatch";
					return false;
				}
				if (hits[step].track[l] != wantT[step][l])
				{
					why = "track mismatch";
					return false;
				}
			}
		}
		return true;
	}

	// Auto-tuned run at an arbitrary range size: exercises AutoTuneParams end to
	// end and compares the work with the birthday bound 2*sqrt(W).
	bool runScale(const char* name, int bits, int tame, int wild, std::string& why)
	{
		Int mn, mx, off, x;
		mn.SetInt32(1);
		mn.ShiftL((uint32_t)(bits - 1));
		mx.SetInt32(1);
		mx.ShiftL((uint32_t)bits);
		off.SetBase10("1234567");
		x.SetInt32(1);
		x.ShiftL((uint32_t)(bits - 1));
		x.Add(&off);

		ECPoint Q = secp::GetPub(x);
		if (Q.infinity)
		{
			why = "GetPub = infinity";
			return false;
		}

		SolverConfig cfg;
		cfg.Qx.Set(&Q.x);
		cfg.Qy.Set(&Q.y);
		cfg.hasXHint = true;
		cfg.xHint.Set(&x);
		cfg.rangeMin.Set(&mn);
		cfg.rangeMax.Set(&mx);
		AutoTuneParams(bits, tame + wild, cfg.K, cfg.dpBits, cfg.jumpsPerStep, cfg.maxIter);
		cfg.tameCount = tame;
		cfg.wildCount = wild;
		cfg.dpOnGpu = true;
		cfg.useGpu = true;
		cfg.dirMode = 0;

		bool engineGpu = false;
		std::string errLine;
		Solver solver(cfg,
			[&](const std::string& t, int cls)
			{
				if (cls == SLOG_ERR)
					errLine = t;
			},
			[&](const SolverStats& s)
			{
				if (s.gpu)
					engineGpu = true;
			},
			[](const SolverResult&) {});

		SolverResult r = solver.execute();
		double sqrtW = std::pow(2.0, bits / 2.0);

		char buf[896];
		snprintf(buf, sizeof(buf),
			"%-10s bits=%d tame=%d wild=%d K=%d dp=%d J=%d maxIter=%llu -> found=%d key=%s verify=%d iter=%llu jumps=%llu time=%.3fs speed=%.0f/s  (2*sqrtW=%.0f, ratio=%.2f)",
			name, bits, tame, wild, cfg.K, cfg.dpBits, cfg.jumpsPerStep,
			(unsigned long long)cfg.maxIter,
			r.found ? 1 : 0, r.hasKey ? r.key.GetBase10().c_str() : "-", r.verifyOK ? 1 : 0,
			(unsigned long long)r.iterations, (unsigned long long)r.jumps, r.elapsed, r.speed,
			2.0 * sqrtW, (2.0 * sqrtW > 0.0) ? (double)r.jumps / (2.0 * sqrtW) : 0.0);
		rep(buf);

		if (r.error)
		{
			rep("  error: " + r.errorMsg);
			why = r.errorMsg;
			return false;
		}
		if (!engineGpu)
		{
			rep("  FAIL: GPU engine was not used");
			why = "gpu not used";
			return false;
		}
		if (!r.found || !r.verifyOK || !r.hintMatch || !r.inRange)
		{
			rep("  FAIL: found/verify/hint/range check");
			why = "scale check";
			return false;
		}
		rep("  PASS");
		return true;
	}



// ---------------------------------------------------------------------------
// EC arithmetic benchmark: how much the non-GPU part costs (herd start, table
// build, DP verification). Report goes to ec_bench.txt.
// ---------------------------------------------------------------------------

int RunEcBench()
{
	secp::Init();
	std::string rep;
	auto append = [&](const std::string& s) { rep += s; rep += "\n"; };
	char buf[256];

	// Fixed pseudo-random scalars: the run must not depend on the RNG source.
	Int ks[8];
	for (int i = 0; i < 8; i++)
	{
		Int k;
		k.bits64[0] = 0x9E3779B97F4A7C15ULL * (uint64_t)(i + 1);
		k.bits64[1] = 0xD6E8FEB86659FD93ULL ^ (uint64_t)(i * 131);
		k.bits64[2] = 0x94D049BB133111EBULL + (uint64_t)i * 977;
		k.bits64[3] = 0x2545F4914F6CDD1DULL * (uint64_t)(i + 3);
		k.bits64[4] = 0;
		ks[i].Set(&k);
	}

	auto t0 = std::chrono::steady_clock::now();
	auto secs = [&] { return std::chrono::duration<double>(
		std::chrono::steady_clock::now() - t0).count(); };

	// --- GetPub (k*G): used for jump points, DP verification, x*G -----------
	const int nGet = 200;
	ECPoint p;
	t0 = std::chrono::steady_clock::now();
	for (int i = 0; i < nGet; i++)
		p = secp::GetPub(ks[i & 7]);
	double dGet = secs();
	snprintf(buf, sizeof(buf), "GetPub  (k*G) : %4d calls  %8.2f ms total  %9.2f us/op",
		nGet, dGet * 1e3, dGet / nGet * 1e6);
	append(buf);
	if (p.infinity)
		append("  (warning: result is infinity)");

	// --- Add / Double (affine, 1 field inversion each) ----------------------
	ECPoint a = secp::GetPub(ks[0]);
	ECPoint b = secp::GetPub(ks[1]);
	ECPoint c = a;
	const int nAdd = 2000;
	t0 = std::chrono::steady_clock::now();
	for (int i = 0; i < nAdd; i++)
	{
		c = secp::Add(c, b);
		if (c.infinity)                 // keep it non-degenerate
			c = a;
	}
	double dAdd = secs();
	snprintf(buf, sizeof(buf), "Add     (P+Q) : %4d calls  %8.2f ms total  %9.2f us/op",
		nAdd, dAdd * 1e3, dAdd / nAdd * 1e6);
	append(buf);

	const int nDbl = 2000;
	t0 = std::chrono::steady_clock::now();
	for (int i = 0; i < nDbl; i++)
		c = secp::Double(c);
	double dDbl = secs();
	snprintf(buf, sizeof(buf), "Double  (2P)  : %4d calls  %8.2f ms total  %9.2f us/op",
		nDbl, dDbl * 1e3, dDbl / nDbl * 1e6);
	append(buf);
	if (c.infinity)
		append("  (warning: double -> infinity)");

	// --- Herd start pattern: one GetPub + (N-1) increments -----------------
	const int nHerd = 500;
	t0 = std::chrono::steady_clock::now();
	{
		ECPoint acc = secp::GetPub(ks[2]);
		ECPoint stepPt = secp::GetPub(ks[3]);
		uint64_t sink = 0;
		for (int i = 0; i < nHerd; i++)
		{
			sink += acc.x.bits64[0] + acc.y.bits64[0];
			acc = secp::Add(acc, stepPt);
		}
		if (sink == 0xFFFFFFFFFFFFFFFFULL)
			append("  (sink)");
	}
	double dHerd = secs();
	snprintf(buf, sizeof(buf), "herd start    : %4d points  %8.2f ms total  %9.2f us/point",
		nHerd, dHerd * 1e3, dHerd / nHerd * 1e6);
	append(buf);

	// --- Field inversion alone (the affine ops are dominated by it) ---------
	const int nInv = 2000;
	Int v(ks[4]);
	t0 = std::chrono::steady_clock::now();
	for (int i = 0; i < nInv; i++)
	{
		Int w(&v);
		w.ModInv();
		v.bits64[0] ^= w.bits64[0];
		if (v.IsZero())
			v.SetInt32(3);
	}
	double dInv = secs();
	snprintf(buf, sizeof(buf), "ModInv        : %4d calls  %8.2f ms total  %9.2f us/op",
		nInv, dInv * 1e3, dInv / nInv * 1e6);
	append(buf);

	FILE* f = fopen("ec_bench.txt", "wb");
	if (f)
	{
		fwrite(rep.data(), 1, rep.size(), f);
		fclose(f);
	}
	return 0;
}

int RunSelfTest()
{
	rep("Pollard Kangaroo CUDA — selftest");
	secp::Init();

	{
		Int x;
		x.SetBase10("1000000003");
		ECPoint Q = secp::GetPub(x);
		bool ok = secp::OnCurve(Q) && !Q.infinity;
		rep(std::string("EC sanity (GetPub + OnCurve): ") + (ok ? "OK" : "FAIL"));
		if (!ok)
		{
			rep("RESULT: FAIL");
			FILE* f = fopen("selftest_report.txt", "wb");
			if (f) { fwrite(g_report.data(), 1, g_report.size(), f); fclose(f); }
			return 1;
		}
	}

	int failures = 0;
	std::string why;

	// ---- random source: must never repeat itself between runs/seeds --------
	{
		rep("");
		rep("== random source (herd starts / wild offsets) ==");
		rep(std::string("  RDRAND on this CPU: ") +
			(RngRdrandSupported() ? "available" : "NOT available"));

		Rng a, b;
		a.init(RNG_AUTO);
		b.init(RNG_AUTO);
		uint64_t va[16], vb[16];
		a.fill(va, 16);
		b.fill(vb, 16);
		bool differ = false, nonzero = false;
		for (int i = 0; i < 16; i++)
		{
			if (va[i] != vb[i])
				differ = true;
			if (va[i] != 0 || vb[i] != 0)
				nonzero = true;
		}
		rep(std::string("  two fresh seeds give different words: ") +
			(differ ? "OK" : "FAIL") + " (source: " + a.sourceName() + ")");
		if (!differ || !nonzero)
		{
			rep("  FAIL: the random source repeats itself / returns zeros");
			failures++;
			why = "rng repeats";
		}

		for (int m = 0; m <= 3; m++)
		{
			Rng r;
			r.init(m);
			uint64_t v[8];
			r.fill(v, 8);
			bool varied = (v[0] != v[1]) || (v[1] != v[2]) || (v[2] != v[3]);
			char l2[256];
			snprintf(l2, sizeof(l2), "  mode %-16s -> %s%s", RngModeName(m),
				r.sourceName(), varied ? "" : "   FAIL: constant stream");
			rep(l2);
			if (!varied)
			{
				failures++;
				why = "rng constant";
			}
		}
	}

	rep("");
	rep("== engine direction (P +/- J and y parity) ==");
	{
		std::string jw;
		if (jumpSanity(jw))
			rep("  jump chain 5G +/- 2G x8, modes 0..3: OK");
		else
		{
			rep("  FAIL: " + jw);
			failures++;
			why = jw;
		}
	}
	rep("");
	rep("== host direction (tiny P2/P3 solve) ==");
	{
		std::string jw;
		if (paritySolveSanity(jw))
			rep("  1 Tame + 1 Wild, dp=0, K=6, modes 2..3: OK");
		else
		{
			rep("  FAIL: " + jw);
			failures++;
			why = jw;
		}
	}
	{
		std::string jw;
		if (offsetNormalizeSanity(jw))
			rep("  wild offset -> scalar (negative offsets): OK");
		else
		{
			rep("  FAIL: " + jw);
			failures++;
			why = jw;
		}
	}

	rep("");
	rep("== CPU engine (DP on CPU, batch inversion) ==");
	if (!runCase("cpu-R", 4, 4, 0, 8, false, why)) failures++;
	if (!runCase("cpu-L", 3, 3, 1, 6, false, why)) failures++;
	if (!runCase("cpu-dp0", 1, 1, 0, 0, false, why)) failures++;
	if (!runCase("cpu-rand", 4, 4, 0, 8, false, why, 1, 1)) failures++;
	// symmetric Wild with a narrowed step (d = W/1024 instead of W/ceil(Wild/2))
	if (!runCase("cpu-wstep", 32, 32, 0, 6, false, why, 0, 0, false, -1, -1, -1, 0,
		3000000, 0, 1024)) failures++;
	// Tame window: 1/8 of the range starting at 4/8 (herd sits in the middle)
	if (!runCase("tame-win", 32, 32, 0, 6, false, why, 0, 0, false, -1, -1, -1, 0,
		200000, 0, 0, 1, 4)) failures++;
	// window 7/8 at 7/8 would overflow max -> it must slide left and still solve
	if (!runCase("tame-win7", 32, 32, 0, 6, false, why, 0, 0, false, -1, -1, -1, 0,
		200000, 0, 0, 7, 7)) failures++;
	// narrowed window + random tame starts
	if (!runCase("tame-winrnd", 32, 32, 0, 6, false, why, 1, 1, false, -1, -1, -1, 0,
		200000, 0, 0, 2, 3)) failures++;

	int devs = kgpu_device_count();
	rep("");
	rep("CUDA devices: " + std::to_string(devs));
	if (devs > 0)
	{
		char name[256] = { 0 };
		int sms = 0, maj = 0, min = 0;
		kgpu_device_info(0, name, 256, &sms, &maj, &min);
		char buf[512];
		snprintf(buf, sizeof(buf), "GPU #0: %s (%d SM, CC %d.%d)", name, sms, maj, min);
		rep(buf);

		rep("== engine jump table (point + track, bucket rules 0..7) ==");
		for (int m = 0; m <= 7; m++)
		{
			if (!engTableCheck(m, why))
			{
				rep(std::string("  FAIL: rule ") + std::to_string(m) + ": " + why);
				failures++;
			}
			else
			{
				rep(std::string("  PASS: rule ") + std::to_string(m) +
					" — point and track match 2^exp*G over two jumps");
			}
		}

		rep("== GPU engine (jumps on GPU, DP on CPU) ==");
		if (!runCase("gpu-small", 8, 8, 0, 8, true, why)) failures++;
		if (!runCase("gpu-herd", 256, 256, 0, 16, true, why)) failures++;
		if (!runCase("gpu-big", 1024, 1024, 0, 20, true, why)) failures++;
		if (!runCase("gpu-L", 64, 64, 1, 12, true, why)) failures++;
		if (!runCase("gpu-rand", 128, 128, 0, 16, true, why, 1, 1)) failures++;

		rep("== GPU engine (jumps + DP on GPU, only DP hits to CPU) ==");
		if (!runCase("gpudp-sm", 8, 8, 0, 8, true, why, 0, 0, true)) failures++;
		if (!runCase("gpudp-herd", 256, 256, 0, 16, true, why, 0, 0, true)) failures++;
		if (!runCase("gpudp-G2", 64, 64, 0, 8, true, why, 0, 0, true, 2)) failures++;
		if (!runCase("gpudp-G4", 64, 64, 0, 8, true, why, 0, 0, true, 4)) failures++;
		if (!runCase("gpudp-G8", 128, 128, 0, 8, true, why, 0, 0, true, 8)) failures++;
		if (!runCase("gpudp-big", 4096, 4096, 0, 16, true, why, 0, 0, true)) failures++;
		if (!runCase("gpudp-huge", 32768, 32768, 0, 10, true, why, 0, 0, true)) failures++;
		// birthday tuning: K ~= N*sqrt(W)/2 lets every kangaroo walk only ~11 steps
		if (!runCase("gpudp-birth", 4096, 4096, 0, 1, true, why, 0, 0, true, -1, 32)) failures++;
		// jump table: an explicit exponent table (same values as the default) must
		// reach the engine unchanged, so the solve must behave exactly as usual
		if (!runCase("tbl-explicit", 64, 64, 0, 8, true, why, 0, 0, true, -1, 18, 0, 0, 20000)) failures++;
		// shape 5 = uniform scalars (jumps are not powers of two -> 4-limb track)
		if (!runCase("tbl-scalars", 64, 64, 0, 8, true, why, 0, 0, true, -1, 18, 5, 0, 20000)) failures++;
		if (!runCase("gpudp-rand", 128, 128, 0, 16, true, why, 1, 1, true)) failures++;
		// narrowed symmetric Wild step on the GPU-DP path
		if (!runCase("gpudp-wstep", 256, 256, 0, 12, true, why, 0, 0, true, -1, -1, -1, 0,
			3000000, 0, 8192)) failures++;

		rep("== auto-tuned runs (AutoTuneParams, DP on GPU) ==");
	{
		std::string w2;
		if (!runScale("scale-30", 30, 4096, 4096, w2)) { why = w2; failures++; }
		if (!runScale("scale-34", 34, 4096, 4096, w2)) { why = w2; failures++; }
		if (!runScale("scale-40", 40, 4096, 4096, w2)) { why = w2; failures++; }
	}
	}
	else
	{
		rep("GPU tests skipped (no CUDA device)");
	}

	rep("");
	rep(failures == 0 ? "RESULT: PASS" : ("RESULT: FAIL (" + std::to_string(failures) + " tests)"));
	if (failures != 0 && !why.empty())
		rep("last failure: " + why);

	FILE* f = fopen("selftest_report.txt", "wb");
	if (f)
	{
		fwrite(g_report.data(), 1, g_report.size(), f);
		fclose(f);
	}
	return failures == 0 ? 0 : 1;
}
