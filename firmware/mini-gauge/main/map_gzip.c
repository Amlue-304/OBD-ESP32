#include "map_gzip.h"
#include <stdlib.h>
#include <limits.h>
#include "zlib.h"
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#define MAP_ALLOC(n) heap_caps_malloc(n,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)
#else
#define MAP_ALLOC(n) malloc(n)
#endif
uint8_t *map_gzip_decode(const uint8_t *data,size_t length,size_t limit,size_t *out_length)
{
    if(!out_length)return NULL;
    *out_length=0;
    if(!data||length<18||length>UINT_MAX)return NULL;
    const uint8_t *tail=data+length-4;
    uint32_t size=(uint32_t)tail[0]|((uint32_t)tail[1]<<8)|((uint32_t)tail[2]<<16)|((uint32_t)tail[3]<<24);
    if(!size||size>limit||size==UINT_MAX)return NULL;
    uint8_t *out=MAP_ALLOC((size_t)size+1);if(!out)return NULL;
    z_stream stream={0};stream.next_in=(Bytef*)data;stream.avail_in=(uInt)length;
    stream.next_out=out;stream.avail_out=size+1;
    if(inflateInit2(&stream,16+MAX_WBITS)!=Z_OK){free(out);return NULL;}
    int rc=inflate(&stream,Z_FINISH);
    int ok=rc==Z_STREAM_END&&stream.total_out==size&&stream.total_in==length;
    inflateEnd(&stream);
    if(!ok){free(out);return NULL;}
    out[size]=0;*out_length=size;return out;
}
