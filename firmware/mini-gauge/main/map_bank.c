#include "map_bank.h"
#include <stdlib.h>
#include <string.h>
#include <limits.h>
void map_bank_init(map_bank *b,void *(*allocate)(size_t)){*b=(map_bank){.allocate=allocate};}
void map_bank_clear(map_bank *b)
{if(b->entries){for(unsigned i=0;i<MAP_BANK_SLOTS;i++)free(b->entries[i].data);free(b->entries);}b->entries=NULL;b->bytes=0;b->clock=0;}
static int find(const map_bank *b,const map_grid_key *key)
{if(b->entries)for(unsigned i=0;i<MAP_BANK_SLOTS;i++)if(b->entries[i].data&&map_grid_equal(&b->entries[i].key,key))return i;return -1;}
static void remove_at(map_bank *b,unsigned i){b->bytes-=b->entries[i].length;free(b->entries[i].data);b->entries[i]=(map_bank_entry){0};}
const map_bank_entry *map_bank_get(const map_bank *b,const map_grid_key *key){int i=find(b,key);return i<0?NULL:&b->entries[i];}
const map_bank_entry *map_bank_newest(const map_bank *b,unsigned width,unsigned theme)
{
    const map_bank_entry *best=NULL;
    if(b->entries)for(unsigned i=0;i<MAP_BANK_SLOTS;i++){const map_bank_entry *e=&b->entries[i];
        if(e->data&&e->key.width==width&&e->key.theme==theme&&(!best||e->stamp>best->stamp))best=e;}
    return best;
}
void map_bank_remove(map_bank *b,const map_grid_key *key){int i=find(b,key);if(i>=0)remove_at(b,i);}
bool map_bank_covered(const map_bank *b,int32_t lat,int32_t lon,unsigned width,unsigned theme)
{
    if(!b->entries)return false;
    double x,y;if(!map_vector_world(lat,lon,&x,&y))return false;
    for(unsigned i=0;i<MAP_BANK_SLOTS;i++){
        const map_bank_entry *base=&b->entries[i];if(!base->data||base->key.width!=width||base->key.theme!=theme)continue;
        bool duplicate=false;
        for(unsigned j=0;j<i;j++){const map_bank_entry *p=&b->entries[j];if(p->data&&p->key.width==width&&p->key.theme==theme&&p->key.source==base->key.source&&p->key.reference_latitude==base->key.reference_latitude){duplicate=true;break;}}
        if(duplicate)continue;
        uint32_t n=map_grid_count(base->key.reference_latitude,width);if(!n)continue;
        int gx=map_grid_wrap((int64_t)floor(x*n/MAP_VECTOR_WORLD),n),gy=floor(y*n/MAP_VECTOR_WORLD);unsigned have=0;
        for(int dy=-1;dy<=1;dy++)for(int dx=-1;dx<=1;dx++){map_grid_key key=base->key;key.x=map_grid_wrap(gx+dx,n);key.y=gy+dy;if(find(b,&key)>=0)have++;}
        if(have==9)return true;
    }
    return false;
}
bool map_bank_put(map_bank *b,const map_grid_key *key,const uint8_t *data,size_t length,uint32_t crc)
{
    if(!data||!length||length>MAP_BANK_BYTES)return false;
    if(!b->entries){b->entries=b->allocate(MAP_BANK_SLOTS*sizeof(*b->entries));if(!b->entries)return false;memset(b->entries,0,MAP_BANK_SLOTS*sizeof(*b->entries));}
    int slot=find(b,key);
    if(slot>=0&&b->entries[slot].crc==crc&&b->entries[slot].length==length){b->entries[slot].stamp=++b->clock;return true;}
    if(slot>=0)remove_at(b,slot);
    for(;;){
        int empty=-1,old=-1;uint32_t stamp=UINT32_MAX;
        for(unsigned i=0;i<MAP_BANK_SLOTS;i++){
            if(!b->entries[i].data){if(empty<0)empty=i;}
            else if(b->entries[i].stamp<stamp){stamp=b->entries[i].stamp;old=i;}
        }
        if(empty>=0&&b->bytes+length<=MAP_BANK_BYTES){slot=empty;break;}
        if(old<0)return false;
        remove_at(b,old);
    }
    uint8_t *copy=b->allocate(length);if(!copy)return false;memcpy(copy,data,length);
    b->entries[slot]=(map_bank_entry){.key=*key,.data=copy,.length=length,.crc=crc,.stamp=++b->clock};b->bytes+=length;return true;
}
map_bank_entry *map_bank_missing(map_bank *b,const map_block_cache *cache,int32_t lat,int32_t lon,unsigned width,unsigned theme)
{
    if(!b->entries)return NULL;
    double x,y;if(!map_vector_world(lat,lon,&x,&y))return NULL;
    int best=-1;unsigned score=0;uint32_t newest=0;
    for(unsigned i=0;i<MAP_BANK_SLOTS;i++){
        const map_bank_entry *base=&b->entries[i];if(!base->data||base->key.width!=width||base->key.theme!=theme)continue;
        bool duplicate=false;
        for(unsigned j=0;j<i;j++){const map_bank_entry *p=&b->entries[j];if(p->data&&p->key.width==width&&p->key.theme==theme&&p->key.source==base->key.source&&p->key.reference_latitude==base->key.reference_latitude){duplicate=true;break;}}
        if(duplicate)continue;
        uint32_t n=map_grid_count(base->key.reference_latitude,width);if(!n)continue;
        int gx=map_grid_wrap((int64_t)floor(x*n/MAP_VECTOR_WORLD),n),gy=floor(y*n/MAP_VECTOR_WORLD),candidate=-1;unsigned have=0;int nearest=INT_MAX;
        for(int dy=-1;dy<=1;dy++)for(int dx=-1;dx<=1;dx++){
            map_grid_key key=base->key;key.x=map_grid_wrap(gx+dx,n);key.y=gy+dy;
            int at=find(b,&key);if(at<0)continue;have++;
            int distance=abs(dx)+abs(dy);
            if(map_block_find(cache,&key)<0&&distance<nearest){nearest=distance;candidate=at;}
        }
        if(candidate>=0&&(have>score||(have==score&&base->stamp>newest))){best=candidate;score=have;newest=base->stamp;}
    }
    if(best<0)return NULL;
    b->entries[best].stamp=++b->clock;return &b->entries[best];
}
