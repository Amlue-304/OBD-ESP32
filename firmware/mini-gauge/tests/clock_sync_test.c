#include <stdint.h>
static int64_t fake_ms;
int64_t esp_timer_get_time(void){return fake_ms*1000;}
#include "../main/clock_sync.c"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    int64_t seconds=0;
    assert(!clock_sync_local_seconds_at(0,&seconds));
    uint8_t packet[CLOCK_SYNC_PACKET_BYTES]={82,CLOCK_SYNC_COMMAND,1,0,0,0,0,0,0,0};
    uint32_t epoch=1794339000U;
    for(int i=0;i<4;i++)packet[3+i]=(uint8_t)(epoch>>(i*8));
    packet[7]=0x1c;packet[8]=0x02; /* Japan, UTC+09:00. */
    for(int i=0;i<9;i++)packet[9]^=packet[i];
    assert(clock_sync_receive_at(packet,sizeof packet,5000));
    assert(clock_sync_local_seconds_at(65000,&seconds));
    assert(seconds==(int64_t)epoch+540*60+60);
    packet[7]^=1;
    assert(!clock_sync_receive_at(packet,sizeof packet,70000));
    assert(clock_sync_local_seconds_at(70000,&seconds));
    assert(seconds==(int64_t)epoch+540*60+65);
    puts("Phone clock packet validation, UTC offset and monotonic continuation passed");
    return 0;
}
