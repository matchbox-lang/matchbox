#include "common/random.h"
#ifdef _WIN32
#define _CRT_RAND_S
#include <stdlib.h>
#else
#include <stdio.h>
#endif
#include <time.h>

static uint64_t fallback_seed(void)
{
    const uint64_t seconds = (uint64_t)time(NULL);
    const uint64_t ticks = (uint64_t)clock();

    return (seconds << 32) ^ ticks;
}

static uint64_t system_seed(void)
{
#ifdef _WIN32
    unsigned int low;
    unsigned int high;

    if (rand_s(&low) || rand_s(&high)) {
        return fallback_seed();
    }

    return ((uint64_t)high << 32) | low;
#else
    FILE* source = fopen("/dev/urandom", "rb");

    if (!source) {
        return fallback_seed();
    }

    uint64_t seed;
    const size_t count = fread(&seed, sizeof(seed), 1, source);

    fclose(source);

    if (count != 1) {
        return fallback_seed();
    }

    return seed;
#endif
}

static uint64_t rotate_left(uint64_t value, unsigned int shift)
{
    return (value << shift) | (value >> (64 - shift));
}

// xoshiro256** by David Blackman and Sebastiano Vigna
uint64_t next_random(Random* random)
{
    if (!random->seeded) {
        const uint64_t seed = system_seed();

        seed_random(random, seed);
    }

    uint64_t* state = random->state;
    const uint64_t result = rotate_left(state[1] * 5, 7) * 9;
    const uint64_t shifted = state[1] << 17;

    state[2] ^= state[0];
    state[3] ^= state[1];
    state[1] ^= state[2];
    state[0] ^= state[3];
    state[2] ^= shifted;
    state[3] = rotate_left(state[3], 45);

    return result;
}

// Expand the seed with SplitMix64 by Sebastiano Vigna
void seed_random(Random* random, uint64_t seed)
{
    for (size_t i = 0; i < 4; i++) {
        seed += 0x9e3779b97f4a7c15ULL;
        uint64_t value = seed;

        value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
        value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
        random->state[i] = value ^ (value >> 31);
    }

    random->seeded = true;
}
