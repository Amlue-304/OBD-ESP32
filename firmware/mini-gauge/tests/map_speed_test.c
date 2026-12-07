#include "map_phone.h"
#include "map_bank.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
static uint8_t status[32];
static void put(uint8_t *p,uint32_t n){for(unsigned i=0;i<4;i++)p[i]=n>>(8*i);}
static uint32_t get(const uint8_t *p){return p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static uint16_t *back;
static void feed(uint8_t *begin,unsigned begin_size,const uint8_t *data,size_t size)
{
    map_phone_read(status,0);put(begin+20,size);put(begin+24,crc32(0,data,size));put(begin+28,get(status+28));assert(map_phone_receive(begin,begin_size,0));
    uint32_t id=get(begin+4);
    for(size_t at=0;at<size;){uint8_t p[512]={82,2};unsigned n=size-at;if(n>502)n=502;put(p+2,id);put(p+6,at);memcpy(p+10,data+at,n);assert(map_phone_receive(p,n+10,0));at+=n;}
    uint8_t commit[6]={82,3};put(commit+2,id);assert(map_phone_receive(commit,6,0));
}
static bool process(map_phone_frame *frame)
{bool ready=false;unsigned calls=0;do{ready=map_phone_step(back,640*640,frame,0);map_phone_status(status,0);assert(++calls<1000);}while(status[7]!=0);map_phone_read(status,0);return ready;}
static uint32_t sequence;
static void profile(unsigned width)
{
    map_phone_demand(width,0,356812360,1397671250);uint32_t n=map_grid_count(357000000,width);double x,y;assert(map_vector_world(356812360,1397671250,&x,&y));int gx=floor(x*n/MAP_VECTOR_WORLD),gy=floor(y*n/MAP_VECTOR_WORLD);
    uint16_t raw[256*256];for(unsigned i=0;i<256*256;i++)raw[i]=width+(i/256%5);
    uint8_t data[262144];uLongf bytes=sizeof data;assert(compress2(data,&bytes,(void *)raw,sizeof raw,3)==Z_OK);
    for(int dy=-1;dy<=1;dy++)for(int dx=-1;dx<=1;dx++){
        uint8_t begin[40]={82,1};put(begin+4,++sequence);put(begin+8,gx+dx);put(begin+12,gy+dy);begin[16]=width;begin[17]=width>>8;begin[19]=2;put(begin+32,357000000);put(begin+36,7);
        feed(begin,40,data,bytes);map_phone_frame f;assert(!process(&f));
    }
    map_phone_frame f;for(unsigned i=0;!map_phone_mosaic(back,&f,0,0);i++)assert(i<1000);assert(f.width_m==width);
}
int main(void)
{
    assert(map_phone_init());back=malloc(640*640*2+2);assert(back);back[640*640]=0xbeef;
    uint8_t probe[]={82,7},on[]={82,0,1,2};assert(map_phone_receive(probe,2,0));assert(map_phone_receive(on,4,0));
    /* One 256px complete preview expands atomically, including every edge.
     * In-place expansion must never overwrite unconsumed source pixels. */
    uint16_t raw[256*256];for(unsigned y=0;y<256;y++)for(unsigned x=0;x<256;x++)raw[y*256+x]=(y*257+x)&65535;
    uint8_t data[262144];uLongf bytes=sizeof data;assert(compress2(data,&bytes,(void *)raw,sizeof raw,3)==Z_OK);
    uint8_t preview[32]={82,1};put(preview+4,++sequence);put(preview+8,356812360);put(preview+12,1397671250);preview[16]=150;preview[19]=3;
    feed(preview,32,data,bytes);map_phone_frame f;assert(process(&f)&&f.kind==3);
    for(unsigned y=0;y<640;y++)for(unsigned x=0;x<640;x++)assert(back[y*640+x]==raw[(y*256/640)*256+x*256/640]);assert(back[640*640]==0xbeef);
    profile(150);profile(400);profile(1000);
    /* Return to each scale repeatedly without any radio packets. The 16 RGB
     * slots cannot retain 27 tiles, so this specifically exercises the bank. */
    unsigned calls_total=0;
    for(unsigned turn=0;turn<9;turn++){
        unsigned widths[]={150,400,1000},width=widths[turn%3];map_phone_demand(width,0,356812360,1397671250);bool ready=false;
        map_phone_status(status,0);assert(get(status+16)&8);
        for(unsigned i=0;!ready;i++){
            assert(i<1000);assert(!map_phone_step(back,640*640,&f,0));ready=map_phone_mosaic(back,&f,0,0);calls_total++;
        }
        assert(f.width_m==width&&back[0]>=width&&back[0]<width+5);
    }
    map_bank bank;map_bank_init(&bank,malloc);map_grid_key key={.width=150};uint8_t *large=calloc(1,200000);assert(large);
    for(unsigned i=0;i<100;i++){key.x=i;assert(map_bank_put(&bank,&key,large,200000,i));assert(bank.bytes<=MAP_BANK_BYTES);}
    map_bank_clear(&bank);free(large);free(back);
    printf("Complete preview expansion, guard bytes, three-scale compressed reuse without BLE and bank memory cap passed (%u bounded UI work calls)\n",calls_total);
}
