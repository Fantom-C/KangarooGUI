static inline uint64_t rotl(const uint64_t x, int k) {
	return (x << k) | (x >> (64 - k));
}

static uint64_t rndSeed; /* The state can be seeded with any value. */
static uint64_t sost[2];
static bool buff32get = false;
static uint64_t RetSost;

uint64_t next(void) {
	const uint64_t s0 = sost[0];
	uint64_t s1 = sost[1];
	const uint64_t result = rotl(s0 * 5, 7) * 9;

	s1 ^= s0;
	sost[0] = rotl(s0, 24) ^ s1 ^ (s1 << 16); // a, b
	sost[1] = rotl(s1, 37); // c

	return result;
}

uint32_t Get32next(void) {
	uint32_t result = 0;	
	if (!buff32get)
	{
		RetSost = next();
		result = uint32_t(RetSost);
		buff32get = true;
	}else{

		result = uint32_t(RetSost >> 32);
		buff32get = false;
	}
	return result;
}


/* This is the jump function for the generator. It is equivalent
   to 2^64 calls to next(); it can be used to generate 2^64
   non-overlapping subsequences for parallel computations. */

void jump(void) {
	static const uint64_t JUMP[] = { 0xdf900294d8f554a5, 0x170865df4b3201fc };

	uint64_t s0 = 0;
	uint64_t s1 = 0;
	for (int i = 0; i < sizeof JUMP / sizeof * JUMP; i++)
		for (int b = 0; b < 64; b++) {
			if (JUMP[i] & UINT64_C(1) << b) {
				s0 ^= sost[0];
				s1 ^= sost[1];
			}
			next();
		}

	sost[0] = s0;
	sost[1] = s1;
}


/* This is the long-jump function for the generator. It is equivalent to
   2^96 calls to next(); it can be used to generate 2^32 starting points,
   from each of which jump() will generate 2^32 non-overlapping
   subsequences for parallel distributed computations. */

void long_jump(void) {
	static const uint64_t LONG_JUMP[] = { 0xd2a98b26625eee7b, 0xdddf9b1090aa7ac1 };

	uint64_t s0 = 0;
	uint64_t s1 = 0;
	for (int i = 0; i < sizeof LONG_JUMP / sizeof * LONG_JUMP; i++)
		for (int b = 0; b < 64; b++) {
			if (LONG_JUMP[i] & UINT64_C(1) << b) {
				s0 ^= sost[0];
				s1 ^= sost[1];
			}
			next();
		}

	sost[0] = s0;
	sost[1] = s1;
}


/*  Written in 2015 by Sebastiano Vigna (vigna@acm.org)

To the extent possible under law, the author has dedicated all copyright
and related and neighboring rights to this software to the public domain
worldwide. This software is distributed without any warranty.

See <http://creativecommons.org/publicdomain/zero/1.0/>. */

/* This is a fixed-increment version of Java 8's SplittableRandom generator
   See http://dx.doi.org/10.1145/2714064.2660195 and
   http://docs.oracle.com/javase/8/docs/api/java/util/SplittableRandom.html

   It is a very fast generator passing BigCrush, and it can be useful if
   for some reason you absolutely want 64 bits of state. */



uint64_t GetXoro(uint64_t Seed) {
	uint64_t z = (Seed += 0x9e3779b97f4a7c15);
	z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9;
	z = (z ^ (z >> 27)) * 0x94d049bb133111eb;
	return z ^ (z >> 31);
}

void SeedXoro(uint64_t Seed) {
	rndSeed = Seed;
	for (size_t i = 0; i < 2; i++)
	{
		sost[i] = GetXoro(rndSeed);
	}
}