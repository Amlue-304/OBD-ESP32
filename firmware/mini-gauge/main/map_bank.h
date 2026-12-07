#pragma once
#include "map_block_cache.h"
#define MAP_BANK_SLOTS 64
#define MAP_BANK_BYTES (512*1024)
typedef struct {map_grid_key key;uint8_t *data;uint32_t length,crc,stamp;} map_bank_entry;
typedef struct {map_bank_entry *entries;size_t bytes;uint32_t clock;void *(*allocate)(size_t);} map_bank;
void map_bank_init(map_bank *bank,void *(*allocate)(size_t));
void map_bank_clear(map_bank *bank);
bool map_bank_put(map_bank *bank,const map_grid_key *key,const uint8_t *data,size_t length,uint32_t crc);
/* Find a received, CRC/decode-checked block missing from the RGB working set. */
map_bank_entry *map_bank_missing(map_bank *bank,const map_block_cache *cache,int32_t latitude,int32_t longitude,unsigned width,unsigned theme);
void map_bank_remove(map_bank *bank,const map_grid_key *key);
/* Read-only lookups for the heading-up engine (caller holds the phone lock). */
const map_bank_entry *map_bank_get(const map_bank *bank,const map_grid_key *key);
const map_bank_entry *map_bank_newest(const map_bank *bank,unsigned width,unsigned theme);
bool map_bank_covered(const map_bank *bank,int32_t latitude,int32_t longitude,unsigned width,unsigned theme);
