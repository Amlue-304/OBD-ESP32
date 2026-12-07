#include "map_navigation.h"
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
static StaticSemaphore_t mutex_storage;
static SemaphoreHandle_t mutex;
static void lock(void){xSemaphoreTake(mutex,portMAX_DELAY);}
static void unlock(void){xSemaphoreGive(mutex);}
#else
static bool mutex;
static void lock(void){}
static void unlock(void){}
#endif
static map_nav_point *front,*pending;
static map_navigation_info info;
static uint16_t pending_id,pending_count,pending_used;
static uint32_t pending_checksum,pending_m,pending_seconds,hash;
static bool have_guide,pending_surface_only;
static uint16_t u16(const uint8_t *p){return p[0]|(uint16_t)p[1]<<8;}
static uint32_t u32(const uint8_t *p){return u16(p)|(uint32_t)u16(p+2)<<16;}
static int32_t i32(const uint8_t *p){uint32_t u=u32(p);int32_t v;memcpy(&v,&u,4);return v;}
static bool point_ok(map_nav_point p){return p.latitude_e7>=-850000000&&p.latitude_e7<=850000000&&p.longitude_e7>=-1800000000&&p.longitude_e7<=1800000000;}
static bool reserve(void)
{
    if(front&&pending)return true;
    size_t bytes=MAP_NAV_POINTS*sizeof(*front);
#ifdef ESP_PLATFORM
    front=heap_caps_malloc(bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    pending=heap_caps_malloc(bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
#else
    front=malloc(bytes);pending=malloc(bytes);
#endif
    if(front&&pending)return true;
    free(front);free(pending);front=pending=NULL;return false;
}
bool map_navigation_init(void)
{
    if(mutex)return true;
#ifdef ESP_PLATFORM
    mutex=xSemaphoreCreateMutexStatic(&mutex_storage);
#else
    mutex=true;
#endif
    return mutex!=0;
}
void map_navigation_reset(void)
{
    if(!mutex)return;
    lock();uint32_t revision=info.revision+1;info=(map_navigation_info){.revision=revision};
    pending_used=pending_count=pending_id=0;have_guide=false;unlock();
}
bool map_navigation_receive(const uint8_t *p,size_t n,int64_t now)
{
    if(!mutex||!p||n!=20||p[0]!=MAP_NAV_MAGIC||now<0)return false;
    bool ok=false;lock();
    switch(p[1]){
    case 0: /* Probe: an older GPS-only receiver rejects this version. */
        ok=u16(p+2)>=1&&u16(p+2)<=4;break;
    case 1:{
        uint16_t id=u16(p+2),count=u16(p+4);uint32_t meters=u32(p+6),seconds=u32(p+10);
        if(!id||count<2||count>MAP_NAV_POINTS||!meters||meters>1000000||seconds>604800||!reserve())break;
        pending_id=id;pending_count=count;pending_used=0;pending_m=meters;pending_seconds=seconds;
        pending_surface_only=(p[18]&1)!=0;
        pending_checksum=u32(p+14);hash=2166136261u;info.receiving=true;ok=true;break;
    }
    case 2:{
        unsigned index=u16(p+2);if(!info.receiving||index!=pending_used||index>=pending_count)break;
        unsigned count=pending_count-index>=2?2:1;
        map_nav_point pair[2];
        for(unsigned i=0;i<count;i++){
            pair[i]=(map_nav_point){i32(p+4+i*8),i32(p+8+i*8)};
            if(!point_ok(pair[i]))goto done;
        }
        memcpy(pending+index,pair,count*sizeof(*pair));pending_used+=count;
        for(unsigned i=0;i<count*8;i++)hash=(hash^p[4+i])*16777619u;
        ok=true;break;
    }
    case 3:
        if(!info.receiving||u16(p+2)!=pending_id||pending_used!=pending_count||hash!=pending_checksum)break;
        {map_nav_point *old=front;front=pending;pending=old;}
        info=(map_navigation_info){.revision=info.revision+1,.route_id=pending_id,.point_count=pending_count,
            .total_m=pending_m,.total_seconds=pending_seconds,.active=true,.surface_only=pending_surface_only};
        pending_count=pending_used=0;have_guide=false;ok=true;break;
    case 4:
    case 6:
    case 7:{
        uint16_t seq=u16(p+4);uint8_t flags=p[6];uint32_t next=u32(p+8),remaining=u32(p+12),seconds=u32(p+16);
        uint16_t maneuver=0;
        bool has_cut=p[1]==6||(p[1]==7&&(flags&32));
        if(p[1]==7){
            if(flags&~63)break;
            flags&=31;maneuver=seconds>>20;seconds&=0xfffff;
            if(!maneuver)break;
        }
        uint16_t segment=0,fraction=0;
        if(has_cut){
            segment=remaining>>20;fraction=next>>20;
            remaining&=0xfffff;next&=0xfffff;
            if(!info.active||segment+1>=info.point_count)break;
        }
        if((flags&MAP_NAV_APPROACH)&&
           (has_cut||(flags&(MAP_NAV_PAUSED|MAP_NAV_OFF_ROUTE|MAP_NAV_ARRIVED))!=MAP_NAV_PAUSED))break;
        if(!info.active||u16(p+2)!=info.route_id||p[7]>12||(flags&~31)||!(flags&MAP_NAV_ACTIVE)||
           next>1000000||remaining>1000000||seconds>604800)break;
        if(have_guide&&(uint16_t)(seq-info.sequence)>=32768)break;
        /* Identical keepalives may not revive a stale guidance message. */
        if(have_guide&&seq==info.sequence){ok=true;break;}
        info.guidance_updates++;info.sequence=seq;info.flags=flags;info.turn=p[7];info.next_m=next;info.remaining_m=remaining;
        info.remaining_seconds=seconds;info.received_ms=now;
        info.maneuver_id=maneuver;
        if(has_cut&&(!info.has_cut||segment>info.cut_segment||
           (segment==info.cut_segment&&fraction>=info.cut_fraction))){
            info.has_cut=true;info.cut_segment=segment;info.cut_fraction=fraction;
        }
        have_guide=true;ok=true;break;
    }
    case 5:
        /* A route-specific clear cannot cancel a newer route accidentally. */
        if(u16(p+2)&&u16(p+2)!=info.route_id&&u16(p+2)!=pending_id)break;
        {uint32_t revision=info.revision+1;info=(map_navigation_info){.revision=revision};}
        pending_count=pending_used=pending_id=0;have_guide=false;ok=true;break;
    default:break;
    }
done:unlock();
#ifdef ESP_PLATFORM
    if(ok&&p[1]==3){
        map_navigation_info current=map_navigation_status(now);
        ESP_LOGI("map_nav","Route committed: id=%u points=%u",current.route_id,current.point_count);
    }
#endif
    return ok;
}
map_navigation_info map_navigation_status(int64_t now)
{
    if(!mutex)return (map_navigation_info){0};
    lock();map_navigation_info result=info;
    result.guidance_fresh=have_guide&&now>=info.received_ms&&now-info.received_ms<8000;
    unlock();return result;
}
size_t map_navigation_copy(map_nav_point *out,size_t capacity,uint32_t *revision)
{
    if(!mutex)return 0;
    lock();if(revision)*revision=info.revision;size_t count=info.active?info.point_count:0;
    if(count&&out&&capacity>=count)memcpy(out,front,count*sizeof(*out));else count=0;
    unlock();return count;
}
