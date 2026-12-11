#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

#include "fec.h"

void *reference_init_rs_char(int bits, int polynomial, int first, int primitive, int roots, int pad);
int reference_decode_rs_char(void *codec, unsigned char *data, int *positions, int erasures);
void reference_free_rs_char(void *codec);

typedef int (*Decoder)(void *, unsigned char *, int *, int);

static unsigned malloc_failure, malloc_calls;
static int calloc_failure;
static uint32_t random_state = 0x19a4d873;
static unsigned checks, profiles, table_entries;
static uint64_t checksum = UINT64_C(14695981039346656037);

void *__real_malloc(size_t size);
void *__real_calloc(size_t count, size_t size);

void *__wrap_malloc(size_t size) {
    if (malloc_failure && ++malloc_calls == malloc_failure) {
        return NULL;
    }
    return __real_malloc(size);
}

void *__wrap_calloc(size_t count, size_t size) {
    return calloc_failure ? NULL : __real_calloc(count, size);
}

static uint32_t random_value(void) {
    random_state ^= random_state << 13;
    random_state ^= random_state >> 17;
    random_state ^= random_state << 5;
    return random_state;
}

static void hash_bytes(const void *data, size_t size) {
    const unsigned char *bytes = data;
    for (size_t index = 0; index < size; index++) {
        checksum = (checksum ^ bytes[index]) * UINT64_C(1099511628211);
    }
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

static void check_profile(int bits, int polynomial, int first, int primitive, int roots, int pad, unsigned trials) {
    struct rs *fast = init_rs_char(bits, polynomial, first, primitive, roots, pad);
    void *reference = reference_init_rs_char(bits, polynomial, first, primitive, roots, pad);
    malloc_failure = 4;
    malloc_calls = 0;
    struct rs *fallback = init_rs_char(bits, polynomial, first, primitive, roots, pad);
    assert(malloc_calls == 4);
    malloc_failure = 0;
    assert(fast && fast->syndrome_lookup && reference && fallback && !fallback->syndrome_lookup);
    for (int root = 0; root < roots; root++) {
        for (int value = 0; value <= fast->nn; value++) {
            const unsigned expected = value ? fast->alpha_to[modnn(fast, fast->index_of[value] + (first + root) * primitive)] : 0;
            assert(fast->syndrome_lookup[root * (fast->nn + 1) + value] == expected);
            table_entries++;
        }
    }
    profiles++;
    const int symbols = fast->nn - pad;
    for (unsigned trial = 0; trial < trials; trial++) {
        unsigned char original[287];
        memset(original, 0xa7, sizeof(original));
        for (int position = 0; position < symbols - roots; position++) {
            original[16 + position] = trial % 8 == 0 ? 0 : trial % 8 == 1 ? fast->nn
                                                                          : random_value() & fast->nn;
        }
        encode(fast, original + 16);
        unsigned char clean[287];
        memcpy(clean, original, sizeof(clean));
        assert(reference_decode_rs_char(reference, clean + 16, NULL, 0) == 0);
        assert(memcmp(clean, original, sizeof(clean)) == 0);
        unsigned char inputs[3][287];
        int locations[3][255];
        for (int index = 0; index < 255; index++) {
            locations[0][index] = 0x10000 + index;
        }
        unsigned errors = trial % (roots / 2 + 3);
        if (errors > (unsigned)symbols) {
            errors = symbols;
        }
        const unsigned erasures = errors && trial % 3 ? (trial % (errors + 1) < (unsigned)roots ? trial % (errors + 1) : roots) : 0;
        unsigned positions[255];
        for (int index = 0; index < symbols; index++) {
            positions[index] = index;
        }
        memcpy(inputs[0], original, sizeof(original));
        for (unsigned error = 0; error < errors; error++) {
            const unsigned chosen = error + random_value() % (symbols - error);
            const unsigned position = positions[chosen];
            positions[chosen] = positions[error];
            positions[error] = position;
            inputs[0][16 + position] ^= 1 + random_value() % fast->nn;
            if (error < erasures) {
                locations[0][error] = position + pad;
            }
        }
        for (unsigned variant = 1; variant < 3; variant++) {
            memcpy(inputs[variant], inputs[0], sizeof(inputs[0]));
            memcpy(locations[variant], locations[0], sizeof(locations[0]));
        }
        const int no_locations = erasures == 0 && trial % 2;
        const int expected = reference_decode_rs_char(reference, inputs[0] + 16, no_locations ? NULL : locations[0], erasures);
        const int result = decode_rs_char(fast, inputs[1] + 16, no_locations ? NULL : locations[1], erasures);
        const int generic = decode_rs_char(fallback, inputs[2] + 16, no_locations ? NULL : locations[2], erasures);
        assert(expected == result && expected == generic);
        assert(memcmp(inputs[0], inputs[1], sizeof(inputs[0])) == 0);
        assert(memcmp(inputs[0], inputs[2], sizeof(inputs[0])) == 0);
        assert(memcmp(locations[0], locations[1], sizeof(locations[0])) == 0);
        assert(memcmp(locations[0], locations[2], sizeof(locations[0])) == 0);
        assert(memcmp(inputs[0], original, 16) == 0);
        assert(memcmp(inputs[0] + 16 + symbols, original + 16 + symbols, sizeof(original) - 16 - symbols) == 0);
        if (2 * errors - erasures <= (unsigned)roots) {
            assert(expected == (int)errors);
            assert(memcmp(inputs[0], original, sizeof(original)) == 0);
        }
        hash_bytes(inputs[0], sizeof(inputs[0]));
        /* Encode signed counts as fixed-width bytes for host/SH4 checksums. */
        unsigned char count_bytes[4];
        for (unsigned byte = 0; byte < 4; byte++) {
            count_bytes[byte] = (uint32_t)expected >> (8 * byte);
        }
        hash_bytes(count_bytes, sizeof(count_bytes));
        checks++;
    }
    free_rs_char(fast);
    free_rs_char(fallback);
    reference_free_rs_char(reference);
}

static int primitive_polynomial(int bits, int polynomial) {
    unsigned char seen[256] = {0};
    const unsigned limit = (1u << bits) - 1;
    unsigned value = 1;
    for (unsigned index = 0; index < limit; index++) {
        if (!value || seen[value]) {
            return 0;
        }
        seen[value] = 1;
        value <<= 1;
        if (value & (1u << bits)) {
            value ^= polynomial;
        }
    }
    return value == 1;
}

static void quality(int only_bits, int only_polynomial) {
    random_state = 0x19a4d873;
    if (!only_bits) {
        check_profile(8, 0x11d, 0, 1, 10, 135, 384);
        check_profile(8, 0x11d, 0, 1, 16, 51, 384);
    }
    for (int bits = 2; bits <= 8; bits++) {
        if (only_bits && bits != only_bits) {
            continue;
        }
        const int limit = (1 << bits) - 1;
        for (int polynomial = (1 << bits) + 1; polynomial < (1 << (bits + 1)); polynomial += 2) {
            if ((only_polynomial && polynomial != only_polynomial) || !primitive_polynomial(bits, polynomial)) {
                continue;
            }
            for (int config = 0; config < 6; config++) {
                const int roots = config == 0 ? 1 : config == 1 ? 2
                    : config == 2                               ? (limit > 10 ? 10 : 2)
                    : config == 3                               ? (limit > 16 ? 16 : 2)
                                                                : limit - 1;
                const int pad = config % 3 == 0 ? 0 : config % 3 == 1 ? limit - roots - 1
                                                                      : (limit - roots - 1) / 2;
                const int first = config % 3 == 0 ? 0 : config % 3 == 1 ? limit
                                                                        : limit / 2;
                const int primitive = config % 3 == 0 ? 1 : config % 3 == 1 ? 2
                                                                            : limit - 1;
                check_profile(bits, polynomial, first, primitive, roots, pad, 48);
            }
        }
    }
    /* Preserve initialization behavior, including failed required allocations. */
    for (unsigned failure = 1; failure <= 3; failure++) {
        malloc_failure = failure;
        malloc_calls = 0;
        assert(init_rs_char(8, 0x11d, 0, 1, 10, 135) == NULL);
        malloc_calls = 0;
        assert(reference_init_rs_char(8, 0x11d, 0, 1, 10, 135) == NULL);
    }
    malloc_failure = 0;
    calloc_failure = 1;
    assert(init_rs_char(8, 0x11d, 0, 1, 10, 135) == NULL);
    assert(reference_init_rs_char(8, 0x11d, 0, 1, 10, 135) == NULL);
    calloc_failure = 0;
    const int invalid[][6] = {{-1, 0x11d, 0, 1, 10, 135}, {9, 0x11d, 0, 1, 10, 135}, {8, 0x11d, -1, 1, 10, 135}, {8, 0x11d, 256, 1, 10, 135}, {8, 0x11d, 0, 0, 10, 135}, {8, 0x11d, 0, 256, 10, 135}, {8, 0x11d, 0, 1, -1, 135}, {8, 0x11d, 0, 1, 256, 135}, {8, 0x11d, 0, 1, 10, -1}, {8, 0x11d, 0, 1, 10, 245}};
    for (unsigned index = 0; index < sizeof(invalid) / sizeof(invalid[0]); index++) {
        const int *args = invalid[index];
        assert(init_rs_char(args[0], args[1], args[2], args[3], args[4], args[5]) == NULL);
        assert(reference_init_rs_char(args[0], args[1], args[2], args[3], args[4], args[5]) == NULL);
    }
    struct rs *zero = init_rs_char(8, 0x11d, 0, 1, 0, 0);
    void *old_zero = reference_init_rs_char(8, 0x11d, 0, 1, 0, 0);
    assert(zero && old_zero && !zero->syndrome_lookup);
    free_rs_char(zero);
    reference_free_rs_char(old_zero);
    printf("RS_SYNDROME_EXACT profiles=%u cases=%u table_entries=%u checksum=%016llx\n", profiles, checks, table_entries, (unsigned long long)checksum);
}

static uint64_t clock_ns(void) {
    struct timespec value;
    assert(clock_gettime(CLOCK_MONOTONIC, &value) == 0);
    return (uint64_t)value.tv_sec * 1000000000 + value.tv_nsec;
}

static void benchmark(int candidate, unsigned iterations, const char *path) {
    FILE *trace = fopen(path, "wx");
    assert(trace);
    const int old_policy = sched_getscheduler(0);
    struct sched_param old_parameter, test_parameter = {.sched_priority = 18};
    assert(old_policy >= 0 && sched_getparam(0, &old_parameter) == 0);
    random_state = 0x19a4d873;
    for (unsigned profile = 0; profile < 4; profile++) {
        const int roots = profile < 2 ? 10 : 16;
        const int pad = profile < 2 ? 135 : 51;
        struct rs *fast = init_rs_char(8, 0x11d, 0, 1, roots, pad);
        void *reference = reference_init_rs_char(8, 0x11d, 0, 1, roots, pad);
        assert(fast && reference);
        unsigned char corpus[16][255] = {{0}};
        for (unsigned block = 0; block < 16; block++) {
            for (int position = 0; position < 255 - pad - roots; position++) {
                corpus[block][position] = random_value();
            }
            encode(fast, corpus[block]);
            if (profile % 2) {
                corpus[block][(block * 7) % (255 - pad)] ^= 1 + random_value() % 255;
            }
        }
        Decoder decoder = candidate ? decode_rs_char : reference_decode_rs_char;
        void *codec = candidate ? (void *)fast : reference;
        for (unsigned iteration = 0; iteration < iterations; iteration++) {
            struct rusage before, after;
            assert(sched_setscheduler(0, SCHED_RR, &test_parameter) == 0);
            assert(getrusage(RUSAGE_SELF, &before) == 0);
            const uint64_t start = clock_ns();
            for (unsigned block = 0; block < 16; block++) {
                unsigned char data[255];
                memcpy(data, corpus[block], sizeof(data));
                assert(decoder(codec, data, NULL, 0) == (int)(profile % 2));
                hash_bytes(data, 255 - pad);
            }
            const uint64_t elapsed = clock_ns() - start;
            assert(getrusage(RUSAGE_SELF, &after) == 0);
            assert(sched_setscheduler(0, old_policy, &old_parameter) == 0);
            assert(elapsed < 25000000);
            fprintf(trace, "%u %u %llu %ld\n", profile, iteration, (unsigned long long)elapsed, after.ru_nivcsw - before.ru_nivcsw);
            usleep(1000);
        }
        free_rs_char(fast);
        reference_free_rs_char(reference);
    }
    assert(fclose(trace) == 0);
    printf("RS_SYNDROME_BENCH blocks=%u checksum=%016llx\n", 4 * iterations * 16, (unsigned long long)checksum);
}

int main(int argc, char **argv) {
    if (argc == 5 && strcmp(argv[1], "--bench") == 0) {
        assert(strcmp(argv[2], "candidate") == 0 || strcmp(argv[2], "reference") == 0);
        benchmark(strcmp(argv[2], "candidate") == 0, strtoul(argv[3], NULL, 10), argv[4]);
    } else {
        assert(argc == 1 || argc == 3 || argc == 4);
        assert(argc == 1 || strcmp(argv[1], "--quality") == 0);
        quality(argc > 2 ? atoi(argv[2]) : 0, argc > 3 ? strtoul(argv[3], NULL, 0) : 0);
    }
    return 0;
}
