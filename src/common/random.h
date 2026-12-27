#ifndef COMMON_RANDOM_H
#define COMMON_RANDOM_H

#include <stdbool.h>
#include <stdint.h>

typedef struct Random
{
    uint64_t state[4];
    bool seeded;
} Random;

uint64_t random_next(Random* random);
void random_seed(Random* random, uint64_t seed);

#endif
