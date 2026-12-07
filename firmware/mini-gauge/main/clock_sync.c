#include "clock_sync.h"
#include "esp_timer.h"
#include <stdatomic.h>
#include <stdint.h>

static atomic_int_fast64_t local_epoch_offset = ATOMIC_VAR_INIT(INT64_MIN);

bool clock_sync_receive_at(const uint8_t *packet, size_t length, int64_t uptime_ms)
{
    if(!packet || length != CLOCK_SYNC_PACKET_BYTES || packet[0] != 82 ||
       packet[1] != CLOCK_SYNC_COMMAND || packet[2] != 1 || uptime_ms < 0) return false;
    uint8_t check=0;
    for(size_t i=0;i<CLOCK_SYNC_PACKET_BYTES-1;i++)check^=packet[i];
    if(check != packet[CLOCK_SYNC_PACKET_BYTES-1])return false;
    uint32_t epoch=(uint32_t)packet[3] | (uint32_t)packet[4]<<8 |
                   (uint32_t)packet[5]<<16 | (uint32_t)packet[6]<<24;
    int16_t zone=(int16_t)((uint16_t)packet[7] | (uint16_t)packet[8]<<8);
    if(epoch < 1577836800U || epoch > 4102444800U || zone < -720 || zone > 840)return false;
    atomic_store(&local_epoch_offset,(int64_t)epoch+(int64_t)zone*60-uptime_ms/1000);
    return true;
}

bool clock_sync_local_seconds_at(int64_t uptime_ms, int64_t *seconds)
{
    if(!seconds || uptime_ms < 0)return false;
    int64_t offset=atomic_load(&local_epoch_offset);
    if(offset==INT64_MIN)return false;
    *seconds=offset+uptime_ms/1000;
    return true;
}

bool clock_sync_receive(const uint8_t *packet, size_t length)
{return clock_sync_receive_at(packet,length,esp_timer_get_time()/1000);}

bool clock_sync_local_seconds(int64_t *seconds)
{return clock_sync_local_seconds_at(esp_timer_get_time()/1000,seconds);}
