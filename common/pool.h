// The RAM of the DPI by what runs (2026-10-19, docs/funkce/pamet.md).
//
// Above the static data lies the heap with a fixed size (POOL_HEAP), above it up to the end of RAM the pool: pages
// of 4 KB. A card that is on takes its part at the start (pool_take, pool_take_at), work of a moment borrows whole
// pages and gives them back (pool_lend, pool_return), all the other pages are the cache of the RAM disk
// (ramdisk.c). A card that is off costs nothing; a new card makes the cache smaller, never the heap.
//
// The heap serves only FatFs now (long names 1.1 KB, clearing a new folder at most POOL_FATFS_MAX) and newlib. It
// cannot grow into the pool (_sbrk here), the highest point and every refusal are counted ('mem').
//
// Core 0, except pool_page (core 1 reads the cache through it).

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define POOL_PAGE_SHIFT 12
#define POOL_PAGE (1u << POOL_PAGE_SHIFT)
#define POOL_MAX_PAGES 96               // 384 KB: the tables of the cache are this long
#define POOL_HEAP (32u * 1024u)         // the heap: FatFs needs ~5 KB at the most, the rest is reserve
#define POOL_FATFS_MAX 4096u            // a bigger FatFs buffer is refused, it takes a smaller one (ff.c)
#define POOL_CACHE_MIN 8                // the RAM disk keeps 32 KB: a card that would take more does not start
#define POOL_LEND_MIN 4                 // ... and 16 KB while a job borrows pages

extern uint8_t *pool_mem;               // page 0
extern int pool_pages;

static inline uint8_t *pool_page(int s) {
    return pool_mem + ((uint32_t)s << POOL_PAGE_SHIFT);
}

void pool_init(void);                   // at the start, before anything takes or lends

// For good (a card that is on, at the start), zeroed; small parts share a page. NULL: the cache would fall below
// POOL_CACHE_MIN (the caller turns its card off with a config problem).
void *pool_take(const char *who, uint32_t size);
// The same at an address p with p % align == offset (DPI-1: the RAM-1V at a multiple of 64 KB, the window at C000h).
void *pool_take_at(const char *who, uint32_t align, uint32_t offset, uint32_t size);

// Whole pages for a while (a job, a command), not zeroed. NULL: not now (the cache would fall below POOL_LEND_MIN,
// or a changed block could not go to the SD card first).
void *pool_lend(const char *who, uint32_t size);
void pool_return(void *p);

bool pool_is_cache(int s);              // a page of the RAM disk cache (not taken, not lent)
int pool_cache_pages(void);

// the heap
uint32_t pool_heap_size(void);
uint32_t pool_heap_used(void);          // now
uint32_t pool_heap_peak(void);          // the highest point since the start (newlib never gives it back)
uint32_t pool_heap_refused(void);       // requests the heap could not give: red
bool pool_heap_low(void);               // refused, or the peak above 3/4 of the heap

void pool_print(void);                  // 'mem'
void pool_poll(void);                   // main loop: a refusal of the heap into LOG.TXT
