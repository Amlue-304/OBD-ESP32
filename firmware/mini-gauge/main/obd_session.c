#include "obd_session.h"
#include <string.h>

enum { DEFAULTS, ECHO, LINEFEED, SPACES, HEADERS, AUTO_PROTOCOL, SUPPORT_00, PROTOCOL,
       SUPPORT_20, SUPPORT_40, ACTIVE, BROKEN };
typedef struct { uint8_t pid; metric_id metric; const char *command; } request;
static const request requests[] = {
    {0x0c,METRIC_RPM,"010C"},{0x0d,METRIC_SPEED,"010D"},
    {0x0c,METRIC_RPM,"010C"},{0x05,METRIC_COOLANT,"0105"},
    {0x0c,METRIC_RPM,"010C"},{0x5c,METRIC_OIL,"015C"},
    {0x0c,METRIC_RPM,"010C"},{0x0f,METRIC_INTAKE_TEMP,"010F"},
    {0x0c,METRIC_RPM,"010C"},{0x0b,METRIC_MANIFOLD,"010B"},
    {0x0d,METRIC_SPEED,"010D"},{0x33,METRIC_BAROMETRIC,"0133"},
    {0x0c,METRIC_RPM,"010C"},{0x42,METRIC_VOLTAGE,"0142"},
    {0x0d,METRIC_SPEED,"010D"},{0x2f,METRIC_FUEL,"012F"},
    {0x46,METRIC_AMBIENT_TEMP,"0146"}
};
static bool supported(const obd_session *s, uint8_t pid)
{
    unsigned page = (pid - 1) / 32, bit = (pid - 1) % 32;
    return page < 3 && (s->supports[page] & (UINT32_C(0x80000000) >> bit));
}
/* One entry per PID for focused polling; the table above keeps the
 * RPM-weighted rotation used when no page is focused. */
static const request unique_requests[] = {
    {0x0c,METRIC_RPM,"010C"},{0x0d,METRIC_SPEED,"010D"},{0x05,METRIC_COOLANT,"0105"},
    {0x5c,METRIC_OIL,"015C"},{0x0f,METRIC_INTAKE_TEMP,"010F"},{0x0b,METRIC_MANIFOLD,"010B"},
    {0x33,METRIC_BAROMETRIC,"0133"},{0x42,METRIC_VOLTAGE,"0142"},{0x2f,METRIC_FUEL,"012F"},
    {0x46,METRIC_AMBIENT_TEMP,"0146"}
};
#define UNIQUE_BASE 100
#define UNIQUE_COUNT (sizeof(unique_requests)/sizeof(unique_requests[0]))
void obd_session_start(obd_session *s) { memset(s, 0, sizeof(*s)); s->pending_pid = -1; s->search_attempts=1; }
void obd_session_set_focus(obd_session *s, uint32_t metrics)
{
    if (!s || s->focus == metrics) return;
    s->focus = metrics; s->focus_cursor = 0; s->slot = 0;
}
/* Next supported unique PID after *cursor whose focus membership matches. */
static int pick_unique(const obd_session *s, unsigned *cursor, bool focused)
{
    for (unsigned n=0; n<UNIQUE_COUNT; n++) {
        unsigned i = (*cursor)++ % UNIQUE_COUNT;
        const request *q = &unique_requests[i];
        if (((s->focus & OBD_FOCUS(q->metric)) != 0) == focused && supported(s, q->pid)) return (int)i;
    }
    return -1;
}
bool obd_session_active(const obd_session *s) { return s && s->phase == ACTIVE && !s->failed; }
unsigned obd_session_delay_ms(const obd_session *s,int64_t now_ms)
{
    if(!s||s->failed||s->search_ready_ms<=now_ms)return 0;
    int64_t delay=s->search_ready_ms-now_ms;return delay>2000?2000:(unsigned)delay;
}
const char *obd_session_next_for_mode(obd_session *s, obd_poll_mode mode)
{
    /* Match the working phone's runtime adapter reset before formatting.
     * ATD is not a reboot/NVM reset; no vehicle programming is performed. */
    static const char *const setup[] = {"ATD", "ATE0", "ATL0", "ATS1", "ATH1", "ATSP0", "0100", "ATDPN", "0120", "0140"};
    if (!s || s->failed || s->awaiting || mode == OBD_POLL_PAUSED) return NULL;
    if (s->phase == SUPPORT_20 && !(s->supports[0] & 1)) s->phase = ACTIVE;
    if (s->phase == SUPPORT_40 && !(s->supports[1] & 1)) s->phase = ACTIVE;
    const char *cmd = NULL;
    if (s->phase < ACTIVE) cmd = setup[s->phase];
    else if (s->phase == ACTIVE) {
        if (mode == OBD_POLL_OFF) return NULL;
        if (mode == OBD_POLL_SPEED || mode == OBD_POLL_HOME) {
            /* One request a second: speed every 2 s and RPM every 4 s for the
             * Home dial and trip distance; manifold pressure, fuel level and
             * intake temperature feed the automatic fuel log. Unsupported
             * PIDs fall through to the next slot. */
            static const unsigned background[] = {1, 0, 1, 9, 1, 0, 1, 15, 1, 0, 1, 9, 1, 0, 1, 7};
            unsigned count = sizeof(background) / sizeof(background[0]);
            for (unsigned n=0; n<count; n++) {
                unsigned i = background[s->cursor++ % count];
                if (supported(s, requests[i].pid)) { s->pending_pid = (int)i; cmd = requests[i].command; break; }
            }
        } else if (s->focus) {
            /* Two focused requests, then one from the rest; fall back to
             * whichever group still has a supported PID. */
            bool want_focus = (s->focus & OBD_FOCUS_ONLY) || s->slot++ % 3 != 2;
            int i = pick_unique(s, want_focus ? &s->focus_cursor : &s->cursor, want_focus);
            if (i < 0) i = pick_unique(s, want_focus ? &s->cursor : &s->focus_cursor, !want_focus);
            if (i >= 0) { s->pending_pid = (int)(UNIQUE_BASE + i); cmd = unique_requests[i].command; }
        } else {
            for (unsigned n=0; n<sizeof(requests)/sizeof(requests[0]); n++) {
                unsigned i = s->cursor++ % (sizeof(requests)/sizeof(requests[0]));
                if (supported(s, requests[i].pid)) { s->pending_pid = (int)i; cmd = requests[i].command; break; }
            }
        }
        if (!cmd && mode == OBD_POLL_FULL) { s->failed = true; s->phase = BROKEN; return NULL; }
    }
    if (cmd) s->awaiting = true;
    return cmd;
}
const char *obd_session_next(obd_session *s)
{
    return obd_session_next_for_mode(s, OBD_POLL_FULL);
}
static bool exact_line(const char *r, const char *target)
{
    const char *p = r; size_t n = strlen(target);
    while (*p && *p != '>') {
        while (*p == '\r' || *p == '\n' || *p == ' ') p++;
        const char *e = p; while (*e && *e != '\r' && *e != '\n' && *e != '>') e++;
        while (e > p && e[-1] == ' ') e--;
        if ((size_t)(e-p) == n && memcmp(p,target,n) == 0) return true;
        while (*p && *p != '\r' && *p != '\n' && *p != '>') p++;
    }
    return false;
}
static bool restart_search(obd_session *s,int64_t now_ms)
{
    if(s->search_attempts>=3)return false;
    s->search_attempts++;s->phase=AUTO_PROTOCOL;
    memset(s->supports,0,sizeof(s->supports));s->search_ready_ms=now_ms+2000;
    return true;
}
static obd_protocol reported_protocol(const char *response)
{
    obd_protocol protocol = OBD_PROTOCOL_UNSUPPORTED;
    for (const char *line = response; *line && *line != '>';) {
        const char *end = line + strcspn(line, "\r\n>");
        const char *next = end + strspn(end, "\r\n");
        line += strspn(line, " \t");
        while (end > line && (end[-1] == ' ' || end[-1] == '\t')) end--;
        size_t length = end - line;
        if (length != 0 && !(length == 5 && memcmp(line, "ATDPN", 5) == 0)) {
            if (length == 2 && *line == 'A') { line++; length--; }
            if (length != 1 || (*line != '0' && (*line < '3' || *line > '6')))
                return OBD_PROTOCOL_UNSUPPORTED;
            obd_protocol reported = (obd_protocol)(*line - '0');
            if (protocol != OBD_PROTOCOL_UNSUPPORTED && protocol != reported)
                return OBD_PROTOCOL_UNSUPPORTED;
            protocol = reported;
        }
        line = next;
    }
    return protocol;
}
bool obd_session_reply(obd_session *s, const char *response, telemetry *values, int64_t now_ms)
{
    if (!s || !response || !values || !s->awaiting || !strchr(response, '>')) return false;
    s->awaiting = false;
    if (s->phase <= AUTO_PROTOCOL) {
        if (!exact_line(response, "OK")) { s->failed = true; s->phase = BROKEN; return false; }
        s->phase++;
    } else if (s->phase == SUPPORT_00) {
        /* 0100 starts automatic detection. Keep candidate bitmaps until ATDPN
         * identifies the framing, without retaining another raw BLE buffer. */
        s->initial_can_support_valid = obd_parse_support(response, 0, &s->supports[0]);
        s->initial_iso.source = s->initial_kwp.source = -1;
        obd_parse_kline_support(response, OBD_PROTOCOL_ISO9141, 0,
                                &s->initial_iso.source, &s->initial_iso.mask);
        obd_parse_kline_support(response, OBD_PROTOCOL_KWP_FAST, 0,
                                &s->initial_kwp.source, &s->initial_kwp.mask);
        s->phase = PROTOCOL;
    } else if (s->phase == PROTOCOL) {
        s->protocol = reported_protocol(response);
        bool valid = false;
        if (s->protocol == OBD_PROTOCOL_CAN11_500) {
            valid = s->initial_can_support_valid;
        } else if (s->protocol == OBD_PROTOCOL_ISO9141) {
            s->ecu_source = s->initial_iso.source;
            s->supports[0] = s->initial_iso.mask;
            valid = s->ecu_source >= 0;
        } else if (s->protocol == OBD_PROTOCOL_KWP_SLOW || s->protocol == OBD_PROTOCOL_KWP_FAST) {
            s->ecu_source = s->initial_kwp.source;
            s->supports[0] = s->initial_kwp.mask;
            valid = s->ecu_source >= 0;
        }
        if (!valid) {
            if (s->protocol != OBD_PROTOCOL_UNSUPPORTED && restart_search(s, now_ms)) return true;
            s->failed = true; s->phase = BROKEN; return false;
        }
        s->phase = SUPPORT_20;
    } else if (s->phase == SUPPORT_20 || s->phase == SUPPORT_40) {
        uint8_t page = s->phase == SUPPORT_20 ? 0x20 : 0x40;
        uint32_t *mask = &s->supports[page / 32];
        bool valid = s->protocol == OBD_PROTOCOL_CAN11_500
            ? obd_parse_support(response, page, mask)
            : obd_parse_kline_support(response, s->protocol, page, &s->ecu_source, mask);
        if (valid) s->phase++;
        else s->phase = ACTIVE;
    } else if (s->phase == ACTIVE && s->pending_pid >= 0) {
        const request *q = s->pending_pid >= UNIQUE_BASE ? &unique_requests[s->pending_pid - UNIQUE_BASE]
                                                         : &requests[s->pending_pid];
        double value;
        bool valid = s->protocol == OBD_PROTOCOL_CAN11_500
            ? obd_parse_metric(response, q->pid, &value)
            : obd_parse_kline_metric(response, s->protocol, q->pid, s->ecu_source, &value);
        if (valid) telemetry_record(values, q->metric, value, now_ms);
        s->pending_pid = -1;
    } else return false;
    return true;
}
