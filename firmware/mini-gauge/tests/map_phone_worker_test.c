/* Real sender/decoder plus a held worker thread to exercise buffer ownership. */
#include "map_phone.h"
#include "map_scale.h"
#include "map_grid.h"
#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
static pthread_mutex_t gate=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t condition=PTHREAD_COND_INITIALIZER;
static bool hold,entered,released;
void map_phone_worker_test_enter(void)
{
    pthread_mutex_lock(&gate);entered=true;pthread_cond_broadcast(&condition);
    while(hold&&!released)pthread_cond_wait(&condition,&gate);
    pthread_mutex_unlock(&gate);
}
static void arm(void){pthread_mutex_lock(&gate);hold=true;entered=released=false;pthread_mutex_unlock(&gate);}
static void wait_entered(void){pthread_mutex_lock(&gate);while(!entered)pthread_cond_wait(&condition,&gate);pthread_mutex_unlock(&gate);}
static void release(void){pthread_mutex_lock(&gate);released=true;pthread_cond_broadcast(&condition);pthread_mutex_unlock(&gate);}
static void *run(void *unused){(void)unused;assert(map_phone_work_run());return NULL;}
static void put(uint8_t *p,uint32_t v){for(unsigned i=0;i<4;i++)p[i]=v>>(i*8);}
static uint32_t get(const uint8_t *p){return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static void image(unsigned id,unsigned width,const uint16_t *raw)
{
    uint8_t status[32];map_phone_status(status,1000);
    uLongf n=compressBound(MAP_CACHE_PIXELS*MAP_CACHE_PIXELS*2);uint8_t *compressed=malloc(n);assert(compressed);
    assert(compress2(compressed,&n,(const uint8_t*)raw,MAP_CACHE_PIXELS*MAP_CACHE_PIXELS*2,3)==Z_OK&&n<=MAP_PHONE_LIMIT);
    uint8_t header[32]={82,1};put(header+4,id);header[16]=width;header[17]=width>>8;header[18]=0;
    put(header+20,n);put(header+24,crc32(0,compressed,n));put(header+28,get(status+28));assert(map_phone_receive(header,sizeof header,1000));
    for(unsigned at=0;at<n;){uint8_t packet[512]={82,2};unsigned count=n-at;if(count>502)count=502;put(packet+2,id);put(packet+6,at);memcpy(packet+10,compressed+at,count);assert(map_phone_receive(packet,count+10,1000));at+=count;}
    uint8_t commit[6]={82,3};put(commit+2,id);assert(map_phone_receive(commit,6,1000));free(compressed);
}
static void tile(unsigned id,int x,int y)
{
    uint16_t raw[256*256];for(unsigned i=0;i<256*256;i++)raw[i]=0x1234;
    uint8_t compressed[4096];uLongf n=sizeof compressed;assert(compress2(compressed,&n,(uint8_t*)raw,sizeof raw,3)==Z_OK);
    uint8_t status[32];map_phone_status(status,2000);
    uint8_t header[40]={82,1};put(header+4,id);put(header+8,x);put(header+12,y);header[16]=150;header[19]=2;
    put(header+20,n);put(header+24,crc32(0,compressed,n));put(header+28,get(status+28));put(header+36,123);
    assert(map_phone_receive(header,40,2000));
    for(unsigned at=0;at<n;){uint8_t p[512]={82,2};unsigned count=n-at;if(count>502)count=502;put(p+2,id);put(p+6,at);memcpy(p+10,compressed+at,count);assert(map_phone_receive(p,count+10,2000));at+=count;}
    uint8_t commit[6]={82,3};put(commit+2,id);assert(map_phone_receive(commit,6,2000));
}
int main(void)
{
    assert(map_phone_init());map_phone_worker_available(true);map_phone_demand(150,0,0,0);
    const uint8_t on[]={82,0,1},off[]={82,0,0};assert(map_phone_receive(on,3,1000));
    size_t bytes=MAP_CACHE_PIXELS*MAP_CACHE_PIXELS*2;uint16_t *raw=malloc(bytes),*out=malloc(bytes);assert(raw&&out);
    for(unsigned i=0;i<MAP_CACHE_PIXELS*MAP_CACHE_PIXELS;i++)raw[i]=i%37;
    memset(out,0xa5,bytes);image(1,150,raw);map_phone_frame frame;
    assert(map_phone_work_poll(out,&frame,1000)==MAP_PHONE_WORK_QUEUED);
    arm();pthread_t worker;assert(!pthread_create(&worker,NULL,run,NULL));wait_entered();
    map_phone_work_cancel();assert(map_phone_work_active());
    assert(map_phone_work_poll(out,&frame,1001)==MAP_PHONE_WORK_WAIT);
    assert(out[0]==0xa5a5);release();pthread_join(worker,NULL);assert(!map_phone_work_active());
    assert(out[0]==0xa5a5); /* Cancellation cannot return the buffer before quiescence. */
    /* Cancelling a canvas lease preserves an as-yet unstarted input packet. */
    assert(map_phone_work_poll(out,&frame,1002)==MAP_PHONE_WORK_QUEUED);
    hold=false;assert(map_phone_work_run());assert(map_phone_work_active());
    assert(map_phone_work_poll(out,&frame,1003)==MAP_PHONE_WORK_READY&&frame.id==1);
    assert(!map_phone_work_active()&&!memcmp(raw,out,bytes));
    /* An unstarted HTTP-worker job may fall back to UI without a second writer. */
    image(3,150,raw);assert(map_phone_work_poll(out,&frame,1004)==MAP_PHONE_WORK_QUEUED);
    assert(map_phone_work_poll(out,&frame,1055)==MAP_PHONE_WORK_FALLBACK&&!map_phone_work_run());
    bool ready=false;for(unsigned i=0;i<200&&!ready;i++)ready=map_phone_step(out,MAP_CACHE_PIXELS*MAP_CACHE_PIXELS,&frame,1055);
    assert(ready&&frame.id==3&&!memcmp(raw,out,bytes));
    /* A zoom change while the worker owns the buffer discards the old result. */
    image(4,150,raw);assert(map_phone_work_poll(out,&frame,1060)==MAP_PHONE_WORK_QUEUED);
    arm();assert(!pthread_create(&worker,NULL,run,NULL));wait_entered();map_phone_demand(400,0,0,0);
    assert(map_phone_work_active());release();pthread_join(worker,NULL);assert(!map_phone_work_active());
    assert(map_phone_receive(off,3,1100));
    /* Nine real R2 blocks decode and compose on the worker without UI writes. */
    map_phone_demand(150,0,0,0);const uint8_t on2[]={82,0,1,2};assert(map_phone_receive(on2,4,2000));
    unsigned n=map_grid_count(0,150),id=10;hold=false;
    map_phone_frame source={.latitude_e7=0,.longitude_e7=0,.width_m=150,.theme=0,.span=map_scale_span(0,150)};
    for(unsigned i=0;i<MAP_CACHE_PIXELS*MAP_CACHE_PIXELS;i++)raw[i]=0x4567;
    map_phone_use_front(raw,&source);
    tile(id++,(int)n/2,(int)n/2);
    assert(map_phone_work_poll(out,&frame,1990)==MAP_PHONE_WORK_QUEUED);
    arm();assert(!pthread_create(&worker,NULL,run,NULL));wait_entered();
    map_phone_use_front(out,&source); /* Cannot replace the front of a running lease. */
    release();pthread_join(worker,NULL);hold=false;
    assert(map_phone_work_poll(out,&frame,1991)==MAP_PHONE_WORK_READY&&frame.kind==2);
    bool have_detail=false,have_preview=false;
    for(unsigned i=0;i<MAP_CACHE_PIXELS*MAP_CACHE_PIXELS;i++){
        assert(raw[i]==0x4567);have_detail|=out[i]==0x1234;have_preview|=out[i]==0x4567;
    }
    assert(have_detail&&have_preview);
    for(int y=-1;y<=1;y++)for(int x=-1;x<=1;x++){
        if(!x&&!y)continue;
        tile(id++,(int)n/2+x,(int)n/2+y);
        assert(map_phone_work_poll(out,&frame,2000)==MAP_PHONE_WORK_QUEUED);assert(map_phone_work_run());
        assert(map_phone_work_poll(out,&frame,2000)==MAP_PHONE_WORK_READY&&frame.kind==2);
    }
    for(unsigned i=0;i<MAP_CACHE_PIXELS*MAP_CACHE_PIXELS;i++)assert(out[i]==0x1234);
    map_phone_demand(150,0,0,3500);
    assert(map_phone_work_poll(out,&frame,2002)==MAP_PHONE_WORK_QUEUED);assert(map_phone_work_run());
    /* A completed but unpresented mosaic must not poison front-cache reuse. */
    map_phone_work_cancel();assert(!map_phone_work_active());
    assert(map_phone_work_poll(out,&frame,2003)==MAP_PHONE_WORK_QUEUED);assert(map_phone_work_run());
    assert(map_phone_work_poll(out,&frame,2004)==MAP_PHONE_WORK_READY&&frame.kind==2);
    assert(map_phone_receive(off,3,2100));map_phone_worker_available(false);free(raw);free(out);
    puts("Phone background worker: real decode, single output lease, cancellation/zoom quiescence and HTTP fallback passed");
}
