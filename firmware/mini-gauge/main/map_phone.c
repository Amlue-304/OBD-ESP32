#include "map_phone.h"
#include "map_theme.h"
#include "map_scale.h"
#include "map_block_cache.h"
#include "map_bank.h"
#include "zlib.h"
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <stdatomic.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
static SemaphoreHandle_t mutex;
static StaticSemaphore_t mutex_storage;
#define ALLOC(n) heap_caps_malloc(n,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)
#define LOCK() xSemaphoreTake(mutex,portMAX_DELAY)
#define UNLOCK() xSemaphoreGive(mutex)
#else
#define ALLOC(n) malloc(n)
static atomic_flag host_lock=ATOMIC_FLAG_INIT;
#define LOCK() while(atomic_flag_test_and_set_explicit(&host_lock,memory_order_acquire)){}
#define UNLOCK() atomic_flag_clear_explicit(&host_lock,memory_order_release)
#endif
enum {IDLE,RECEIVING,QUEUED,DECODING,ERROR};
static bool enabled,inflating,tiled,cache_initialized,local_radar,surface_only;
static unsigned protocol=1,committed_slot=255;
static int inventory=-1;
static int requested_theme=-1;
static int requested_demo=-1;
static bool demo_active,demo_paused;
static map_block_cache cache;
static bool direct_tiles,tile_waits_for_view;
static bool direct_view_pending(void){return direct_tiles&&cache.composing&&cache.compose_complete;}
static map_bank bank;
static bool restoring,restore_scan,commit_read=true,skip_preview;
static int32_t demand_gx=INT32_MIN,demand_gy=INT32_MIN;
static size_t expand_row;
static map_grid_key pending_key;
static size_t decode_count;
static void *block_alloc(size_t n){return ALLOC(n);}
static uint8_t *packet;
static unsigned state,width=150,theme;
static int32_t latitude,longitude;
static uint32_t generation=1,received,length,expected_crc,running_crc,committed;
static int64_t touched,receive_started;
static map_phone_frame pending;
static z_stream stream;
static uint16_t *decode_output;
static uint16_t palette[256];
static unsigned palette_count;
static size_t decode_bytes,decode_header,convert_remaining;
enum {WORK_IDLE,WORK_QUEUED,WORK_RUNNING,WORK_DONE};
static struct {
    bool available,cancelled,ready;
    unsigned phase;
    uint32_t generation;
    int64_t queued_at;
    uint16_t *output;
    map_phone_frame frame;
} work;
static bool work_cancelled(void){return work.phase==WORK_RUNNING&&(work.cancelled||work.generation!=generation);}
#ifdef ESP_PLATFORM
static int64_t decode_started;
static uint64_t decode_cpu;
static unsigned decode_slices,decode_max;
static int64_t mosaic_started;
static uint64_t mosaic_cpu;
static unsigned mosaic_slices,mosaic_max;
#endif
static uint16_t u16(const uint8_t *p){return p[0]|(p[1]<<8);}
static uint32_t u32(const uint8_t *p){return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static void put32(uint8_t *p,uint32_t n){for(unsigned i=0;i<4;i++)p[i]=n>>(8*i);}
static bool full_view_covered(void)
{
    if(!cache.have_front||!cache.front_complete||cache.last_profile.width!=width||cache.last_profile.theme!=theme)return false;
    uint32_t n=map_grid_count(cache.last_profile.reference_latitude,width);double x,y;
    if(!n||!map_vector_world(latitude,longitude,&x,&y))return false;
    double world=(double)n*256,dx=x*map_grid_scale(n)-cache.last_x,dy=y*map_grid_scale(n)-cache.last_y;
    if(dx>world/2)dx-=world;
    if(dx< -world/2)dx+=world;
    return fabs(dx)<=87&&fabs(dy)<=87;
}
static void cancel(void)
{
    if(inflating)inflateEnd(&stream);
    tile_waits_for_view=false;
    inflating=false;cache.reserved=-1;decode_output=NULL;state=IDLE;received=length=0;pending=(map_phone_frame){0};convert_remaining=0;expand_row=0;restoring=false;
}
static void expire(int64_t now){if(state==RECEIVING&&now-touched>15000){cancel();state=ERROR;}}
static voidpf zalloc_psram(voidpf unused,uInt count,uInt size)
{(void)unused;if(size&&count>SIZE_MAX/size)return NULL;return ALLOC((size_t)count*size);}
static void zfree_psram(voidpf unused,voidpf p){(void)unused;free(p);}
bool map_phone_init(void)
{
if(!cache_initialized){map_block_init(&cache,block_alloc);map_bank_init(&bank,block_alloc);cache_initialized=true;}
#ifdef ESP_PLATFORM
    if(!mutex)mutex=xSemaphoreCreateMutexStatic(&mutex_storage);
    return mutex!=NULL;
#else
    return true;
#endif
}
static bool page_closed;
bool map_phone_active(void){LOCK();bool value=enabled&&!page_closed;UNLOCK();return value;}
bool map_phone_uses_tiles(void){LOCK();bool value=enabled&&tiled&&!page_closed;UNLOCK();return value;}
void map_phone_local_radar(bool active)
{
    LOCK();
    if(local_radar!=active){
        local_radar=active;cancel();inventory=-1;generation++;
        map_block_cancel_mosaic(&cache);restore_scan=commit_read=true;
    }
    UNLOCK();
}
void map_phone_surface_only(bool active)
{
    LOCK();
    if(surface_only!=active){
        surface_only=active;generation++;cancel();inventory=-1;committed=0;committed_slot=255;
        map_block_clear(&cache);map_bank_clear(&bank);restore_scan=false;commit_read=true;
    }
    UNLOCK();
}
void map_phone_demand(unsigned w,unsigned t,int32_t lat,int32_t lon)
{
    LOCK();
    if(width!=w||theme!=t){width=w;theme=t;generation++;cancel();map_block_cancel_mosaic(&cache);cache.have_front=false;restore_scan=commit_read=true;}
    if(local_radar){latitude=lat;longitude=lon;UNLOCK();return;}
    double x,y;uint32_t n=map_grid_count((int32_t)lround(lat/1000000.)*1000000,w);
    if(n&&map_vector_world(lat,lon,&x,&y)){int32_t gx=map_grid_wrap((int64_t)floor(x*n/MAP_VECTOR_WORLD),n),gy=floor(y*n/MAP_VECTOR_WORLD);if(gx!=demand_gx||gy!=demand_gy){restore_scan=true;demand_gx=gx;demand_gy=gy;}}
    latitude=lat;longitude=lon;UNLOCK();
}
void map_phone_disconnect(void){LOCK();cancel();map_block_cancel_mosaic(&cache);protocol=1;inventory=-1;requested_theme=requested_demo=-1;UNLOCK();}
void map_phone_set_page_open(bool open)
{
    LOCK();
    if(page_closed==open){
        page_closed=!open;
        generation++;
        cancel();
        map_block_cancel_mosaic(&cache);
        cache.have_front=false;
        if(!open)requested_demo=-1;
        restore_scan=commit_read=true;
    }
    UNLOCK();
}
void map_phone_suspend(void){LOCK();cancel();map_block_cancel_mosaic(&cache);enabled=false;generation++;requested_theme=requested_demo=-1;UNLOCK();}
bool map_phone_take_theme(unsigned *out)
{
    if(!out)return false;
    LOCK();bool pending=requested_theme>=0;
    if(pending){*out=(unsigned)requested_theme;requested_theme=-1;}
    UNLOCK();return pending;
}
bool map_phone_take_demo(unsigned *out)
{
    if(!out)return false;
    LOCK();bool pending=requested_demo>=0;
    if(pending){*out=(unsigned)requested_demo;requested_demo=-1;}
    UNLOCK();return pending;
}
void map_phone_set_demo_state(bool active,bool paused)
{
    LOCK();
    if(demo_active!=active){
        cancel();map_block_cancel_mosaic(&cache);generation++;
        inventory=-1;restore_scan=commit_read=true;
    }
    demo_active=active;demo_paused=active&&paused;
    UNLOCK();
}
void map_phone_resume_cached(void){LOCK();if(tiled){enabled=true;generation++;cache.have_front=false;restore_scan=commit_read=true;}UNLOCK();}
bool map_phone_composing(void){LOCK();bool value=cache.composing&&!direct_view_pending();UNLOCK();return value;}
void map_phone_use_front(const uint16_t *pixels,const map_phone_frame *frame)
{
    LOCK();
    if(work.phase==WORK_IDLE){
        map_block_mosaic source={0};
        if(frame)source=(map_block_mosaic){frame->latitude_e7,frame->longitude_e7,frame->span,frame->width_m,frame->theme,0};
        map_block_use_front(&cache,pixels,frame?&source:NULL);
    }
    UNLOCK();
}
void map_phone_set_direct_tiles(bool enabled)
{
    LOCK();
    direct_tiles=enabled;
    cache.have_front=false;
    map_block_cancel_mosaic(&cache);
    UNLOCK();
}
map_phone_tiles_result map_phone_take_tiles(map_grid_view *view,map_phone_frame *frame)
{
    LOCK();
    map_phone_tiles_result result=MAP_PHONE_TILES_NONE;
    bool worker_idle=work.phase==WORK_IDLE||(work.phase==WORK_DONE&&!work.ready);
    map_block_mosaic layout;
    if(tile_waits_for_view)result=MAP_PHONE_TILES_RELEASE;
    else if(direct_tiles&&enabled&&tiled&&!local_radar&&worker_idle&&view&&frame&&
            map_block_take_view(&cache,view,&layout)){
        *frame=(map_phone_frame){.id=committed,.latitude_e7=layout.latitude,.longitude_e7=layout.longitude,
            .width_m=layout.width,.theme=layout.theme,.kind=2,.span=layout.span};
        work.phase=WORK_IDLE;
        work.output=NULL;
        result=MAP_PHONE_TILES_READY;
    }
    UNLOCK();
    return result;
}
void map_phone_release_tiles(void)
{
    LOCK();
    if(cache.display_pins){
        map_block_release_view(&cache);
        cache.have_front=false;
        cache.probe.valid=false;
    }
    tile_waits_for_view=false;
    UNLOCK();
}
bool map_phone_tile_profile(unsigned w,unsigned t,map_grid_key *out)
{
    LOCK();
    const map_bank_entry *e=out&&enabled&&tiled&&!local_radar?map_bank_newest(&bank,w,t):NULL;
    if(e)*out=e->key;
    UNLOCK();
    return e!=NULL;
}
bool map_phone_copy_tile(const map_grid_key *key,uint8_t *out,size_t capacity,size_t *length,uint32_t *crc)
{
    LOCK();
    const map_bank_entry *e=key&&enabled&&tiled?map_bank_get(&bank,key):NULL;
    bool ok=false;
    if(e&&(!out||e->length<=capacity)){
        if(out)memcpy(out,e->data,e->length);
        if(length)*length=e->length;
        if(crc)*crc=e->crc;
        ok=true;
    }
    UNLOCK();
    return ok;
}
bool map_phone_mosaic(uint16_t *output,map_phone_frame *frame,int ax,int ay)
{
    LOCK();bool ready=false;
    if(!work_cancelled()&&!local_radar&&enabled&&tiled&&!page_closed&&output&&frame&&!(state!=IDLE&&pending.kind==3)){
        bool composing=cache.composing;
        map_block_begin(&cache,latitude,longitude,width,theme,ax,ay);
        if(direct_view_pending()){UNLOCK();return false;}
#ifdef ESP_PLATFORM
        if(!composing&&cache.composing){mosaic_started=esp_timer_get_time();mosaic_cpu=0;mosaic_slices=mosaic_max=0;}
        int64_t began=esp_timer_get_time();bool copying=cache.composing;
#else
        (void)composing;
#endif
        map_block_mosaic value;
        if(map_block_step(&cache,output,&value)){
            *frame=(map_phone_frame){.id=committed,.latitude_e7=value.latitude,.longitude_e7=value.longitude,.width_m=value.width,.theme=value.theme,.kind=2,.span=value.span};ready=true;
        }
#ifdef ESP_PLATFORM
        if(copying){unsigned us=esp_timer_get_time()-began;mosaic_cpu+=us;mosaic_slices++;if(us>mosaic_max)mosaic_max=us;
            if(ready)ESP_LOGI("map_phone","Mosaic complete wall_ms=%u cpu_us=%u slices=%u max_slice_us=%u detail_tiles=%u",(unsigned)((esp_timer_get_time()-mosaic_started)/1000),(unsigned)mosaic_cpu,mosaic_slices,mosaic_max,value.tiles);}
#endif
    }
    UNLOCK();return ready;
}
bool map_phone_receive(const uint8_t *p,size_t n,int64_t now)
{
    if(!p||n<2||p[0]!=MAP_PHONE_MAGIC)return false;
    LOCK();expire(now);bool ok=false;
    switch(p[1]){
    case 0:
        if((n!=3&&n!=4)||p[2]>1||(n==4&&p[3]!=2))break;
        if(n==4){protocol=2;tiled=true;}
        if(enabled!=(bool)p[2]){cancel();enabled=p[2];generation++;committed=0;}
        if(!enabled){free(packet);packet=NULL;map_block_clear(&cache);map_bank_clear(&bank);tiled=false;committed_slot=255;restore_scan=false;}
        ok=true;break;
    case 7:
        if(n==2){protocol=2;ok=true;}break;
    case 8:
        if(protocol==2&&n==3&&p[2]<MAP_THEME_COUNT){requested_theme=p[2];ok=true;}break;
    case 12:
        if(protocol==2&&n==3&&p[2]<=2){requested_demo=p[2];ok=true;}break;
    case 6:
        if(n==3&&protocol==2&&p[2]<MAP_GRID_SLOTS){if(!local_radar)inventory=p[2];ok=true;}break;
    case 1:{
        if(page_closed||local_radar||demo_active||!enabled||(n!=32&&n!=40)||((state==QUEUED||state==DECODING)&&!restoring))break;
        bool tile=n==40,preview=n==32&&p[19]==3;
        if(preview&&protocol!=2)break;
        if(tile&&(protocol!=2||p[19]!=2))break;
        int32_t lat=(int32_t)u32(p+8),lon=(int32_t)u32(p+12);
        uint32_t bytes=u32(p+20);
        map_grid_key key={0};
        if(tile){
            key=(map_grid_key){.x=lat,.y=lon,.reference_latitude=(int32_t)u32(p+32),.source=u32(p+36),.width=u16(p+16),.theme=p[18]};
            uint32_t grid=key.reference_latitude>=-850000000&&key.reference_latitude<=850000000?map_grid_count(key.reference_latitude,key.width):0;
            if(!grid||lat<0||lon<0||lat>=(int32_t)grid||lon>=(int32_t)grid||!key.source)break;
        }
        if(!u32(p+4)||(!tile&&(lat< -850000000||lat>850000000||lon< -1800000000||lon>1800000000))||
           u16(p+16)!=width||p[18]!=theme||u32(p+28)!=generation||!bytes||bytes>MAP_PHONE_LIMIT)break;
        if(!packet)packet=ALLOC(MAP_PHONE_LIMIT);
        if(!packet)break;
        skip_preview=preview&&full_view_covered();
        cancel();
        if(!tile&&!preview&&tiled){map_block_clear(&cache);map_bank_clear(&bank);tiled=false;}
        if(tile||preview)tiled=true;
        if(preview&&!skip_preview){map_block_cancel_mosaic(&cache);cache.have_front=false;}
        pending_key=key;pending=(map_phone_frame){.id=u32(p+4),.latitude_e7=lat,.longitude_e7=lon,.width_m=width,.theme=theme,.kind=tile?2:preview?3:1};
        length=bytes;expected_crc=u32(p+24);running_crc=crc32(0,NULL,0);state=RECEIVING;touched=receive_started=now;ok=true;break;
    }
    case 2:
        if(!enabled||n<=10||state!=RECEIVING||u32(p+2)!=pending.id||u32(p+6)!=received||n-10>length-received)break;
        memcpy(packet+received,p+10,n-10);running_crc=crc32(running_crc,p+10,(uInt)(n-10));
        received+=n-10;touched=now;ok=true;break;
    case 3:
        if(n!=6||state!=RECEIVING||u32(p+2)!=pending.id||received!=length||running_crc!=expected_crc)break;
        if(pending.kind==3&&skip_preview){committed=pending.id;commit_read=false;cancel();ok=true;break;}
        state=QUEUED;ok=true;
#ifdef ESP_PLATFORM
        ESP_LOGI("map_phone","Packet received id=%u bytes=%u transfer_ms=%u crc=ok",(unsigned)pending.id,(unsigned)length,(unsigned)(now-receive_started));
#endif
        break;
    case 4:
        if(n!=6||u32(p+2)!=pending.id)break;
        cancel();ok=true;break;
    default:break;
    }
    UNLOCK();return ok;
}
static void status(uint8_t out[MAP_PHONE_STATUS_BYTES],int64_t now,bool radio)
{
    LOCK();expire(now);memset(out,0,MAP_PHONE_STATUS_BYTES);
    if(radio&&inventory>=0){
        unsigned i=inventory;inventory=-1;const map_block *b=&cache.slots[i];
        out[0]='M';out[1]='I';out[2]=2;out[3]=i;put32(out+4,cache.revision);
        out[8]=b->key.width;out[9]=b->key.width>>8;out[10]=b->key.theme;out[11]=b->valid;
        put32(out+12,b->key.reference_latitude);put32(out+16,b->key.x);put32(out+20,b->key.y);put32(out+24,b->key.source);put32(out+28,b->crc);
        UNLOCK();return;
    }
    out[0]='M';out[1]='R';out[2]=protocol;out[3]=enabled;
    out[4]=width;out[5]=width>>8;out[6]=theme;out[7]=state;
    put32(out+8,state==IDLE?committed:pending.id);put32(out+12,received);put32(out+16,length);
    if(protocol==2&&state==IDLE){
        bool empty=bank.bytes==0;
        for(unsigned i=0;i<MAP_GRID_SLOTS&&empty;i++)empty=!cache.slots[i].valid;
        put32(out+12,(cache.revision<<8)|committed_slot);
        put32(out+16,MAP_PHONE_CAP_STYLE_CONTROL|MAP_PHONE_CAP_EXTENDED_STYLES|MAP_PHONE_CAP_ROAD_MATCH|MAP_PHONE_CAP_DEMO_CONTROL|(page_closed?MAP_PHONE_MAP_PAGE_CLOSED:0)|(demo_active?MAP_PHONE_DEMO_ACTIVE:0)|(demo_paused?MAP_PHONE_DEMO_PAUSED:0)|(surface_only?MAP_PHONE_SURFACE_ONLY:0)|(empty?MAP_PHONE_EMPTY_INVENTORY:0)|(page_closed?0:local_radar?19:3|(full_view_covered()?4:0)|(map_bank_covered(&bank,latitude,longitude,width,theme)?8:0)));
        if(radio)commit_read=true;
    }
    put32(out+20,(uint32_t)latitude);put32(out+24,(uint32_t)longitude);put32(out+28,generation);UNLOCK();
}
void map_phone_status(uint8_t out[MAP_PHONE_STATUS_BYTES],int64_t now){status(out,now,false);}
void map_phone_read(uint8_t out[MAP_PHONE_STATUS_BYTES],int64_t now){status(out,now,true);}
static bool finish(map_phone_frame *frame)
{
    bool local=restoring;
    if(!local){committed=pending.id;commit_read=false;}
    bool tile=pending.kind==2;
    if(tile){
        unsigned slot=cache.reserved;if(!local)committed_slot=slot;
        map_block_commit(&cache,slot,&pending_key,expected_crc);
        if(!local)map_bank_put(&bank,&pending_key,packet,length,expected_crc);
#ifdef ESP_PLATFORM
        if(local)ESP_LOGI("map_phone","Local tile restored width=%u theme=%u bytes=%u bank_bytes=%u",pending_key.width,pending_key.theme,(unsigned)length,(unsigned)bank.bytes);
#endif
        restore_scan=true;
    }
    else *frame=pending;
    cancel();return !tile;
}
bool map_phone_step(uint16_t *out,size_t count,map_phone_frame *frame,int64_t now)
{
    if(!frame||count!=MAP_CACHE_PIXELS*MAP_CACHE_PIXELS)return false;
    LOCK();bool local=local_radar;UNLOCK();if(local)return false;
    if(!out){LOCK();if(state==QUEUED||state==DECODING){cancel();state=ERROR;}UNLOCK();return false;}
    LOCK();if(work_cancelled()){UNLOCK();return false;}expire(now);bool ready=false;
    if(state==IDLE&&enabled&&tiled&&!page_closed&&restore_scan&&commit_read){
        map_bank_entry *entry=map_bank_missing(&bank,&cache,latitude,longitude,width,theme);
        if(!entry)restore_scan=false;
        else{
            if(!packet)packet=ALLOC(MAP_PHONE_LIMIT);
            if(packet&&entry->length<=MAP_PHONE_LIMIT){
                memcpy(packet,entry->data,entry->length);length=entry->length;expected_crc=entry->crc;pending_key=entry->key;
                pending=(map_phone_frame){.width_m=width,.theme=theme,.kind=2};state=QUEUED;restoring=true;
            }else restore_scan=false;
        }
    }
    bool local_attempt=restoring;
#ifdef ESP_PLATFORM
    int64_t step_started=esp_timer_get_time();bool profile_this=state==QUEUED||state==DECODING;
    unsigned profile_kind=pending.kind;uint32_t profile_id=pending.id;
#endif
    if(state==QUEUED){
        decode_count=(pending.kind==2||pending.kind==3)?MAP_GRID_PIXELS*MAP_GRID_PIXELS:count;
        if(pending.kind==2){
            int slot=map_block_reserve(&cache,&pending_key,latitude,longitude);
            tile_waits_for_view=slot==-2&&cache.display_pins!=0;
            if(slot==-2)goto done;
            if(slot<0){cancel();state=ERROR;goto done;}
            out=cache.slots[slot].pixels;
        }
        palette_count=0;decode_header=0;decode_bytes=decode_count*2;
        if(length>=4&&packet[0]=='I'&&packet[1]=='P'&&packet[2]==1){
            palette_count=(unsigned)packet[3]+1;decode_header=4+palette_count*2;decode_bytes=decode_count;
            if(length<=decode_header){cancel();state=ERROR;goto done;}
            for(unsigned i=0;i<palette_count;i++)palette[i]=u16(packet+4+i*2);
        }
        memset(&stream,0,sizeof(stream));stream.zalloc=zalloc_psram;stream.zfree=zfree_psram;
        if(inflateInit(&stream)!=Z_OK){cancel();state=ERROR;goto done;}
        inflating=true;decode_output=out;stream.next_in=packet+decode_header;stream.avail_in=length-decode_header;state=DECODING;
#ifdef ESP_PLATFORM
        decode_started=esp_timer_get_time();decode_cpu=0;decode_slices=decode_max=0;
#endif
    }
    if(state!=DECODING)goto done;
    if(pending.kind==2)out=decode_output;
    if(decode_output!=out){cancel();state=ERROR;goto done;}
    if(expand_row){
        size_t stop=expand_row>4?expand_row-4:0;
        while(expand_row>stop){size_t y=--expand_row,sy=y*MAP_GRID_PIXELS/MAP_CACHE_PIXELS;
            for(int x=MAP_CACHE_PIXELS-1;x>=0;x--)out[y*MAP_CACHE_PIXELS+x]=out[sy*MAP_GRID_PIXELS+(size_t)x*MAP_GRID_PIXELS/MAP_CACHE_PIXELS];}
        if(!expand_row)ready=finish(frame);
        goto done;
    }
    if(convert_remaining){
        /* Expand backwards in the same back buffer; no third canvas or
         * framebuffer-sized index allocation is needed on ESP32. */
        size_t stop=convert_remaining>4096?convert_remaining-4096:0;
        while(convert_remaining>stop){size_t i=--convert_remaining;unsigned index=((uint8_t *)out)[i];
            if(index>=palette_count){cancel();state=ERROR;goto done;}out[i]=palette[index];}
        if(!convert_remaining){if(pending.kind==3)expand_row=MAP_CACHE_PIXELS;else ready=finish(frame);}
        goto done;
    }
    size_t total=decode_bytes,left=total-stream.total_out;
    /* One extra byte is never made available; an overlong stream is rejected. */
    stream.next_out=(Bytef *)out+stream.total_out;stream.avail_out=left>8192?8192:(uInt)left;
    uLong before=stream.total_out;
    int rc=inflate(&stream,Z_NO_FLUSH);
    if(rc==Z_STREAM_END&&stream.total_out==total&&stream.total_in==length-decode_header){
        if(palette_count){inflateEnd(&stream);inflating=false;convert_remaining=decode_count;}
        else{if(pending.kind==3)expand_row=MAP_CACHE_PIXELS;else ready=finish(frame);}
    }else if((rc!=Z_OK&&rc!=Z_BUF_ERROR)||stream.total_out==total||stream.total_out==before){cancel();state=ERROR;}
done:
    if(state==ERROR&&local_attempt)map_bank_remove(&bank,&pending_key);
#ifdef ESP_PLATFORM
    if(profile_this){unsigned elapsed=esp_timer_get_time()-step_started;decode_cpu+=elapsed;decode_slices++;if(elapsed>decode_max)decode_max=elapsed;
        if(ready||(profile_kind==2&&state==IDLE&&committed==profile_id))ESP_LOGI("map_phone","Decode complete wall_ms=%u cpu_us=%u slices=%u max_slice_us=%u",(unsigned)((esp_timer_get_time()-decode_started)/1000),(unsigned)decode_cpu,decode_slices,decode_max);}
#endif
    UNLOCK();return ready;
}

void map_phone_worker_available(bool available)
{
    LOCK();work.available=available;
    if(!available){
        if(work.phase==WORK_RUNNING)work.cancelled=true;
        else if(work.phase!=WORK_IDLE){if(work.ready)cache.have_front=false;work.phase=WORK_IDLE;work.output=NULL;}
    }
    UNLOCK();
}
bool map_phone_work_active(void){LOCK();bool active=work.phase!=WORK_IDLE;UNLOCK();return active;}
void map_phone_work_cancel(void)
{
    LOCK();
    if(work.phase==WORK_RUNNING)work.cancelled=true;
    else if(work.phase!=WORK_IDLE){
        if(work.ready)cache.have_front=false;
        if(inflating&&decode_output==work.output)cancel();
        map_block_cancel_mosaic(&cache);work.phase=WORK_IDLE;work.output=NULL;
    }
    UNLOCK();
}
map_phone_work_result map_phone_work_poll(uint16_t *output,map_phone_frame *frame,int64_t now)
{
    LOCK();
    if(work.phase==WORK_RUNNING){UNLOCK();return MAP_PHONE_WORK_WAIT;}
    if(!work.available||!output||!frame){UNLOCK();return MAP_PHONE_WORK_FALLBACK;}
    if(work.phase==WORK_QUEUED){
        /* An old HTTP request may still be leaving the shared worker. Reclaim
         * only an unstarted lease, so that initial phone maps never wait for TLS. */
        if(work.output==output&&now-work.queued_at>=50){work.phase=WORK_IDLE;work.output=NULL;UNLOCK();return MAP_PHONE_WORK_FALLBACK;}
        UNLOCK();return MAP_PHONE_WORK_WAIT;
    }
    if(work.phase==WORK_DONE){
        bool ready=work.ready&&!work.cancelled&&work.generation==generation&&work.output==output;
        if(ready)*frame=work.frame;
        else if(work.ready)cache.have_front=false;
        work.phase=WORK_IDLE;work.output=NULL;
        if(ready){UNLOCK();return MAP_PHONE_WORK_READY;}
    }
    work.phase=WORK_QUEUED;work.output=output;work.queued_at=now;work.generation=generation;work.cancelled=work.ready=false;
    UNLOCK();return MAP_PHONE_WORK_QUEUED;
}
bool map_phone_work_run(void)
{
    LOCK();
    if(!work.available||work.phase!=WORK_QUEUED){UNLOCK();return false;}
    work.phase=WORK_RUNNING;uint16_t *output=work.output;int64_t now=work.queued_at,queued_at=work.queued_at;
    UNLOCK();
#ifdef MAP_PHONE_WORKER_TEST
    extern void map_phone_worker_test_enter(void);map_phone_worker_test_enter();
#endif
    map_phone_frame frame={0};bool ready=false;unsigned passes=0;
    for(;;){
        LOCK();bool stop=work_cancelled();UNLOCK();if(stop)break;
#ifdef ESP_PLATFORM
        now=esp_timer_get_time()/1000;
#endif
        ready=map_phone_step(output,MAP_CACHE_PIXELS*MAP_CACHE_PIXELS,&frame,now);
        if(!ready)ready=map_phone_mosaic(output,&frame,0,0);
        passes++;
        LOCK();
        bool waiting_for_ui=tile_waits_for_view||direct_view_pending();
        bool more=!work_cancelled()&&!waiting_for_ui&&(state==QUEUED||state==DECODING||cache.composing);
        UNLOCK();
        if(ready||!more)break;
#ifdef ESP_PLATFORM
        /* Bounded decode/copy chunks, with regular time for the BLE host. */
        if(passes%4==0)vTaskDelay(pdMS_TO_TICKS(1));
#endif
    }
    LOCK();bool cancelled=work_cancelled();
    if(cancelled&&work.generation==generation){
        if(inflating&&decode_output==output)cancel();
        map_block_cancel_mosaic(&cache);
    }
    if(ready&&cancelled)cache.have_front=false;
    work.ready=ready&&!cancelled;work.frame=frame;work.phase=cancelled?WORK_IDLE:WORK_DONE;
    if(cancelled)work.output=NULL;
    UNLOCK();
#ifdef ESP_PLATFORM
    if(ready&&!cancelled)ESP_LOGI("map_phone","Background frame ready: wall_ms=%u passes=%u",(unsigned)(esp_timer_get_time()/1000-queued_at),passes);
#else
    (void)queued_at;(void)passes;
#endif
    return true;
}
