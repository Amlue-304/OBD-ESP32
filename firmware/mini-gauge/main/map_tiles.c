#include "map_tiles.h"
#include "map_scale.h"
#include "map_tile_order.h"
#include "map_gzip.h"
#include "map_ble.h"
#include "wifi_manager.h"
#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "map_phone.h"

#define SEGMENT_LIMIT 16384
#define TILE_BYTES_LIMIT (2*1024*1024)
#define AREA_POLYGON_LIMIT 12288
#define AREA_VERTEX_LIMIT 65536
#define AREA_RING_LIMIT 16384
#define AREA_SCRATCH_LIMIT 8192
typedef struct {int x,y;unsigned extent;map_segment *segments;size_t count;bool valid,limited;map_area_mesh areas;unsigned refs,generation;} tile_entry;
static tile_entry cache[4];
static SemaphoreHandle_t cache_lock;
static TaskHandle_t map_task;
static atomic_bool active,render_waiting_slot;
static atomic_uint zoom_index,loaded,total,revision;
static atomic_int status=MAP_TILES_WAIT_GPS;
static char tile_prefix[192];
static bool compressed,unsupported_encoding;
static esp_err_t http_event(esp_http_client_event_t *event)
{
    if(event->event_id==HTTP_EVENT_ON_HEADER&&event->header_key&&event->header_value&&
       !strcasecmp(event->header_key,"Content-Encoding")){
        compressed=!strcasecmp(event->header_value,"gzip");
        unsupported_encoding=!compressed&&strcasecmp(event->header_value,"identity");
    }
    return ESP_OK;
}
static uint8_t *download(const char *url,size_t limit,size_t *length)
{
    int64_t started=esp_timer_get_time();
    *length=0;compressed=false;unsupported_encoding=false;
    esp_http_client_config_t cfg={.url=url,.timeout_ms=10000,.crt_bundle_attach=esp_crt_bundle_attach,
        .user_agent="ESP32-OBD-map/1.0",.buffer_size=2048,.event_handler=http_event};
    esp_http_client_handle_t client=esp_http_client_init(&cfg);
    if(!client)return NULL;
    esp_http_client_set_header(client,"Accept-Encoding","gzip");
    uint8_t *data=NULL;size_t used=0,capacity=limit<65536?limit:65536;bool ok=false;int stage=1,rc=0;
    rc=esp_http_client_open(client,0);if(rc!=ESP_OK)goto done;
    stage=2;int64_t header=esp_http_client_fetch_headers(client);if(header<0){rc=(int)header;goto done;}
    stage=3;rc=esp_http_client_get_status_code(client);if(rc!=200||unsupported_encoding)goto done;
    stage=4;
    int64_t expected=esp_http_client_get_content_length(client);
    if(expected>(int64_t)limit)goto done;
    if(expected>0)capacity=(size_t)expected;
    data=heap_caps_malloc(capacity+1,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!data)goto done;
    stage=5;
    int64_t body_started=esp_timer_get_time(),last_progress=body_started;
    esp_http_client_set_timeout_ms(client,2000);
    for(;;){
        int64_t now=esp_timer_get_time();
        if(!atomic_load(&active)||now-body_started>90000000||now-last_progress>15000000)goto done;
        if(used==capacity){
            if(esp_http_client_is_complete_data_received(client)){ok=true;break;}
            if(capacity==limit)goto done;
            size_t bigger=capacity*2;if(bigger>limit)bigger=limit;
            uint8_t *next=heap_caps_realloc(data,bigger+1,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
            if(!next)goto done;
            data=next;capacity=bigger;
        }
        size_t remaining=capacity-used;
        int n=esp_http_client_read(client,(char *)data+used,remaining>4096?4096:(int)remaining);
        if(n==-ESP_ERR_HTTP_EAGAIN)continue;
        if(n<0){rc=n;goto done;}
        if(!n){ok=esp_http_client_is_complete_data_received(client);break;}
        used+=(size_t)n;last_progress=esp_timer_get_time();
    }
done:
    if(!ok&&atomic_load(&active)){
        int tls=0,flags=0;esp_err_t terr=esp_http_client_get_and_clear_last_tls_error(client,&tls,&flags);
        ESP_LOGW("map_tiles","Download failed stage=%d code=%d tls_result=%d tls=%d flags=%d bytes=%u",stage,rc,terr,tls,flags,(unsigned)used);
    }
    esp_http_client_close(client);esp_http_client_cleanup(client);
    if(!ok){free(data);return NULL;}
    ESP_LOGI("map_tiles","Download ready: %u bytes in %u ms",(unsigned)used,(unsigned)((esp_timer_get_time()-started)/1000));
    if(compressed){
        size_t decoded=0;uint8_t *plain=map_gzip_decode(data,used,limit,&decoded);free(data);
        if(!plain){ESP_LOGW("map_tiles","Compressed map rejected");return NULL;}
        ESP_LOGI("map_tiles","Map inflated: %u to %u bytes",(unsigned)used,(unsigned)decoded);
        ESP_LOGI("map_tiles","Memory minima: internal=%u psram=%u",
            (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),
            (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
        *length=decoded;return plain;
    }
    data[used]=0;*length=used;return data;
}
static bool source(void)
{
    if(*tile_prefix)return true;
    size_t size;uint8_t *data=download("https://tiles.openfreemap.org/planet",65536,&size);
    if(!data){ESP_LOGW("map_tiles","Map source unavailable");return false;}
    cJSON *root=cJSON_Parse((char *)data);free(data);
    cJSON *tiles=cJSON_GetObjectItemCaseSensitive(root,"tiles");cJSON *item=cJSON_GetArrayItem(tiles,0);
    const char *url=cJSON_IsString(item)?item->valuestring:NULL;
    const char *suffix=url?strstr(url,"{z}/{x}/{y}.pbf"):NULL;
    bool ok=url&&suffix&&!strcmp(suffix,"{z}/{x}/{y}.pbf")&&
        !strncmp(url,"https://tiles.openfreemap.org/planet/",strlen("https://tiles.openfreemap.org/planet/"))&&
        suffix-url<(int)sizeof(tile_prefix)&&suffix>url;
    if(ok){memcpy(tile_prefix,url,suffix-url);tile_prefix[suffix-url]=0;}
    cJSON_Delete(root);
    if(ok)ESP_LOGI("map_tiles","Map source ready");
    return ok;
}
static int find(int x,int y)
{
    for(int i=0;i<4;i++)if(cache[i].valid&&cache[i].x==x&&cache[i].y==y)return i;
    return -1;
}
static int desired(double cx,double cy,double span,int xs[4],int ys[4])
{
    int count=0;
    for(int y=(int)floor(cy-span/2);y<=(int)floor(cy+span/2);y++)
        for(int x=(int)floor(cx-span/2);x<=(int)floor(cx+span/2);x++){
            if(y<0||y>=MAP_VECTOR_WORLD)continue;
            if(count>=4)goto complete;
            xs[count]=(x+MAP_VECTOR_WORLD)%MAP_VECTOR_WORLD;ys[count++]=y;
        }
complete:
    map_tile_order(cx,cy,MAP_VECTOR_WORLD,xs,ys,count);
    return count;
}
static bool wanted(const tile_entry *tile,const int xs[4],const int ys[4],int count)
{
    for(int i=0;i<count;i++)if(tile->valid&&tile->x==xs[i]&&tile->y==ys[i])return true;
    return false;
}
static void free_areas(map_area_mesh *mesh)
{
    free(mesh->polygons);free(mesh->vertices);free(mesh->rings);*mesh=(map_area_mesh){0};
}
static void *area_alloc(size_t size){return heap_caps_malloc(size,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);}
static void *shrink_area(void *data,size_t bytes)
{
    if(!bytes){free(data);return NULL;}
    void *small=heap_caps_realloc(data,bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);return small?small:data;
}
static bool decode_areas(const uint8_t *data,size_t length,map_area_mesh *mesh)
{
    *mesh=(map_area_mesh){.polygon_capacity=AREA_POLYGON_LIMIT,.vertex_capacity=AREA_VERTEX_LIMIT,.ring_capacity=AREA_RING_LIMIT};
    mesh->polygons=area_alloc(AREA_POLYGON_LIMIT*sizeof(*mesh->polygons));
    mesh->vertices=area_alloc(AREA_VERTEX_LIMIT*sizeof(*mesh->vertices));
    mesh->rings=area_alloc(AREA_RING_LIMIT*sizeof(*mesh->rings));
    map_vertex *scratch=area_alloc(AREA_SCRATCH_LIMIT*sizeof(*scratch));
    if(!mesh->polygons||!mesh->vertices||!mesh->rings||!scratch){free(scratch);free_areas(mesh);return false;}
    map_vector_result result=map_vector_decode_areas(data,length,mesh,scratch,AREA_SCRATCH_LIMIT);free(scratch);
    if(result==MAP_VECTOR_INVALID){free_areas(mesh);ESP_LOGW("map_tiles","Area geometry rejected; keeping roads");return false;}
    mesh->polygons=shrink_area(mesh->polygons,mesh->polygon_count*sizeof(*mesh->polygons));
    mesh->vertices=shrink_area(mesh->vertices,mesh->vertex_count*sizeof(*mesh->vertices));
    mesh->rings=shrink_area(mesh->rings,mesh->ring_count*sizeof(*mesh->rings));
    return result==MAP_VECTOR_OK;
}
static int fetch_tile(int x,int y,const int xs[4],const int ys[4],int count)
{
    /* Evict only an unleased, no-longer-wanted tile before network/decode
     * allocations. This offsets part of the second render buffer's peak. */
    int slot=-1;unsigned generation=0;
    xSemaphoreTake(cache_lock,portMAX_DELAY);
    for(int i=0;i<4;i++)if(!wanted(&cache[i],xs,ys,count)&&!cache[i].refs){slot=i;break;}
    if(slot>=0){
        generation=cache[slot].generation+1;
        free(cache[slot].segments);free_areas(&cache[slot].areas);
        cache[slot]=(tile_entry){.generation=generation};
        /* The retained front bitmap stays valid; publish a revision only
         * when replacement geometry is committed, not when freeing a slot. */
    }
    xSemaphoreGive(cache_lock);
    if(slot<0){atomic_store(&render_waiting_slot,true);return 2;}
    atomic_store(&render_waiting_slot,false);
    char url[256];snprintf(url,sizeof(url),"%s%d/%d/%d.pbf",tile_prefix,MAP_VECTOR_ZOOM,x,y);
    size_t length;uint8_t *data=download(url,TILE_BYTES_LIMIT,&length);
    if(!data){ESP_LOGW("map_tiles","Map tile unavailable");return false;}
    map_segment *segments=heap_caps_malloc(SEGMENT_LIMIT*sizeof(*segments),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!segments){free(data);return false;}
    size_t n;unsigned extent;map_vector_result result=map_vector_decode(data,length,segments,SEGMENT_LIMIT,&n,&extent);
    if(result==MAP_VECTOR_INVALID){ESP_LOGW("map_tiles","Map tile decode rejected");free(data);free(segments);return false;}
    map_area_mesh areas;bool areas_complete=decode_areas(data,length,&areas);free(data);
    if(!n){free(segments);segments=NULL;}
    else {map_segment *smaller=heap_caps_realloc(segments,n*sizeof(*segments),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);if(smaller)segments=smaller;}
    xSemaphoreTake(cache_lock,portMAX_DELAY);
    cache[slot]=(tile_entry){.x=x,.y=y,.extent=extent,.segments=segments,.count=n,.valid=true,
        .limited=result==MAP_VECTOR_LIMIT||!areas_complete,.areas=areas,.generation=generation};
    atomic_fetch_add(&revision,1);
    xSemaphoreGive(cache_lock);
    unsigned kinds[4]={0};for(size_t i=0;i<areas.polygon_count;i++)kinds[areas.polygons[i].kind]++;
    ESP_LOGI("map_tiles","Cached vector tile (%u segments, %u areas): water=%u green=%u buildings=%u natural_limited=%d",
        (unsigned)n,(unsigned)areas.polygon_count,kinds[1],kinds[2],kinds[3],areas.natural_limited);
    return slot>=0;
}
static void worker(void *arg)
{
    (void)arg;int64_t retry_at=0;
    for(;;){
        ulTaskNotifyTake(pdTRUE,atomic_load(&active)?pdMS_TO_TICKS(300):portMAX_DELAY);
        if(!atomic_load(&active)){
            /* Phone raster mode replaces the vector working set. Free only
             * unleased geometry, on its owning worker after any fetch ends. */
            if(map_phone_active()){
                xSemaphoreTake(cache_lock,portMAX_DELAY);bool changed=false;
                for(unsigned i=0;i<4;i++)if(cache[i].valid&&!cache[i].refs){
                    free(cache[i].segments);free_areas(&cache[i].areas);
                    cache[i]=(tile_entry){.generation=cache[i].generation+1};changed=true;
                }
                if(changed)atomic_fetch_add(&revision,1);
                xSemaphoreGive(cache_lock);
            }
        }
        if(map_phone_work_run())continue;
        if(!atomic_load(&active))continue;
        /* Metadata has no location dependency: overlap its TLS request with
         * phone pairing/GPS acquisition instead of serializing both waits. */
        int64_t now=esp_timer_get_time()/1000;
        if(!*tile_prefix&&wifi_manager_status()==WIFI_ONLINE&&now>=retry_at){
            if(!source()){retry_at=esp_timer_get_time()/1000+10000;continue;}
        }
        if(!atomic_load(&active))continue;
        map_fix fix;double cx,cy;
        if(!map_ble_snapshot(&fix)||!map_vector_world(fix.latitude_e7,fix.longitude_e7,&cx,&cy)){
            atomic_store(&render_waiting_slot,false);atomic_store(&status,MAP_TILES_WAIT_GPS);continue;
        }
        int xs[4],ys[4];int needed=desired(cx,cy,map_tiles_span(fix.latitude_e7)*MAP_CACHE_VIEW_FACTOR,xs,ys);unsigned have=0;bool limited=false;
        xSemaphoreTake(cache_lock,portMAX_DELAY);
        for(int i=0;i<needed;i++){int j=find(xs[i],ys[i]);if(j>=0){have++;limited|=cache[j].limited;}}
        xSemaphoreGive(cache_lock);atomic_store(&loaded,have);atomic_store(&total,needed);
        if(have==(unsigned)needed){atomic_store(&render_waiting_slot,false);atomic_store(&status,limited?MAP_TILES_PARTIAL:MAP_TILES_READY);continue;}
        wifi_status wifi=wifi_manager_status();
        if(wifi!=WIFI_ONLINE){
            atomic_store(&render_waiting_slot,false);
            atomic_store(&status,MAP_TILES_WAIT_WIFI);
            /* The user's Wi-Fi selection owns connection and recovery. */
            continue;
        }
        if(esp_timer_get_time()/1000<retry_at)continue;
        atomic_store(&status,MAP_TILES_LOADING);
        if(!source()){atomic_store(&status,MAP_TILES_ERROR);retry_at=esp_timer_get_time()/1000+10000;continue;}
        for(int i=0;i<needed&&atomic_load(&active);i++){
            xSemaphoreTake(cache_lock,portMAX_DELAY);bool cached=find(xs[i],ys[i])>=0;xSemaphoreGive(cache_lock);
            if(!cached){
                int result=fetch_tile(xs[i],ys[i],xs,ys,needed);
                if(result==2){retry_at=0;break;}
                if(!result){atomic_store(&status,MAP_TILES_ERROR);retry_at=esp_timer_get_time()/1000+10000;break;}
            }
        }
    }
}
bool map_tiles_init(void)
{
    if(cache_lock)return true;
    cache_lock=xSemaphoreCreateMutex();
    if(!cache_lock)return false;
    if(xTaskCreate(worker,"map_tiles",16384,NULL,2,&map_task)!=pdPASS){vSemaphoreDelete(cache_lock);cache_lock=NULL;return false;}
    map_phone_worker_available(true);
    return true;
}
void map_tiles_set_active(bool on){if(!on)atomic_store(&render_waiting_slot,false);bool changed=atomic_exchange(&active,on)!=on;if(changed&&map_task)xTaskNotifyGive(map_task);}
void map_tiles_wake_background(void){if(map_task)xTaskNotifyGive(map_task);}
unsigned map_tiles_width_m(void){return map_scale_width(atomic_load(&zoom_index));}
double map_tiles_span(int32_t latitude_e7){return map_scale_span(latitude_e7,map_tiles_width_m());}
void map_tiles_cycle_zoom(void){atomic_fetch_add(&zoom_index,1);}
map_tiles_info map_tiles_status(void){return (map_tiles_info){atomic_load(&status),atomic_load(&loaded),atomic_load(&total)};}
uint32_t map_tiles_revision(void){return atomic_load(&revision);}
void map_tiles_visit(map_tile_visitor visitor,void *context)
{
    if(!visitor||!cache_lock)return;
    xSemaphoreTake(cache_lock,portMAX_DELAY);
    for(int i=0;i<4;i++)if(cache[i].valid)visitor(cache[i].x,cache[i].y,cache[i].extent,cache[i].segments,cache[i].count,context);
    xSemaphoreGive(cache_lock);
}
void map_tiles_visit_areas(map_area_visitor visitor,void *context)
{
    if(!visitor||!cache_lock)return;
    xSemaphoreTake(cache_lock,portMAX_DELAY);
    for(int i=0;i<4;i++)if(cache[i].valid&&cache[i].areas.polygon_count)visitor(cache[i].x,cache[i].y,&cache[i].areas,context);
    xSemaphoreGive(cache_lock);
}

bool map_tiles_acquire(map_tile_snapshot *out)
{
    if(!out||!cache_lock||atomic_load(&render_waiting_slot))return false;
    *out=(map_tile_snapshot){0};
    if(xSemaphoreTake(cache_lock,pdMS_TO_TICKS(2))!=pdTRUE)return false;
    out->revision=atomic_load(&revision);
    for(unsigned i=0;i<4;i++)if(cache[i].valid){
        tile_entry *c=&cache[i];c->refs++;
        out->tiles[out->count++]=(map_tile_view){.x=c->x,.y=c->y,.extent=c->extent,.slot=i,.generation=c->generation,
            .segments=c->segments,.count=c->count,.areas=c->areas};
    }
    xSemaphoreGive(cache_lock);return true;
}
void map_tiles_release(map_tile_snapshot *snapshot)
{
    if(!snapshot||!cache_lock)return;
    xSemaphoreTake(cache_lock,portMAX_DELAY);
    for(unsigned i=0;i<snapshot->count;i++){
        map_tile_view *v=&snapshot->tiles[i];
        if(v->slot<4&&cache[v->slot].generation==v->generation&&cache[v->slot].refs)cache[v->slot].refs--;
    }
    xSemaphoreGive(cache_lock);*snapshot=(map_tile_snapshot){0};
    if(atomic_load(&render_waiting_slot)&&map_task)xTaskNotifyGive(map_task);
}
