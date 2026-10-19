// The RAM of the DPI, see pool.h.

#include <malloc.h>
#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"
#include "hardware/regs/addressmap.h"
#include "config.h"
#include "ramdisk.h"
#include "shell.h"
#include "stackmon.h"
#include "pool.h"

extern char end[], __HeapLimit[];       // the end of the static data, the end of RAM (the linker)

enum { CACHE, TAKEN, LENT };
uint8_t *pool_mem;
int pool_pages;
static uint8_t kind[POOL_MAX_PAGES];
static uint8_t run[POOL_MAX_PAGES];     // LENT: pages of the run, at its first page
static const char *lent_to[POOL_MAX_PAGES];

static uint8_t *bump;                   // pool_take: the free rest of its last pages
static uint32_t bump_left;

#define TAKES 16
static struct { const char *who; uint32_t size; } takes[TAKES];
static int n_takes;
static uint32_t lends, lend_refused, lent_now, lent_max;       // pages
static const char *refused_who;

// ---- the heap ----

// its end: the same before pool_init (malloc may come first)
static char *heap_limit(void) {
    return (char *)(((uintptr_t)end + POOL_HEAP + POOL_PAGE - 1u) & ~(uintptr_t)(POOL_PAGE - 1u));
}

static char *heap_end, *heap_top;
static volatile uint32_t refused, refused_size, fatfs_big;
static bool logged;

// newlib asks here for more heap (instead of the weak _sbrk of the SDK, which grows up to the end of RAM): never
// into the pool
void *_sbrk(int incr) {
    if (!heap_end) heap_end = heap_top = end;
    char *prev = heap_end, *next = heap_end + incr;
    if (next > heap_limit() || next < end) {
        refused++;
        refused_size = (uint32_t)incr;
        return (void *)-1;
    }
    heap_end = next;
    if (next > heap_top) heap_top = next;
    return prev;
}

// FatFs (-Wl,--wrap=ff_memalloc, firmware/CMakeLists.txt): ff.c asks 32 KB to clear a new folder and halves the
// size until it gets one; it would take nearly all of the heap for a moment
void *__real_ff_memalloc(unsigned int msize);
void *__wrap_ff_memalloc(unsigned int msize) {
    if (msize > POOL_FATFS_MAX) {
        fatfs_big++;
        return NULL;
    }
    return __real_ff_memalloc(msize);
}

uint32_t pool_heap_size(void) {
    return (uint32_t)(heap_limit() - end);
}

uint32_t pool_heap_used(void) {
    return (uint32_t)mallinfo().uordblks;
}

uint32_t pool_heap_peak(void) {
    return heap_top ? (uint32_t)(heap_top - end) : 0;
}

uint32_t pool_heap_refused(void) {
    return refused;
}

bool pool_heap_low(void) {
    return refused || pool_heap_peak() > pool_heap_size() / 4u * 3u;
}

void pool_poll(void) {
    if (refused && !logged) {
        logged = true;
        config_log("RAM: the heap could not give %lu B (at most %lu of %lu B used): 'mem'",
                   (unsigned long)refused_size, (unsigned long)pool_heap_peak(), (unsigned long)pool_heap_size());
    }
}

// ---- the pages ----

void pool_init(void) {
    uintptr_t lo = (uintptr_t)heap_limit(), hi = (uintptr_t)__HeapLimit;
    pool_mem = (uint8_t *)lo;
    pool_pages = hi > lo ? (int)((hi - lo) >> POOL_PAGE_SHIFT) : 0;
    if (pool_pages > POOL_MAX_PAGES) pool_pages = POOL_MAX_PAGES;
}

bool pool_is_cache(int s) {
    return kind[s] == CACHE;
}

int pool_cache_pages(void) {
    int n = 0;
    for (int s = 0; s < pool_pages; s++) n += kind[s] == CACHE;
    return n;
}

static bool all_cache(int s, int n) {
    if (s < 0 || s + n > pool_pages) return false;
    for (int i = s; i < s + n; i++) {
        if (kind[i] != CACHE) return false;
    }
    return true;
}

// n pages of the cache in a row, -1 = none: lent from the top, taken from the bottom (pool_take then goes on into the
// next page, parts of a few KB share pages)
static int find_run(int n, bool top) {
    for (int k = 0; k <= pool_pages - n; k++) {
        int s = top ? pool_pages - n - k : k;
        if (all_cache(s, n)) return s;
    }
    return -1;
}

// pages out of the cache, their changed blocks to the SD card first (ramdisk.c); false: one could not go
static bool evict(int s, int n) {
    for (int i = s; i < s + n; i++) {
        if (!ramdisk_page_taken(i)) return false;
    }
    return true;
}

static void note_take(const char *who, uint32_t size) {
    for (int i = 0; i < n_takes; i++) {
        if (!strcmp(takes[i].who, who)) {
            takes[i].size += size;
            return;
        }
    }
    if (n_takes < TAKES) {
        takes[n_takes].who = who;
        takes[n_takes].size = size;
        n_takes++;
    }
}

void *pool_take(const char *who, uint32_t size) {
    size = (size + 7u) & ~7u;
    uint8_t *p = NULL;
    if (size <= bump_left) {            // in the rest of the last pages
        p = bump;
    } else {
        int more = bump ? (int)((size - bump_left + POOL_PAGE - 1u) >> POOL_PAGE_SHIFT) : 0;
        int next = bump ? (int)((bump + bump_left - pool_mem) >> POOL_PAGE_SHIFT) : -1;
        int n = (int)((size + POOL_PAGE - 1u) >> POOL_PAGE_SHIFT);
        if (bump && all_cache(next, more) && pool_cache_pages() - more >= POOL_CACHE_MIN && evict(next, more)) {
            for (int i = next; i < next + more; i++) kind[i] = TAKEN;     // on from the rest into the next pages
            p = bump;
            bump_left += (uint32_t)more * POOL_PAGE;
        } else {
            int s = pool_cache_pages() - n >= POOL_CACHE_MIN ? find_run(n, false) : -1;
            if (s < 0 || !evict(s, n)) {
                refused_who = who;
                return NULL;
            }
            for (int i = s; i < s + n; i++) kind[i] = TAKEN;
            p = pool_page(s);
            bump_left = (uint32_t)n * POOL_PAGE;
        }
    }
    bump = p + size;
    bump_left -= size;
    memset(p, 0, size);
    note_take(who, size);
    return p;
}

void *pool_take_at(const char *who, uint32_t align, uint32_t offset, uint32_t size) {
    uintptr_t lo = (uintptr_t)pool_mem, hi = lo + ((uintptr_t)pool_pages << POOL_PAGE_SHIFT);
    int n = (int)((size + POOL_PAGE - 1u) >> POOL_PAGE_SHIFT);
    if (pool_cache_pages() - n >= POOL_CACHE_MIN) {
        for (uintptr_t p = (lo - offset + align - 1u) / align * align + offset; p + size <= hi; p += align) {
            int s = (int)((p - lo) >> POOL_PAGE_SHIFT), e = (int)((p + size - 1u - lo) >> POOL_PAGE_SHIFT);
            int i = s;
            while (i <= e && kind[i] == CACHE) i++;
            if (i <= e) continue;           // a page there is taken already
            if (!evict(s, e - s + 1)) break;
            for (i = s; i <= e; i++) kind[i] = TAKEN;
            memset((void *)p, 0, size);
            note_take(who, size);
            return (void *)p;
        }
    }
    refused_who = who;
    return NULL;
}

void *pool_lend(const char *who, uint32_t size) {
    int n = (int)((size + POOL_PAGE - 1u) >> POOL_PAGE_SHIFT);
    int s = pool_cache_pages() - n >= POOL_LEND_MIN ? find_run(n, true) : -1;
    if (s < 0 || !evict(s, n)) {
        lend_refused++;
        refused_who = who;
        return NULL;
    }
    for (int i = s; i < s + n; i++) kind[i] = LENT;
    run[s] = (uint8_t)n;
    lent_to[s] = who;
    lends++;
    lent_now += (uint32_t)n;
    if (lent_now > lent_max) lent_max = lent_now;
    return pool_page(s);
}

void pool_return(void *p) {
    if (!p) return;
    int s = (int)(((uint8_t *)p - pool_mem) >> POOL_PAGE_SHIFT);
    if (s < 0 || s >= pool_pages || kind[s] != LENT || !run[s]) return;
    int n = run[s];
    for (int i = s; i < s + n; i++) kind[i] = CACHE;   // empty pages of the cache again
    run[s] = 0;
    lent_to[s] = NULL;
    lent_now -= (uint32_t)n;
}

// ---- 'mem' ----

void pool_print(void) {
    uint32_t heap = pool_heap_size(), peak = pool_heap_peak(), cache = (uint32_t)pool_cache_pages();
    sh_head("RAM", "%lu KB: static data %lu KB, heap %lu KB, pool %d pages of 4 KB",
            (unsigned long)(((uintptr_t)__HeapLimit - SRAM_BASE) / 1024u), (unsigned long)(((uintptr_t)end - SRAM_BASE) / 1024u),
            (unsigned long)(heap / 1024u), pool_pages);
    bool low = pool_heap_low();
    sh_line("heap", "%s%lu B used now, at most %lu B of %lu B%s", low ? sh_red() : "", (unsigned long)pool_heap_used(),
            (unsigned long)peak, (unsigned long)heap, low ? sh_off() : "");
    if (refused) {
        sh_line("refused", "%s%lu times, the last %lu B%s", sh_red(), (unsigned long)refused, (unsigned long)refused_size,
                sh_off());
    }
    sh_line("cache", "%lu pages (%lu KB) for the RAM disk, at least %d", (unsigned long)cache,
            (unsigned long)(cache * POOL_PAGE / 1024u), POOL_CACHE_MIN);
    for (int i = 0; i < n_takes; i++) {
        sh_line(i ? "" : "taken", "%s: %lu B", takes[i].who, (unsigned long)takes[i].size);
    }
    if (!n_takes) sh_line("taken", "nothing (no card needs RAM of its own)");
    bool any = false;
    for (int s = 0; s < pool_pages; s++) {
        if (kind[s] == LENT && run[s]) {
            sh_line(any ? "" : "lent now", "%s: %d pages", lent_to[s], run[s]);
            any = true;
        }
    }
    if (sh_detail()) {
        sh_line("lent", "%lu times, at most %lu pages at once, %lu refused%s%s", (unsigned long)lends,
                (unsigned long)lent_max, (unsigned long)lend_refused, refused_who ? "; the last refused: " : "",
                refused_who ? refused_who : "");
        sh_line("FatFs", "%lu times asked for more than %u B (a new folder): it took a smaller buffer",
                (unsigned long)fatfs_big, POOL_FATFS_MAX);
        sh_line("pool", "%08lX-%08lX", (unsigned long)(uintptr_t)pool_mem,
                (unsigned long)((uintptr_t)pool_mem + ((uintptr_t)pool_pages << POOL_PAGE_SHIFT) - 1u));
    }
    sh_line("stacks", "at most: core 0 %lu of %u B, core 1 %lu of %u B", (unsigned long)stackmon_core0(),
            STACKMON_CORE0_SIZE, (unsigned long)stackmon_core1(), STACKMON_CORE1_SIZE);
}
