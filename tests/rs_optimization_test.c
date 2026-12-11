#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "fec.h"

int decode_rs_os(void *handle, unsigned char *data, int *positions, int erasures);
int decode_rs_o3(void *handle, unsigned char *data, int *positions, int erasures);

typedef int (*Decoder)(void *, unsigned char *, int *, int);

static uint32_t random_state = 0x7d091a43;

static uint32_t random_value(void) {
    random_state ^= random_state << 13;
    random_state ^= random_state >> 17;
    random_state ^= random_state << 5;
    return random_state;
}

static void encode(struct rs *codec, unsigned char *data) {
    const int payload = codec->nn - codec->pad - codec->nroots;
    unsigned char *parity = data + payload;
    memset(parity, 0, codec->nroots);
    for (int position = 0; position < payload; position++) {
        const unsigned feedback = codec->index_of[data[position] ^ parity[0]];
        if (feedback != (unsigned)codec->nn) {
            for (int index = 1; index < codec->nroots; index++) {
                parity[index] ^= codec->alpha_to[modnn(codec, feedback + codec->genpoly[codec->nroots - index])];
            }
        }
        memmove(parity, parity + 1, codec->nroots - 1);
        parity[codec->nroots - 1] = feedback == (unsigned)codec->nn ? 0 : codec->alpha_to[modnn(codec, feedback + codec->genpoly[0])];
    }
}

static uint64_t cpu_time(void) {
    struct timespec value;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &value);
    return (uint64_t)value.tv_sec * 1000000000 + value.tv_nsec;
}

static int compare(struct rs *codec, unsigned *checks) {
    const int symbols = codec->nn - codec->pad;
    for (unsigned trial = 0; trial < 400; trial++) {
        unsigned char original[255] = {0};
        for (int position = 0; position < symbols - codec->nroots; position++) {
            original[position] = random_value();
        }
        encode(codec, original);
        unsigned char first[255];
        unsigned char second[255];
        memcpy(first, original, sizeof(first));
        int positions[32] = {0};
        if (decode_rs_os(codec, first, positions, 0) != 0 || memcmp(first, original, sizeof(first))) {
            return 1;
        }
        const int errors = trial % (codec->nroots / 2 + 3);
        const int erasures = errors < 3 ? 0 : trial % 3;
        unsigned char used[255] = {0};
        for (int error = 0; error < errors; error++) {
            unsigned position;
            do {
                position = random_value() % symbols;
            } while (used[position]);
            used[position] = 1;
            first[position] ^= 1 + random_value() % 255;
            if (error < erasures) {
                positions[error] = position + codec->pad;
            }
        }
        memcpy(second, first, sizeof(first));
        int other_positions[32];
        memcpy(other_positions, positions, sizeof(positions));
        const int before = decode_rs_os(codec, first, positions, erasures);
        const int after = decode_rs_o3(codec, second, other_positions, erasures);
        if (before != after || memcmp(first, second, sizeof(first)) ||
            (before > 0 && memcmp(positions, other_positions, before * sizeof(int)))) {
            return 2;
        }
        if (2 * (errors - erasures) + erasures <= codec->nroots &&
            (before != errors || memcmp(first, original, sizeof(first)))) {
            return 3;
        }
        (*checks)++;
    }
    return 0;
}

static int benchmark(struct rs *codec, Decoder decoder, uint64_t *elapsed) {
    unsigned char original[255] = {0};
    const int payload = codec->nn - codec->pad - codec->nroots;
    for (int position = 0; position < payload; position++) {
        original[position] = random_value();
    }
    encode(codec, original);
    unsigned char data[255];
    int positions[32] = {0};
    const uint64_t start = cpu_time();
    for (unsigned iteration = 0; iteration < 10000; iteration++) {
        memcpy(data, original, sizeof(data));
        if (decoder(codec, data, positions, 0) != 0) {
            return 4;
        }
    }
    *elapsed = cpu_time() - start;
    return 0;
}

int main(void) {
    unsigned checks = 0;
    for (unsigned profile = 0; profile < 2; profile++) {
        struct rs *codec = init_rs_char(8, 0x11D, 0, 1, profile ? 16 : 10, profile ? 51 : 135);
        if (!codec) {
            return 5;
        }
        const int result = compare(codec, &checks);
        if (result) {
            fprintf(stderr, "RS compare failed: profile=%u result=%d\n", profile, result);
            return result;
        }
        uint64_t small = 0;
        uint64_t fast = 0;
        if (benchmark(codec, decode_rs_os, &small) || benchmark(codec, decode_rs_o3, &fast)) {
            return 6;
        }
        printf("RS_PROFILE roots=%d symbols=%d checks=%u os_cpu_ns=%llu o3_cpu_ns=%llu\n", codec->nroots, codec->nn - codec->pad, checks, (unsigned long long)small, (unsigned long long)fast);
        free_rs_char(codec);
    }
    printf("RS_OPTIMIZATION_PASS checks=%u\n", checks);
    return 0;
}
