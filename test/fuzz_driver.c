// fuzz_driver.c — a bounded mutational driver for fuzz_compile.c.
//
// The intended runtime is libFuzzer, but neither the Zig 0.16 toolchain nor
// Apple clang on this host ships libclang_rt.fuzzer, so `zig cc
// -fsanitize=fuzzer,address` cannot link here. This driver keeps the same
// target entry point (LLVMFuzzerTestOneInput) and the same sanitizer coverage
// (ASan + UBSan), reads seeds from a corpus directory, and mutates them for a
// wall-clock budget. It is deliberately dependency-free C so the `fuzz` build
// step stays portable. On a host with libFuzzer, compile test/fuzz_compile.c
// alone with -fsanitize=fuzzer,address instead.
//
// Usage: fuzz_compile <corpus-directory> [seconds]
//
// SPDX-License-Identifier: MIT

#include <dirent.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

#define SEED_MAX 64
#define INPUT_MAX_BYTES (1024 * 1024)
#define MUTATION_MAX 8

typedef struct seed {
    uint8_t *bytes;
    size_t length_bytes;
} seed;

static uint32_t random_state = 0x9E3779B9u;

static uint32_t next_random(void)
{
    random_state ^= random_state << 13;
    random_state ^= random_state >> 17;
    random_state ^= random_state << 5;
    return random_state;
}

static bool load_file(const char *path, seed *target)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return false;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return false;
    }
    long size = ftell(file);
    if (size <= 0 || (size_t)size > INPUT_MAX_BYTES) {
        fclose(file);
        return false;
    }
    if (fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return false;
    }
    uint8_t *bytes = malloc((size_t)size);
    if (bytes == NULL) {
        fclose(file);
        return false;
    }
    if (fread(bytes, 1, (size_t)size, file) != (size_t)size) {
        free(bytes);
        fclose(file);
        return false;
    }
    fclose(file);
    target->bytes = bytes;
    target->length_bytes = (size_t)size;
    return true;
}

static uint32_t load_corpus(const char *directory, seed *seeds, uint32_t capacity)
{
    DIR *dir = opendir(directory);
    if (dir == NULL) {
        return 0;
    }
    uint32_t count = 0;
    struct dirent *entry;
    while (count < capacity && (entry = readdir(dir)) != NULL) {
        if (entry->d_name[0] == '.') {
            continue;
        }
        char path[1024];
        int written = snprintf(path, sizeof(path), "%s/%s", directory, entry->d_name);
        if (written <= 0 || (size_t)written >= sizeof(path)) {
            continue;
        }
        if (load_file(path, &seeds[count])) {
            count += 1;
        }
    }
    closedir(dir);
    return count;
}

static const char default_seed[] =
    "<?xml version=\"1.0\" encoding=\"utf-8\"?><usfx><book id=\"GEN\">"
    "<c id=\"1\"/><p style=\"p\"><v id=\"1\" bcv=\"GEN.1.1\"/>"
    "<w s=\"H1\">In</w> the beginning</p></book></usfx>";

static size_t mutate(const seed *source, uint8_t *target, size_t capacity)
{
    size_t length_bytes = source->length_bytes;
    if (length_bytes > capacity) {
        length_bytes = capacity;
    }
    memcpy(target, source->bytes, length_bytes);
    uint32_t mutations = 1 + (next_random() % MUTATION_MAX);
    for (uint32_t index = 0; index < mutations; index += 1) {
        uint32_t choice = next_random() % 4;
        if (choice == 0 && length_bytes > 0) {
            target[next_random() % length_bytes] = (uint8_t)(next_random() % 256);
        } else if (choice == 1 && length_bytes > 1) {
            length_bytes = 1 + (next_random() % length_bytes);
        } else if (choice == 2 && length_bytes + 1 < capacity) {
            size_t at = next_random() % (length_bytes + 1);
            memmove(target + at + 1, target + at, length_bytes - at);
            static const char alphabet[] = "<>&/\"'![];#=- abcdefghijklmnopqrstuvwxyz0123456789";
            target[at] = (uint8_t)alphabet[next_random() % (sizeof(alphabet) - 1)];
            length_bytes += 1;
        } else if (length_bytes > 0) {
            size_t at = next_random() % length_bytes;
            memmove(target + at, target + at + 1, length_bytes - at - 1);
            length_bytes -= 1;
        }
    }
    return length_bytes;
}

int main(int argc, char **argv)
{
    const char *directory = argc > 1 ? argv[1] : "cache/fuzz_corpus";
    uint32_t seconds = argc > 2 ? (uint32_t)strtoul(argv[2], NULL, 10) : 60;
    if (seconds == 0) {
        seconds = 60;
    }
    seed seeds[SEED_MAX];
    memset(seeds, 0, sizeof(seeds));
    uint32_t seed_count = load_corpus(directory, seeds, SEED_MAX);
    seed built_in;
    built_in.bytes = (uint8_t *)default_seed;
    built_in.length_bytes = sizeof(default_seed) - 1;
    if (seed_count == 0) {
        seeds[0] = built_in;
        seed_count = 1;
        printf("fuzz: no corpus in %s; using the built-in seed\n", directory);
    } else {
        printf("fuzz: %u seeds from %s\n", seed_count, directory);
    }
    size_t capacity = INPUT_MAX_BYTES;
    uint8_t *buffer = malloc(capacity);
    if (buffer == NULL) {
        return 2;
    }
    uint64_t executions = 0;
    time_t start = time(NULL);
    while ((uint32_t)(time(NULL) - start) < seconds) {
        const seed *source = &seeds[next_random() % seed_count];
        size_t length_bytes = mutate(source, buffer, capacity);
        (void)LLVMFuzzerTestOneInput(buffer, length_bytes);
        executions += 1;
    }
    printf("fuzz: %llu executions in %u seconds\n",
        (unsigned long long)executions, seconds);
    free(buffer);
    for (uint32_t index = 0; index < seed_count; index += 1) {
        if (seeds[index].bytes != (uint8_t *)default_seed) {
            free(seeds[index].bytes);
        }
    }
    return 0;
}
