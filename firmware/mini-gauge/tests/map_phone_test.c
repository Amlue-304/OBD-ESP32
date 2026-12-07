#include "map_phone.h"
#include "map_scale.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
static uint8_t status[32];
static uint32_t get32(const uint8_t *p){return p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static void put32(uint8_t *p,uint32_t x){for(unsigned i=0;i<4;i++)p[i]=x>>(8*i);}
static bool enable(bool yes){uint8_t p[]={82,0,yes};return map_phone_receive(p,sizeof p,1000);}
static bool begin_generation(uint32_t id,const uint8_t *data,size_t length,int64_t now,uint32_t generation)
{
    uint8_t p[32]={82,1};put32(p+4,id);put32(p+8,356812360);put32(p+12,1397671250);
    p[16]=status[4];p[17]=status[5];p[18]=status[6];put32(p+20,length);put32(p+24,crc32(0,data,(uInt)length));put32(p+28,generation);
    return map_phone_receive(p,sizeof p,now);
}
static bool begin(uint32_t id,const uint8_t *data,size_t length,int64_t now)
{map_phone_status(status,now);return begin_generation(id,data,length,now,get32(status+28));}
static bool commit(uint32_t id){uint8_t p[6]={82,3};put32(p+2,id);return map_phone_receive(p,sizeof p,1100);}
static void upload(uint32_t id,const uint8_t *data,size_t length)
{
    for(size_t offset=0;offset<length;){
        uint8_t p[182]={82,2};size_t n=length-offset;if(n>sizeof(p)-10)n=sizeof(p)-10;
        put32(p+2,id);put32(p+6,offset);memcpy(p+10,data+offset,n);assert(map_phone_receive(p,n+10,1050));offset+=n;
    }
}
int main(int argc,char **argv)
{
    assert(map_phone_init());map_phone_demand(150,0,356812360,1397671250);assert(!map_phone_active());
    size_t pixels=MAP_CACHE_PIXELS*MAP_CACHE_PIXELS,bytes=pixels*2;
    uint16_t *raw=malloc(bytes+2),*back=malloc(bytes),*front=malloc(bytes);assert(raw&&back&&front);
    for(size_t i=0;i<pixels;i++)raw[i]=(i/640/20+i%640/30)%5*0x317;
    raw[pixels]=0x1234;memset(front,0xa5,bytes);
    uint8_t *packed=malloc(MAP_PHONE_LIMIT);assert(packed);uLongf length=MAP_PHONE_LIMIT;
    assert(compress2(packed,&length,(const Bytef *)raw,bytes,3)==Z_OK);
    assert(!begin(1,packed,length,1000));assert(enable(true));assert(map_phone_active());
    assert(begin(1,packed,length,1000));assert(!commit(1));
    uint8_t invalid[11]={82,2};put32(invalid+2,1);put32(invalid+6,1);assert(!map_phone_receive(invalid,sizeof invalid,1050));
    upload(1,packed,length);assert(commit(1));map_phone_frame frame;unsigned steps=0;
    while(!map_phone_step(back,pixels,&frame,1100)&&++steps<1000){}
    assert(steps<1000&&frame.id==1&&!memcmp(back,raw,bytes));
    for(size_t i=0;i<pixels;i++)assert(front[i]==0xa5a5);
    map_phone_status(status,1100);assert(status[7]==0&&get32(status+8)==1);
    assert(begin(2,packed,length,1000));upload(2,packed,length);assert(commit(2));
    assert(!map_phone_step(back,pixels,&frame,1100));map_phone_disconnect();
    assert(!map_phone_step(back,pixels,&frame,1100));assert(map_phone_active());
    assert(begin(3,packed,length,1000));map_phone_status(status,16001);assert(status[7]==4);assert(!commit(3));
    assert(begin(4,packed,length,1000));upload(4,packed,length);map_phone_demand(400,1,356812360,1397671250);assert(!commit(4));
    /* A valid compressed stream with the wrong output length or extra trailing
     * bytes must never publish a front image, even when its CRC matches. */
    for(int delta=-2;delta<=2;delta+=4){
        uLongf n=MAP_PHONE_LIMIT;assert(compress2(packed,&n,(Bytef *)raw,bytes+delta,3)==Z_OK);
        assert(begin(5,packed,n,1000));upload(5,packed,n);assert(commit(5));
        for(unsigned i=0;i<1000;i++)assert(!map_phone_step(back,pixels,&frame,1100));
        map_phone_status(status,1100);assert(status[7]==4);
    }
    uLongf n=MAP_PHONE_LIMIT;assert(compress2(packed,&n,(Bytef *)raw,bytes,3)==Z_OK);packed[n++]=0x42;
    assert(begin(6,packed,n,1000));upload(6,packed,n);assert(commit(6));
    for(unsigned i=0;i<1000;i++)assert(!map_phone_step(back,pixels,&frame,1100));
    map_phone_status(status,1100);assert(status[7]==4);
    /* Indexed flat-colour map: validate in-place backwards expansion and
     * reject an out-of-palette index before publishing. */
    uint8_t *indices=malloc(pixels);assert(indices);
    for(unsigned i=0;i<5;i++){packed[4+2*i]=(i*0x317)&255;packed[5+2*i]=(i*0x317)>>8;}
    for(size_t i=0;i<pixels;i++)indices[i]=(i/640/20+i%640/30)%5;
    for(unsigned malformed=0;malformed<2;malformed++){
        if(malformed)indices[pixels-1]=250;
        packed[0]='I';packed[1]='P';packed[2]=1;packed[3]=4;uLongf encoded=MAP_PHONE_LIMIT-14;
        assert(compress2(packed+14,&encoded,indices,pixels,3)==Z_OK);encoded+=14;
        assert(begin(7+malformed,packed,encoded,1000));upload(7+malformed,packed,encoded);assert(commit(7+malformed));
        bool ready=false;for(unsigned i=0;i<1000&&!ready;i++)ready=map_phone_step(back,pixels,&frame,1100);
        assert(ready==!malformed);if(ready)assert(!memcmp(raw,back,bytes));
    }
    free(indices);
    n=MAP_PHONE_LIMIT;assert(compress2(packed,&n,(Bytef *)raw,bytes,3)==Z_OK);
    assert(begin(9,packed,n,1000));upload(9,packed,n);assert(commit(9));
    assert(!map_phone_step(NULL,pixels,&frame,1100));map_phone_status(status,1100);assert(status[7]==4);
    assert(enable(false));assert(!map_phone_active());
    if(argc>1){
        /* Actual Swift-generated packets, not a separately implemented sender. */
        FILE *f=fopen(argv[1],"rb");assert(f);uint8_t p[512];unsigned count=0;
        assert(enable(true));map_phone_demand(150,0,356812360,1397671250);map_phone_status(status,1100);
        uint32_t wanted_generation=get32(status+28);
        for(;;){int lo=fgetc(f),hi=fgetc(f);if(lo<0||hi<0)break;size_t size=lo|(hi<<8);assert(size<=sizeof p&&fread(p,1,size,f)==size);
            if(p[1]==1)put32(p+28,wanted_generation);assert(map_phone_receive(p,size,1100));count++;}
        fclose(f);steps=0;while(!map_phone_step(back,pixels,&frame,1100)&&++steps<1000){}
        assert(steps<1000&&count>2);puts("Swift packet -> C receiver -> complete bitmap: passed");
        if(argc>2){
            FILE *preview=fopen(argv[2],"wb");assert(preview);fprintf(preview,"P6\n466 466\n255\n");
            for(unsigned y=87;y<553;y++)for(unsigned x=87;x<553;x++){
                uint16_t p=back[y*640+x];uint8_t rgb[]={(p>>11)*255/31,((p>>5)&63)*255/63,(p&31)*255/31};fwrite(rgb,1,3,preview);
            }
            fclose(preview);
        }
    }
    /* Local radar is an explicit capability, never a fictitious cache hit.
     * Entering it cancels stale payloads and rejects further map headers. */
    map_phone_demand(150,0,356812360,1397671250);
    uint8_t probe[]={82,7};assert(map_phone_receive(probe,sizeof probe,2000));
    unsigned selected=99;
    uint8_t style_command[]={82,8,1},invalid_style[]={82,8,5};
    map_phone_status(status,2000);assert(get32(status+16)&MAP_PHONE_CAP_STYLE_CONTROL);
    assert(!map_phone_receive(invalid_style,sizeof invalid_style,2000));
    assert(!map_phone_receive(style_command,2,2000));
    assert(map_phone_receive(style_command,sizeof style_command,2000));
    map_phone_status(status,2000);assert(status[6]==0); /* Receipt does not run UI work. */
    style_command[2]=0;assert(map_phone_receive(style_command,sizeof style_command,2000));
    assert(!map_phone_take_theme(NULL)&&map_phone_take_theme(&selected)&&selected==0);
    assert(!map_phone_take_theme(&selected));
    for(unsigned skin=2;skin<5;skin++){
        style_command[2]=skin;assert(map_phone_receive(style_command,sizeof style_command,2000));
        assert(map_phone_take_theme(&selected)&&selected==skin);
    }
    style_command[2]=1;assert(map_phone_receive(style_command,sizeof style_command,2000));
    uint8_t demo_command[]={82,12,1};unsigned demo_mode=99;
    map_phone_status(status,2000);assert(get32(status+16)&MAP_PHONE_CAP_DEMO_CONTROL);
    assert(!map_phone_receive(demo_command,2,2000));
    demo_command[2]=3;assert(!map_phone_receive(demo_command,sizeof demo_command,2000));
    demo_command[2]=1;assert(map_phone_receive(demo_command,sizeof demo_command,2000));
    map_phone_status(status,2000);assert(!(get32(status+16)&MAP_PHONE_DEMO_ACTIVE));
    assert(map_phone_take_demo(&demo_mode)&&demo_mode==1);
    assert(!map_phone_take_demo(&demo_mode));
    map_phone_set_demo_state(true,false);map_phone_status(status,2000);
    assert(get32(status+16)&MAP_PHONE_DEMO_ACTIVE);
    assert(!begin(90,packed,n,2000)); /* Demo does not accept live map payloads. */
    map_phone_set_demo_state(true,true);map_phone_status(status,2000);
    assert(get32(status+16)&MAP_PHONE_DEMO_PAUSED);
    map_phone_set_demo_state(false,false);map_phone_status(status,2000);
    assert(!(get32(status+16)&(MAP_PHONE_DEMO_ACTIVE|MAP_PHONE_DEMO_PAUSED)));
    demo_command[2]=2;assert(map_phone_receive(demo_command,sizeof demo_command,2000));
    map_phone_disconnect();assert(!map_phone_take_theme(&selected));
    assert(!map_phone_take_demo(&demo_mode));
    assert(!map_phone_receive(style_command,sizeof style_command,2000));
    assert(!map_phone_receive(demo_command,sizeof demo_command,2000));
    assert(map_phone_receive(probe,sizeof probe,2000));
    puts("Style control: validation, UI mailbox, latest selection, capability and disconnect passed");
    map_phone_demand(400,1,356812360,1397671250);assert(enable(true));
    map_phone_status(status,2000);uint32_t generation_before=get32(status+28);
    assert(begin(87,packed,n,2000));map_phone_status(status,2000);assert(status[7]==1);
    map_phone_local_radar(true);map_phone_status(status,2000);
    assert(status[2]==2&&status[7]==0&&(get32(status+16)&16)&&!(get32(status+16)&12));
    assert(get32(status+28)!=generation_before&&!begin(88,packed,n,2000));
    assert(!map_phone_step(back,pixels,&frame,2000)&&!map_phone_mosaic(back,&frame,0,0));
    map_phone_local_radar(false);map_phone_status(status,2000);assert(!(get32(status+16)&16));
    assert(begin(89,packed,n,2000));
    puts("Phone radar capability: local display, cancelled transfer, no false coverage and map resume passed");
    map_phone_status(status,2000);generation_before=get32(status+28);
    map_phone_surface_only(true);
    assert(!begin_generation(90,packed,n,2000,generation_before)); /* The previous demand cannot start a stale upload. */
    map_phone_status(status,2000);
    assert(status[7]==0&&(get32(status+16)&MAP_PHONE_SURFACE_ONLY)&&get32(status+28)!=generation_before);
    assert(begin(91,packed,n,2000));
    map_phone_surface_only(true);map_phone_status(status,2000);assert(status[7]==1);
    map_phone_surface_only(false);map_phone_status(status,2000);
    assert(status[7]==0&&!(get32(status+16)&MAP_PHONE_SURFACE_ONLY));
    puts("Surface mode: generation change, old upload cancellation, idempotence and normal mode restore passed");
    assert(begin(92,packed,n,2000));
    map_phone_set_page_open(false);map_phone_status(status,2000);
    assert(status[7]==0&&(get32(status+16)&MAP_PHONE_MAP_PAGE_CLOSED)&&!map_phone_active());
    assert(!begin(93,packed,n,2000));
    map_phone_set_page_open(true);map_phone_status(status,2000);
    assert(!(get32(status+16)&MAP_PHONE_MAP_PAGE_CLOSED)&&map_phone_active());
    assert(begin(94,packed,n,2000));
    puts("Map page: closes the current transfer, rejects uploads on Home and resumes on return");
    free(raw);free(back);free(front);free(packed);assert(enable(false));
    puts("Phone-map bounds, ordering, CRC, exact inflate length, atomic front, cancel, timeout and generation checks passed");
}
