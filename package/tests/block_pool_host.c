#include "BlockPool.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#define CHECK(x) do {if (!(x)) {printf("FAIL %s line %d\n", #x, __LINE__); exit(1);}} while (0)
#define get block_pool_malloc
#define put block_pool_free
static void *work(void *seed) {
    unsigned s = (unsigned)(uintptr_t)seed; void *live[64] = {0}; size_t len[64] = {0};
    for (int i = 0; i < 300000; ++i) {
        const unsigned k = rand_r(&s) & 63;
        if (live[k]) {
            unsigned char *b = live[k]; CHECK(b[0] == (unsigned char)k && b[len[k] - 1] == (unsigned char)k && b[len[k] / 2] == (unsigned char)k);
            if (!(rand_r(&s) & 3)) {
                const size_t n = 1 + rand_r(&s) % 40000, last = n < len[k] ? n : len[k];
                b[last - 1] = (unsigned char)k; live[k] = block_pool_realloc(live[k], n); len[k] = n;
                CHECK(live[k] && malloc_size(live[k]) >= n);
                unsigned char *q = live[k]; CHECK(q[0] == (unsigned char)k && q[last - 1] == (unsigned char)k); q[n - 1] = q[n / 2] = q[0] = (unsigned char)k;
            } else if (rand_r(&s) & 7) {put(live[k]); live[k] = NULL;} else {free(live[k]); live[k] = NULL;}
        } else {
            len[k] = 1 + rand_r(&s) % ((rand_r(&s) & 3) ? 20000 : 300000);
            live[k] = (rand_r(&s) & 7) ? get(len[k]) : malloc(len[k]);
            CHECK(live[k] && malloc_size(live[k]) >= len[k]);
            unsigned char *b = live[k]; b[0] = b[len[k] - 1] = b[len[k] / 2] = (unsigned char)k;
        }
    }
    for (int k = 0; k < 64; ++k) put(live[k]);
    return NULL;
}
int main(void) {
    CHECK(block_pool_size(0) == 4096 && block_pool_size(kBlockPoolClasses - 1) == kBlockPoolMax);
    for (size_t n = kBlockPoolMin; n <= kBlockPoolMax; ++n) {
        const unsigned c = block_pool_floor(n);
        CHECK(c < kBlockPoolClasses && block_pool_size(c) <= n && (c + 1 == kBlockPoolClasses || block_pool_size(c + 1) > n));
    }
    CHECK(!block_pool_take(kBlockPoolMin - 1, malloc) && !block_pool_take(kBlockPoolMax + 1, malloc) && !block_pool_give(NULL));
    void *a = get(7072); put(a); CHECK(get(7100) == a); put(a);
    CHECK(malloc_size(a) >= 7100);
    // The first rate is the plain allocator's, the second the pool's: 200 blocks of one framebuffer's size asked for, cleared and freed.
    double ns[2];
    for (int way = 0; way < 2; ++way) {
        void *b[200]; struct timespec x, y; clock_gettime(CLOCK_MONOTONIC, &x);
        for (int r = 0; r < 500; ++r) {
            for (int i = 0; i < 200; ++i) {b[i] = way ? get(7072) : malloc(7072); CHECK(b[i]); memset(b[i], 0, 7072); __asm__ volatile("" : : "r"(b[i]) : "memory");}
            for (int i = 0; i < 200; ++i) if (way) put(b[i]); else free(b[i]);
        }
        clock_gettime(CLOCK_MONOTONIC, &y); ns[way] = ((double)(y.tv_sec - x.tv_sec) * 1e9 + (double)(y.tv_nsec - x.tv_nsec)) / 100000;
    }
    printf("one block asked for, cleared and freed: %.0f ns from malloc, %.0f ns from the pool (this Mac)\n", ns[0], ns[1]);
    pthread_t t[8];
    for (int i = 0; i < 8; ++i) pthread_create(&t[i], NULL, work, (void *)(uintptr_t)(i + 1));
    for (int i = 0; i < 8; ++i) pthread_join(t[i], NULL);
    const size_t limit = strcmp(getprogname(), "backboardd") ? kBlockPoolAppBytes : kBlockPoolBytes;
    CHECK(block_pool_limit == limit);
    size_t held = 0;
    for (unsigned c = 0; c < kBlockPoolClasses; ++c) for (uint32_t i = 0; i < block_pool_classes[c].count; ++i) {
        CHECK(malloc_size(block_pool_classes[c].block[i]) >= block_pool_size(c)); held += block_pool_size(c);
        for (uint32_t j = 0; j < i; ++j) CHECK(block_pool_classes[c].block[i] != block_pool_classes[c].block[j]);
    }
    CHECK(held == block_pool_held && held <= limit);
    printf("PASS block pool: every size class, 8 threads x 300000 steps, %zu KiB kept of at most %zu\n", held >> 10, limit >> 10);
    return 0;
}
