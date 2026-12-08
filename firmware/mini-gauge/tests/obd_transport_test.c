#define _POSIX_C_SOURCE 200809L
#include "obd_transport.h"
#include "cx_ble.h"
#include "esp_timer.h"
#include <assert.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
static atomic_int writes, aborts, streaming, fail_write, no_reply;
static atomic_int speed_writes,rpm_writes,other_metric_writes;
static atomic_bool pause_on_speed;
static atomic_int missing_searches,unselected_replies,automatic_searches;
static atomic_bool kline;
static atomic_llong last_kline_write;
void test_advance_clock(int64_t us);
static void pause_ms(int ms){struct timespec t={ms/1000,(ms%1000)*1000000L};nanosleep(&t,NULL);}
void cx_ble_abort(uint16_t h){(void)h;atomic_fetch_add(&aborts,1);}
void cx_ble_mark_streaming(uint16_t h){(void)h;atomic_store(&streaming,1);}
bool cx_ble_write_command(uint16_t conn,uint16_t handle,const uint8_t *data,size_t len)
{
 (void)handle;char cmd[12]={0};assert(len<sizeof cmd);memcpy(cmd,data,len);atomic_fetch_add(&writes,1);
 if(atomic_load(&kline)&&(!strcmp(cmd,"010C\r")||!strcmp(cmd,"010D\r")||!strcmp(cmd,"0105\r"))){
  int64_t now=esp_timer_get_time()/1000;
  int64_t previous=atomic_exchange(&last_kline_write,now);
  assert(!previous||now-previous>=200);
 }
 if(!strcmp(cmd,"010D\r")){
  atomic_fetch_add(&speed_writes,1);
  if(atomic_exchange(&pause_on_speed,false))obd_transport_set_mode(OBD_POLL_PAUSED);
 }
 else if(!strcmp(cmd,"010C\r"))atomic_fetch_add(&rpm_writes,1);
 else if(cmd[0]=='0'&&cmd[1]=='1'&&strcmp(cmd,"0100\r")&&strcmp(cmd,"0120\r")&&strcmp(cmd,"0140\r"))atomic_fetch_add(&other_metric_writes,1);
 if (atomic_load(&fail_write)) { obd_transport_ack(conn,7); return true; }
 if (atomic_load(&no_reply)) { obd_transport_ack(conn,0); return true; }
 const char *response;
 if (!strcmp(cmd,"ATSP0\r")){atomic_fetch_add(&automatic_searches,1);response="OK\r>";}
 else if (!strcmp(cmd,"0100\r")) response=atomic_load(&missing_searches)?"NO DATA\r>":
     atomic_load(&kline)?"BUS INIT: OK\r48 6B 12 41 00 08 18 00 00 26\r>":"SEARCHING...\r7E8 06 41 00 BE 3F A8 13\r>";
 else if (!strcmp(cmd,"ATDPN\r")){
  if(atomic_load(&missing_searches)){atomic_fetch_sub(&missing_searches,1);atomic_fetch_add(&unselected_replies,1);response="0\r>";}
  else response=atomic_load(&kline)?"A3\r>":"A6\r>";
 }
 else if (!strcmp(cmd,"0120\r")) response="7E8 06 41 20 A0 07 B0 11\r>";
 else if (!strcmp(cmd,"0140\r")) response="7E8 06 41 40 FE D0 84 10\r>";
 else if (!strcmp(cmd,"010C\r")) response=atomic_load(&kline)?"48 6B 12 41 0C 1A F8 24\r>":"7E8 04 41 0C 1A F8\r>";
 else if (!strcmp(cmd,"010D\r")) response=atomic_load(&kline)?"48 6B 12 41 0D 2A 3D\r>":"7E8 03 41 0D 00\r>";
 else if (!strcmp(cmd,"0105\r")) response=atomic_load(&kline)?"48 6B 12 41 05 7D 88\r>":"7E8 03 41 05 7D\r>";
 else if (!strncmp(cmd,"AT",2)) response="OK\r>";
 else response="NO DATA\r>";
 size_t n=strlen(response), half=n/2;
 /* Exercise fragments and a response arriving before the write acknowledgement. */
 obd_transport_notify(conn,(const uint8_t*)response,half);
 obd_transport_notify(conn,(const uint8_t*)response+half,n-half);
 obd_transport_ack(conn,0);
 return true;
}
int main(void)
{
 assert(obd_transport_init());obd_transport_connected(1,2);
 obd_transport_notify(1,(const uint8_t *)">",1);pause_ms(150);assert(atomic_load(&writes)==0 && !atomic_load(&aborts));
 obd_transport_set_mode(OBD_POLL_HOME);telemetry values;bool got=false;
 for(int i=0;i<150;i++){pause_ms(10);if(obd_transport_snapshot(&values)&&values.samples[METRIC_SPEED].valid){got=true;break;}}
 assert(got&&atomic_load(&streaming)&&atomic_load(&speed_writes)==1);
 assert(!values.samples[METRIC_RPM].valid&&!atomic_load(&other_metric_writes));
 pause_ms(250);assert(!atomic_load(&rpm_writes));
 for(int i=0;i<150&&!atomic_load(&rpm_writes);i++)pause_ms(10);
 assert(atomic_load(&rpm_writes)==1&&!atomic_load(&other_metric_writes));
 atomic_store(&pause_on_speed,true);
 for(int i=0;i<150&&obd_transport_mode()!=OBD_POLL_PAUSED;i++)pause_ms(10);
 assert(obd_transport_mode()==OBD_POLL_PAUSED);
 int paused_writes=atomic_load(&writes);
 int setup_before=atomic_load(&automatic_searches);
 assert(obd_transport_snapshot(&values));int64_t previous_speed=values.samples[METRIC_SPEED].timestamp_ms;
 test_advance_clock(3000000);pause_ms(250);
 assert(atomic_load(&writes)==paused_writes&&!atomic_load(&aborts));
 assert(obd_transport_snapshot(&values)&&values.samples[METRIC_SPEED].timestamp_ms>=previous_speed);
 obd_transport_set_mode(OBD_POLL_SPEED);
 int speed_before=atomic_load(&speed_writes);
 /* Background polling sends one request a second: step the clock. */
 for(int i=0;i<150&&atomic_load(&speed_writes)<speed_before+3;i++){test_advance_clock(1000000);pause_ms(10);}
 assert(atomic_load(&speed_writes)>=speed_before+3&&atomic_load(&automatic_searches)==setup_before);
 /* The background rotation also asks for the fuel-log PIDs (MAP first). */
 for(int i=0;i<150&&!atomic_load(&other_metric_writes);i++){test_advance_clock(1000000);pause_ms(10);}
 assert(atomic_load(&other_metric_writes)&&!atomic_load(&aborts));
 obd_transport_set_polling(true);got=false;
 for(int i=0;i<150;i++){pause_ms(10);if(obd_transport_snapshot(&values) && values.samples[METRIC_COOLANT].valid){got=true;break;}}
 assert(got && atomic_load(&streaming));assert(values.samples[METRIC_RPM].value==1726);
 assert(values.samples[METRIC_SPEED].valid && values.samples[METRIC_SPEED].value==0);
 assert(values.samples[METRIC_COOLANT].value==85 && !atomic_load(&aborts));
 /* Every speed reading is kept in order for timed runs. */
 {uint32_t cursor=0;obd_speed_sample run[OBD_SPEED_HISTORY];bool lost;
  unsigned n=obd_transport_speed_samples(&cursor,run,OBD_SPEED_HISTORY,&lost);
  assert(n>=3&&cursor==run[n-1].seq+1&&run[n-1].kmh==0);
  for(unsigned i=1;i<n;i++)assert(run[i].seq==run[i-1].seq+1&&run[i].t_ms>=run[i-1].t_ms);
  assert(obd_transport_speed_samples(&cursor,run,OBD_SPEED_HISTORY,&lost)==0&&!lost);
  uint32_t stale=cursor-OBD_SPEED_HISTORY-5;
  assert(obd_transport_speed_samples(&stale,run,OBD_SPEED_HISTORY,&lost)<=OBD_SPEED_HISTORY&&lost);}
 obd_transport_set_polling(false);obd_transport_disconnected(1);pause_ms(200);
 assert(obd_transport_snapshot(&values));assert(!values.samples[METRIC_SPEED].valid);
 int search_aborts=atomic_load(&aborts);
 /* Retry the vehicle search on the same BLE link, with no writes during
  * either two-second backoff and no false stale telemetry. */
 atomic_store(&missing_searches,2);atomic_store(&unselected_replies,0);
 atomic_store(&automatic_searches,0);atomic_store(&streaming,0);
 obd_transport_set_polling(true);obd_transport_connected(7,8);
 for(int attempt=1;attempt<=2;attempt++){
  for(int i=0;i<200&&atomic_load(&unselected_replies)<attempt;i++)pause_ms(10);
  assert(atomic_load(&unselected_replies)==attempt);pause_ms(50);
  int paused_writes=atomic_load(&writes);pause_ms(100);assert(atomic_load(&writes)==paused_writes);
  assert(atomic_load(&aborts)==search_aborts&&!atomic_load(&streaming));
  assert(obd_transport_snapshot(&values)&&!values.samples[METRIC_SPEED].valid);
  test_advance_clock(2100000);
 }
 for(int i=0;i<200&&!atomic_load(&streaming);i++)pause_ms(10);
 assert(atomic_load(&streaming)&&atomic_load(&automatic_searches)==3&&atomic_load(&aborts)==search_aborts);
 obd_transport_set_polling(false);obd_transport_disconnected(7);pause_ms(200);
 int kline_aborts=atomic_load(&aborts);
 atomic_store(&kline,true);atomic_store(&streaming,0);
 obd_transport_set_polling(true);obd_transport_connected(9,10);
 got=false;
 for(int i=0;i<200;i++){pause_ms(10);if(obd_transport_snapshot(&values)&&values.samples[METRIC_COOLANT].valid){got=true;break;}}
 assert(got&&atomic_load(&streaming)&&atomic_load(&aborts)==kline_aborts);
 assert(values.samples[METRIC_RPM].valid&&values.samples[METRIC_RPM].value==1726);
 assert(values.samples[METRIC_SPEED].valid&&values.samples[METRIC_SPEED].value==42);
 assert(values.samples[METRIC_COOLANT].value==85);
 obd_transport_set_polling(false);obd_transport_disconnected(9);pause_ms(200);
 atomic_store(&kline,false);
 int ack_aborts=atomic_load(&aborts);
 atomic_store(&fail_write,1);obd_transport_set_polling(true);obd_transport_connected(3,4);
 for(int i=0;i<100 && atomic_load(&aborts)==ack_aborts;i++)pause_ms(10);
 assert(atomic_load(&aborts)>ack_aborts);assert(obd_transport_snapshot(&values));assert(!values.samples[METRIC_SPEED].valid);
 int previous_aborts=atomic_load(&aborts), previous_writes=atomic_load(&writes);
 atomic_store(&fail_write,0);atomic_store(&no_reply,1);obd_transport_connected(5,6);
 for(int i=0;i<100 && atomic_load(&writes)==previous_writes;i++)pause_ms(10);
 assert(atomic_load(&writes)>previous_writes);test_advance_clock(31000000);
 for(int i=0;i<100 && atomic_load(&aborts)==previous_aborts;i++)pause_ms(10);
 assert(atomic_load(&aborts)>previous_aborts);assert(obd_transport_snapshot(&values));assert(!values.samples[METRIC_SPEED].valid);
 puts("OBD transport mock checks passed");return 0;
}
