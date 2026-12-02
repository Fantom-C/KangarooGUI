// Random source implementation: RDRAND (hardware) / BCryptGenRandom (OS) with
// a Mersenne Twister expansion mode. See Rng.h for the modes.
#include "Rng.h"

#include <windows.h>
#include <bcrypt.h>
#include <intrin.h>
#include <chrono>

#pragma comment(lib, "bcrypt.lib")

namespace
{
	bool osRandom(uint64_t& v)
	{
		return BCryptGenRandom(nullptr, (PUCHAR)&v, (ULONG)sizeof(v),
			BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
	}

	bool rdrand64(uint64_t& v)
	{
#if defined(_M_X64) || defined(_M_AMD64)
		unsigned long long r = 0;
		for (int i = 0; i < 10; i++)          // RDRAND can report "no entropy"
		{
			if (_rdrand64_step(&r))
			{
				v = (uint64_t)r;
				return true;
			}
		}
		(void)v;
		return false;
#else
		(void)v;
		return false;
#endif
	}

	bool cpuHasRdrand()
	{
#if defined(_M_X64) || defined(_M_AMD64)
		int r[4] = { 0, 0, 0, 0 };
		__cpuid(r, 1);
		return (r[2] & (1 << 30)) != 0;       // CPUID.01H:ECX.RDRAND[bit 30]
#else
		return false;
#endif
	}

	uint64_t fallbackWord()
	{
		// Last resort: clock + this address + process id, mixed.
		static uint64_t counter = 0;
		uint64_t t = (uint64_t)std::chrono::high_resolution_clock::now()
			.time_since_epoch().count();
		uint64_t a = (uint64_t)(uintptr_t)&counter;
		uint64_t c = ++counter;
		uint64_t h = t ^ (a * 0x9E3779B97F4A7C15ULL) ^ (c << 17) ^
			((uint64_t)GetCurrentProcessId() << 32);
		h ^= h >> 33;
		h *= 0xff51afd7ed558ccdULL;
		h ^= h >> 33;
		return h;
	}
}

bool RngRdrandSupported()
{
	static int cached = -1;
	if (cached < 0)
	{
		uint64_t a = 0, b = 0;
		bool ok = cpuHasRdrand() && rdrand64(a) && rdrand64(b) && (a != 0 || b != 0);
		cached = ok ? 1 : 0;
	}
	return cached == 1;
}

const char* RngModeName(int mode)
{
	switch (mode)
	{
	case RNG_RDRAND: return "RDRAND";
	case RNG_OS:     return "ОС (BCrypt)";
	case RNG_MT:     return "Mersenne Twister";
	default:         return "авто";
	}
}

const char* RngSourceName(int source)
{
	switch (source)
	{
	case RNG_RDRAND: return "RDRAND (аппаратный)";
	case RNG_OS:     return "BCryptGenRandom (ОС)";
	default:         return "таймер/адрес (аварийный)";
	}
}

uint64_t Rng::raw()
{
	uint64_t v = 0;
	if (src_ == RNG_RDRAND && rdrand64(v))
		return v;
	if (osRandom(v))
		return v;
	return fallbackWord();
}

void Rng::init(int mode)
{
	mode_ = (mode < RNG_AUTO || mode > RNG_MT) ? RNG_AUTO : mode;

	// Resolve the actual source: auto = hardware when available.
	if (mode_ == RNG_RDRAND)
		src_ = RngRdrandSupported() ? RNG_RDRAND : RNG_OS;
	else if (mode_ == RNG_AUTO)
		src_ = RngRdrandSupported() ? RNG_RDRAND : RNG_OS;
	else
		src_ = RNG_OS;

	// Fresh seed for this run: hardware/OS words mixed with the wall clock.
	uint64_t t = (uint64_t)std::chrono::high_resolution_clock::now()
		.time_since_epoch().count();
	uint64_t s = raw() ^ (t * 0x9E3779B97F4A7C15ULL);
	s ^= raw() << 32;
	s ^= (uint64_t)GetCurrentProcessId();
	s ^= s >> 33;
	s *= 0xff51afd7ed558ccdULL;
	s ^= s >> 33;
	seed_ = s ? s : 0x9E3779B97F4A7C15ULL;
	mt_.seed(seed_);
}

uint64_t Rng::next()
{
	if (mode_ == RNG_MT)
		return mt_();
	return raw();                            // true hardware/OS word per draw
}

void Rng::fill(uint64_t* dst, int n)
{
	for (int i = 0; i < n; i++)
		dst[i] = next();
}
