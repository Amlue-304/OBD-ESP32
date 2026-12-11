#include "obd_session.h"
#include "obd.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static void run(obd_session *s, telemetry *t, const char *cmd, const char *response) {
 const char *actual=obd_session_next(s); assert(actual && !strcmp(actual,cmd));
 assert(obd_session_next(s)==NULL); assert(obd_session_reply(s,response,t,1000));
}
static void run_mode(obd_session *s, telemetry *t, obd_poll_mode mode,
                     const char *cmd, const char *response) {
 const char *actual=obd_session_next_for_mode(s,mode);assert(actual&&!strcmp(actual,cmd));
 assert(obd_session_next_for_mode(s,mode)==NULL);assert(obd_session_reply(s,response,t,1000));
}
static void start_kline(obd_session *s, telemetry *t, const char *support, const char *protocol)
{
    obd_session_start(s);
    telemetry_clear(t);
    for (int i = 0; i < 6; i++) {
        assert(obd_session_next(s));
        assert(obd_session_reply(s, "OK\r>", t, 0));
    }
    run(s, t, "0100", support);
    run(s, t, "ATDPN", protocol);
}

static void test_kline(void)
{
    obd_session s;
    telemetry t;
    start_kline(&s, &t, "BUS INIT: OK\r48 6B 12 41 00 00 18 00 01 1F\r>", "ATDPN\rA3\r>");
    assert(s.protocol == OBD_PROTOCOL_ISO9141 && s.ecu_count == 1 && s.ecus[0].address == 0x12);
    run(&s, &t, "0120", "48 6B 12 41 20 00 00 20 01 47\r>");
    run(&s, &t, "0140", "48 6B 12 41 40 04 00 00 00 4A\r>");
    run(&s, &t, "010C", "48 6B 13 41 0C 00 00 13\r48 6B 12 41 0C 1A F8 24\r>");
    run(&s, &t, "010D", "48 6B 12 41 0D 00 13\r>");
    assert(t.samples[METRIC_RPM].valid && t.samples[METRIC_RPM].value == 1726);
    assert(t.samples[METRIC_SPEED].valid && t.samples[METRIC_SPEED].value == 0);
    for (int i = 0; i < 17 && !t.samples[METRIC_AMBIENT_TEMP].valid; i++) {
        const char *cmd = obd_session_next(&s);
        assert(cmd);
        const char *reply = strcmp(cmd, "0146") == 0 ? "48 6B 12 41 46 3A 86\r>" : "NO DATA\r>";
        assert(obd_session_reply(&s, reply, &t, 1500));
    }
    assert(t.samples[METRIC_AMBIENT_TEMP].valid && t.samples[METRIC_AMBIENT_TEMP].value == 18);

    start_kline(&s, &t, "86 F1 12 41 00 00 10 00 00 DA\r>", "A4\r>");
    assert(s.protocol == OBD_PROTOCOL_KWP_SLOW);
    run_mode(&s, &t, OBD_POLL_HOME, "010C", "84 F1 12 41 0C 1A F8 E6\r>");
    /* Only RPM is supported here: every background slot falls through to it. */
    run_mode(&s, &t, OBD_POLL_SPEED, "010C", "84 F1 12 41 0C 1A F8 E6\r>");
    assert(obd_session_active(&s));
    assert(!s.failed && t.samples[METRIC_RPM].value == 1726);

    start_kline(&s, &t, "80 F1 12 06 41 00 00 10 00 00 DA\r>", "5\r>");
    assert(s.protocol == OBD_PROTOCOL_KWP_FAST);
    run(&s, &t, "010C", "80 F1 12 04 41 0C 1A F8 E6\r>");
    assert(t.samples[METRIC_RPM].valid && t.samples[METRIC_RPM].value == 1726);

    start_kline(&s, &t, "48 6B 12 41 00 00 18 00 01 1F\r>", "A5\r>");
    assert(!obd_session_active(&s) && s.search_attempts == 2);
    assert(obd_session_delay_ms(&s, 1000) == 2000);
}
int main(void) {
 obd_session s; telemetry t; telemetry_clear(&t); obd_session_start(&s);
 run(&s,&t,"ATD","ATD\rOK\r>");run(&s,&t,"ATE0","ATE0\rOK\r>"); run(&s,&t,"ATL0","OK\r>"); run(&s,&t,"ATS1","OK\r>");
 run(&s,&t,"ATH1","OK\r>"); run(&s,&t,"ATSP0","OK\r>");
 run(&s,&t,"0100","SEARCHING...\r7E8 06 41 00 BE 3F A8 13\r7E9 06 41 00 98 18 80 01\r>");
 run(&s,&t,"ATDPN","A6\r>"); run(&s,&t,"0120","7E8 06 41 20 A0 07 B0 11\r>");
 run(&s,&t,"0140","7E8 06 41 40 FE D0 84 10\r>");
 assert(obd_session_active(&s)); run(&s,&t,"010C","7E8 04 41 0C 00 00\r>");
 assert(t.samples[METRIC_RPM].valid && t.samples[METRIC_RPM].value==0);
 run(&s,&t,"010D","7E8 03 41 0D 2A\r>"); assert(t.samples[METRIC_SPEED].value==42);
 run(&s,&t,"010C","NO DATA\r>"); assert(t.samples[METRIC_RPM].timestamp_ms==1000);
 /* Replay the recorded ambient response through normal full polling. */
 for (int i=0; i<32 && !t.samples[METRIC_AMBIENT_TEMP].valid; i++) {
  const char *command=obd_session_next(&s);
  assert(command);
  const char *reply=!strcmp(command,"0146") ? "7E8 03 41 46 3A\r>" : "NO DATA\r>";
  assert(obd_session_reply(&s,reply,&t,1250));
 }
 assert(t.samples[METRIC_AMBIENT_TEMP].valid && t.samples[METRIC_AMBIENT_TEMP].value==18);
 assert(t.samples[METRIC_AMBIENT_TEMP].timestamp_ms==1250);
 s.cursor=0;
 run_mode(&s,&t,OBD_POLL_HOME,"010D","7E8 03 41 0D 2A\r>");
 run_mode(&s,&t,OBD_POLL_HOME,"010C","7E8 04 41 0C 00 00\r>");
 run_mode(&s,&t,OBD_POLL_HOME,"010D","7E8 03 41 0D 2A\r>");
 /* Background polling also feeds the fuel log: MAP, fuel level and IAT. */
 static const char *const background[]={"010D","010C","010D","010B","010D","010C","010D","012F",
   "010D","010C","010D","010B","010D","010C","010D","010F","010D"};
 s.cursor=0;
 for(unsigned i=0;i<sizeof(background)/sizeof(background[0]);i++)run_mode(&s,&t,OBD_POLL_SPEED,background[i],"NO DATA\r>");
 assert(obd_session_next_for_mode(&s,OBD_POLL_OFF)==NULL&&!s.failed);
 /* The visible page gets two of every three requests; the rest rotate. */
 static const char *const rpm_page[]={"010C","010C","010D","010C","010C","0105","010C","010C","015C"};
 obd_session_set_focus(&s,OBD_FOCUS(METRIC_RPM));s.cursor=0;
 for(unsigned i=0;i<sizeof(rpm_page)/sizeof(rpm_page[0]);i++)run_mode(&s,&t,OBD_POLL_FULL,rpm_page[i],"NO DATA\r>");
 static const char *const temp_page[]={"0105","015C","010C","0105","015C","010D","0105"};
 obd_session_set_focus(&s,OBD_FOCUS(METRIC_COOLANT)|OBD_FOCUS(METRIC_OIL));s.cursor=0;
 for(unsigned i=0;i<sizeof(temp_page)/sizeof(temp_page[0]);i++)run_mode(&s,&t,OBD_POLL_FULL,temp_page[i],"NO DATA\r>");
 /* No polled PID behind the focus: every slot falls back to the rotation. */
 static const char *const none_page[]={"010C","010D","0105","015C"};
 obd_session_set_focus(&s,OBD_FOCUS(METRIC_BOOST));s.cursor=0;
 for(unsigned i=0;i<sizeof(none_page)/sizeof(none_page[0]);i++)run_mode(&s,&t,OBD_POLL_FULL,none_page[i],"NO DATA\r>");
 /* Timed runs ask only for the focused PID, with no rotation slot. */
 obd_session_set_focus(&s,OBD_FOCUS(METRIC_SPEED)|OBD_FOCUS_ONLY);s.cursor=0;
 for(int i=0;i<6;i++)run_mode(&s,&t,OBD_POLL_FULL,"010D","NO DATA\r>");
 obd_session_set_focus(&s,OBD_FOCUS(METRIC_MANIFOLD));
 run_mode(&s,&t,OBD_POLL_FULL,"010B","7E8 03 41 0B 96\r>");
 run_mode(&s,&t,OBD_POLL_FULL,"010B","7E8 03 41 0B C8\r>");
 double high; assert(telemetry_extremes(&t,METRIC_MANIFOLD,NULL,&high)&&high==200);
 obd_session_set_focus(&s,0);
 double value; assert(!telemetry_get(&t, METRIC_RPM, 6001, 5000, &value));
 uint32_t mask; assert(!obd_parse_support("7E9 06 41 00 BE 3F A8 13\r>",0,&mask));
 assert(!obd_parse_support("7E8 06 41 00 BE 3F A8 13\r7E8 06 41 00 00 00 00 00\r>",0,&mask));
 obd_session_start(&s); assert(obd_session_next(&s)); assert(!obd_session_reply(&s,"?\r>",&t,0)); assert(!obd_session_next(&s));
 obd_session_start(&s); for(int i=0;i<6;i++){assert(obd_session_next(&s));assert(obd_session_reply(&s,"OK\r>",&t,0));}
 assert(obd_session_next(&s)); assert(obd_session_reply(&s,"7E8 06 41 00 BE 3F A8 13\r>",&t,0));
 assert(obd_session_next(&s)); assert(!obd_session_reply(&s,"A8\r>",&t,0));
 obd_session_start(&s);
 for(int i=0;i<6;i++){assert(obd_session_next(&s));assert(obd_session_reply(&s,"OK\r>",&t,0));}
 assert(obd_session_next(&s)); assert(obd_session_reply(&s,"7E8 06 41 00 00 10 00 00\r>",&t,0));
 assert(obd_session_next(&s)); assert(obd_session_reply(&s,"A6\r>",&t,0));
 assert(!strcmp(obd_session_next(&s),"010C"));
 /* Missing support/unselected protocol repeats only the same automatic search,
  * with a finite budget and a delay exposed to the transport. */
 obd_session_start(&s);
 for(int i=0;i<6;i++){assert(obd_session_next(&s));assert(obd_session_reply(&s,"OK\r>",&t,0));}
 run(&s,&t,"0100","NO DATA\r>");run(&s,&t,"ATDPN","0\r>");
 assert(s.search_attempts==2&&obd_session_delay_ms(&s,1000)==2000);
 assert(obd_session_delay_ms(&s,2999)==1&&obd_session_delay_ms(&s,3000)==0);
 run(&s,&t,"ATSP0","OK\r>");run(&s,&t,"0100","NO DATA\r>");run(&s,&t,"ATDPN","A0\r>");
 assert(s.search_attempts==3);
 run(&s,&t,"ATSP0","OK\r>");run(&s,&t,"0100","7E8 06 41 00 00 10 00 00\r>");run(&s,&t,"ATDPN","A6\r>");
 assert(!strcmp(obd_session_next(&s),"010C")&&obd_session_active(&s));
 obd_session_start(&s);
 for(int i=0;i<6;i++){assert(obd_session_next(&s));assert(obd_session_reply(&s,"OK\r>",&t,0));}
 for(int i=0;i<3;i++){
  run(&s,&t,"0100","NO DATA\r>");assert(!strcmp(obd_session_next(&s),"ATDPN"));
  assert(obd_session_reply(&s,"0\r>",&t,1000)==(i<2));
  if(i<2)run(&s,&t,"ATSP0","OK\r>");
 }
 assert(s.failed&&!obd_session_next(&s)&&s.search_attempts==3);
 /* A supported protocol with a missing ECU response also retries, but a
  * genuinely different protocol is still rejected, never guessed as CAN 6. */
 obd_session_start(&s);
 for(int i=0;i<6;i++){assert(obd_session_next(&s));assert(obd_session_reply(&s,"OK\r>",&t,0));}
 run(&s,&t,"0100","NO DATA\r>");run(&s,&t,"ATDPN","A6\r>");assert(s.search_attempts==2);
 run(&s,&t,"ATSP0","OK\r>");run(&s,&t,"0100","NO DATA\r>");
 assert(!strcmp(obd_session_next(&s),"ATDPN"));assert(!obd_session_reply(&s,"A8\r>",&t,1000));
 test_kline();
 puts("OBD session checks passed");
}
