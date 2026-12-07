#include "map_gzip.h"
#include "zlib.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
int main(void){const char text[]="real map bytes";uint8_t zipped[128];z_stream s={0};
 assert(deflateInit2(&s,Z_DEFAULT_COMPRESSION,Z_DEFLATED,16+MAX_WBITS,8,Z_DEFAULT_STRATEGY)==Z_OK);
 s.next_in=(Bytef*)text;s.avail_in=sizeof(text);s.next_out=zipped;s.avail_out=sizeof(zipped);
 assert(deflate(&s,Z_FINISH)==Z_STREAM_END);size_t n=s.total_out;deflateEnd(&s);
 size_t out;uint8_t*p=map_gzip_decode(zipped,n,128,&out);assert(p&&out==sizeof(text)&&!memcmp(p,text,out));free(p);
 assert(!map_gzip_decode(zipped,n,4,&out));assert(!map_gzip_decode(zipped,n-1,128,&out));
 zipped[n-8]^=1;assert(!map_gzip_decode(zipped,n,128,&out));
 puts("Bounded gzip decode, CRC, size and truncation checks passed");return 0;}
