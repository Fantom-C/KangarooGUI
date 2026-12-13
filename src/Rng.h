// Random source for herd starts (random Tame starts, random Wild offsets).
//
// Every Solver draws a fresh seed from the selected source, so two runs never
// repeat the same starts (unlike a fixed-seed PRNG). Sources:
//   RNG_AUTO   - RDRAND when the CPU supports it, otherwise the OS CSPRNG
//                (the default: hardware RNG is used automatically if present)
//   RNG_RDRAND - hardware RDRAND instruction (Ivy Bridge+, AMD Zen+)
//   RNG_OS     - BCryptGenRandom (Windows system CSPRNG)
//   RNG_MT     - Mersenne Twister 64 seeded from the resolved hardware/OS
//                source (fast software expansion, still a fresh seed per run)
#ifndef KANGAROO_RNG_H
#define KANGAROO_RNG_H

#include <cstdint>
#include <random>

enum RngMode
{
	RNG_AUTO = 0,
	RNG_RDRAND = 1,
	RNG_OS = 2,
	RNG_MT = 3
};

// True when the CPU reports RDRAND and a live test read succeeds.
bool RngRdrandSupported();

const char* RngModeName(int mode);      // name of the user choice (dropdown)
const char* RngSourceName(int source);  // name of the source in use

class Rng
{
public:
	Rng() { init(RNG_AUTO); }

	// Picks the source for "mode" and reseeds (auto falls back to the OS when
	// RDRAND is missing, and to a time/address mix if BCryptGenRandom fails).
	void init(int mode);

	uint64_t next();                       // 64 random bits
	void fill(uint64_t* dst, int n);

	int mode() const { return mode_; }     // requested mode
	int source() const { return src_; }    // resolved source
	uint64_t seed() const { return seed_; }
	const char* sourceName() const { return RngSourceName(src_); }

private:
	uint64_t raw();                        // one word from the hardware/OS source

	int mode_ = RNG_AUTO;
	int src_ = RNG_OS;
	uint64_t seed_ = 0;
	std::mt19937_64 mt_;
};

#endif // KANGAROO_RNG_H
