/*
 * This file is part of the VanitySearch distribution (https://github.com/JeanLucPons/VanitySearch).
 * Copyright (c) 2019 Jean Luc PONS.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, version 3.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <http://www.gnu.org/licenses/>.
*/

#include "Random.h"
#include <immintrin.h>
#include <stdlib.h>
#include "Timer.h"
#include "SerialPort.hpp"
#include <string>

namespace mt {
#include "PRND\mersenne-twister.h"
}

namespace Xo256ss {
#include "xoroshiro256SS.h"
}

namespace Splitt {
#include "SplittableRandom.h"
}




#define  RK_STATE_LEN 624

/* State of the RNG */
typedef struct rk_state_ {
    unsigned long key[RK_STATE_LEN];
    int pos;
} rk_state;

rk_state localState;

/* Maximum generated random value */
#define RK_MAX 0xFFFFFFFFUL

void rk_seed(unsigned long seed, rk_state *state)
{
    int pos;
    seed &= 0xffffffffUL;

    /* Knuth's PRNG as used in the Mersenne Twister reference implementation */
    for (pos = 0; pos < RK_STATE_LEN; pos++) {
        state->key[pos] = seed;
        seed = (1812433253UL * (seed ^ (seed >> 30)) + pos + 1) & 0xffffffffUL;
    }

    state->pos = RK_STATE_LEN;
}

/* Magic Mersenne Twister constants */
#define N 624
#define M 397
#define MATRIX_A 0x9908b0dfUL
#define UPPER_MASK 0x80000000UL
#define LOWER_MASK 0x7fffffffUL

#ifdef WIN32
// Disable "unary minus operator applied to unsigned type, result still unsigned" warning.
#pragma warning(disable : 4146)
#endif

/* Slightly optimised reference implementation of the Mersenne Twister */
inline unsigned long rk_random(rk_state *state)
{
    unsigned long y;

    if (state->pos == RK_STATE_LEN) {
        int i;

        for (i = 0; i < N - M; i++) {
            y = (state->key[i] & UPPER_MASK) | (state->key[i + 1] & LOWER_MASK);
            state->key[i] = state->key[i + M] ^ (y >> 1) ^ (-(y & 1) & MATRIX_A);
        }
        for (; i < N - 1; i++) {
            y = (state->key[i] & UPPER_MASK) | (state->key[i + 1] & LOWER_MASK);
            state->key[i] = state->key[i + (M - N)] ^ (y >> 1) ^ (-(y & 1) & MATRIX_A);
        }
        y = (state->key[N - 1] & UPPER_MASK) | (state->key[0] & LOWER_MASK);
        state->key[N - 1] = state->key[M - 1] ^ (y >> 1) ^ (-(y & 1) & MATRIX_A);

        state->pos = 0;
    }

    y = state->key[state->pos++];

    /* Tempering */
    y ^= (y >> 11);
    y ^= (y << 7) & 0x9d2c5680UL;
    y ^= (y << 15) & 0xefc60000UL;
    y ^= (y >> 18);

    return y;
}

inline double rk_double(rk_state *state)
{
    /* shifts : 67108864 = 0x4000000, 9007199254740992 = 0x20000000000000 */
    long a = rk_random(state) >> 5, b = rk_random(state) >> 6;
    return (a * 67108864.0 + b) / 9007199254740992.0;
}

// Initialise the random generator with the specified seed
void rseed(unsigned long seed)
{
    mt::seed(seed);
    rk_seed(seed, &localState);
    Xo256ss::sost[0] = Timer::getSeed64();
    Xo256ss::sost[1] = Timer::getSeed64();    
    srand(0);
}


typedef struct ESpGen_ {
    SerialPort* esp32com;
    bool PortConnect = false;
    bool PoolInit = false;
    char* rndpool;
    unsigned int poolSize = 0;
    unsigned int poolIndex = 0;
} ESpGen;

ESpGen generator;



bool RNDconnect() {
    if (!generator.PortConnect)
    {
        const char* portName = "\\\\.\\COM3";
        generator.esp32com = new SerialPort(portName);
        if (generator.esp32com->isConnected())
        {
            printf("Com port connect\n");
            return true;
        }
        else {
            printf("Com port failur\n");
            return false;
        }
    }    
    return true;
}

bool InitPool(int nbThread) {
    clock_t tStart = clock();
    if (!generator.PoolInit)
    {
        if (generator.esp32com->isConnected())
        {
            generator.rndpool = new char[nbThread * 40];
            int offset = 0;            
            for (size_t i = 0; i < ((nbThread * 40) / 2000); i++)
            {
                Sleep(1);
                generator.esp32com->writeSerialPort("2000;", 5);
                Sleep(1);
                int byteRead = generator.esp32com->readSerialPort(generator.rndpool + offset, 2000);                
                offset += 2000;
                //printf("\roffset: %d", offset);
                //std::cout << "byte read: " << byteRead << "\n";
            }
            generator.poolSize = offset;
            //printf("nbThread: %d\n", nbThread);
            printf("Create random pool size: %d byte\n", offset);
            printf("Time create: %.2fs\n", (double)(clock() - tStart) / CLOCKS_PER_SEC);
        }
        
    }    
    return true;
}

bool updatePool(int nbThread) {
    delete[] generator.rndpool;
    generator.poolSize = 0;
    generator.poolIndex = 0;
    generator.rndpool = new char[nbThread * 40];
    int offset = 0;
    for (size_t i = 0; i < ((nbThread * 40) / 2000); i++)
    {
        Sleep(1);
        generator.esp32com->writeSerialPort("2000;", 5);
        Sleep(1);
        int byteRead = generator.esp32com->readSerialPort(generator.rndpool + offset, 2000);
        offset += 2000;
        //printf("\roffset: %d", offset);
        //std::cout << "byte read: " << byteRead << "\n";
    }
    generator.poolSize = offset;
    //printf("nbThread: %d\n", nbThread);
    printf("\nCreate random pool size: %d byte\n", offset);
    return true;
}

unsigned long getRND(int nbThread) {
    if (generator.poolIndex >= (generator.poolSize - 4))
    {
        printf("\nUpdate pool\n");
        clock_t tStart = clock();
        updatePool(nbThread);
        printf("\nTime update: %.2fs\n", (double)(clock() - tStart) / CLOCKS_PER_SEC);
    }
    if (generator.PoolInit)
    {
        unsigned long retv = 0;
        retv = *(unsigned long*)(generator.rndpool + generator.poolIndex);
        generator.poolIndex += 4;
        return retv;
    }
    return 0;
}

unsigned long rndl(int nbThread)
{

    unsigned int ValRandom = 0;    
    //_rdrand32_step(&ValRandom);
    //_rdseed32_step(&ValRandom2); 

    generator.PortConnect = RNDconnect();
    generator.PoolInit = InitPool(nbThread);
    ValRandom = getRND(nbThread);
    return ValRandom;
}

unsigned long rndl()
{
    
    unsigned int ValRandom2 = 0;        
    //_rdrand32_step(&ValRandom);
    _rdseed32_step(&ValRandom2);
    
    return ValRandom2;
}

unsigned long rndl1()
{
    return rk_random(&localState);
}

unsigned long rndl4()
{
    return Xo256ss::Get32next();
}



unsigned long rndl2()
{
    unsigned int ValRandom = 0;
    ValRandom = mt::rand_u32();
    return ValRandom;
}

unsigned long rndl3()
{
    unsigned int ValRandom = 0;

    short ad = rand();
    short aa = rand();
    ValRandom = ad << 16;
    ValRandom = ValRandom | aa;
    
    //ValRandom = ValRandom << 16 | rand();
    //ValRandom = ValRandom | rand();
    //ValRandom = ValRandom << 24 | 0xbbbb;
    //ValRandom = ValRandom << 32 | rand();
    return ValRandom;
}

// Returns a uniform distributed double value in the interval ]0,1[
double rnd()
{
    return rk_double(&localState);
}
