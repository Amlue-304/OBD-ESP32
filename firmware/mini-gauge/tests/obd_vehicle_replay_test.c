#include "obd_session.h"
#include "obd_vehicle_fixtures.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    const char *name;
    const vehicle_reply *replies;
    obd_protocol protocol;
    uint32_t voltage_ecu;
    double voltage;
    bool pressure, fuel;
    metric_id intake_detail;
    unsigned gauge_pids;
    double load, throttle, advance;
} vehicle_case;

static const char *lookup(const vehicle_reply *replies, const char *cmd)
{
    for (const vehicle_reply *it = replies; it->command; it++)
        if (strcmp(cmd, it->command) == 0) return it->reply;
    return NULL;
}


static void replay(const vehicle_case *car, obd_session *session, telemetry *data)
{
    obd_session_start(session);
    telemetry_clear(data);
    bool first_coolant = true;
    unsigned setup_count = 0, support_pages = 0;
    unsigned unique = 0;
    bool queried[256] = {0};
    for (int i = 0; i < 64; i++) {
        const char *cmd = obd_session_next(session);
        assert(cmd);
        const char *raw = lookup(car->replies, cmd);
        if (cmd[0] == 'A' && !raw) {
            raw = "OK\r>";
            setup_count++;
        }
        assert(raw);
        bool coolant_miss = car->protocol == OBD_PROTOCOL_ISO9141 && first_coolant && strcmp(cmd, "0105") == 0;
        if (coolant_miss) {
            /* Same E85's first capture received NO DATA before later valid replies. */
            raw = "NO DATA\r>";
            first_coolant = false;
        }
        if (strcmp(cmd, "0120") == 0 || strcmp(cmd, "0140") == 0) support_pages++;
        if (obd_session_active(session)) {
            unsigned pid;
            assert(sscanf(cmd, "01%x", &pid) == 1 && pid < 256);
            assert(coolant_miss || strncmp(raw, "NO DATA", 7) != 0);
            if (!queried[pid]) {
                queried[pid] = true;
                unique++;
            }
        }
        assert(obd_session_reply(session, raw, data, 1000 + 250*i));
        if (coolant_miss) assert(!data->samples[METRIC_COOLANT].valid);
    }
    assert(setup_count == 6 && support_pages == 2 && session->protocol == car->protocol);
    assert(obd_session_active(session) && unique == car->gauge_pids);
    assert(data->samples[METRIC_RPM].valid && data->samples[METRIC_RPM].value > 500);
    assert(data->samples[METRIC_SPEED].valid && data->samples[METRIC_SPEED].value == 0);
    assert(data->samples[METRIC_VOLTAGE].valid && fabs(data->samples[METRIC_VOLTAGE].value - car->voltage) < 0.00001);
    assert(data->samples[METRIC_ENGINE_LOAD].valid && fabs(data->samples[METRIC_ENGINE_LOAD].value - car->load) < 0.005);
    assert(data->samples[METRIC_THROTTLE_POSITION].valid &&
           fabs(data->samples[METRIC_THROTTLE_POSITION].value - car->throttle) < 0.005);
    assert(data->samples[METRIC_IGNITION_ADVANCE].valid && data->samples[METRIC_IGNITION_ADVANCE].value == car->advance);
    unsigned source = session->routes[METRIC_VOLTAGE].ecu;
    assert(source && session->ecus[source - 1].address == car->voltage_ecu);
    double value;
    assert(!telemetry_get(data, METRIC_VOLTAGE, 30000, 12000, &value));
    printf("%s replay passed: %u input PIDs, %.3f V from %X, load %.1f%%, throttle %.1f%%, advance %.1f deg\n",
           car->name, unique, car->voltage, (unsigned)car->voltage_ecu, car->load, car->throttle, car->advance);
}

static void honda_voltage(obd_session *session, telemetry *data, const char *override, int64_t now)
{
    for (unsigned i = 0; i < 20; i++) {
        const char *cmd = obd_session_next(session);
        assert(cmd);
        bool voltage = strcmp(cmd, "0142") == 0;
        assert(obd_session_reply(session, voltage ? override : lookup(honda_replies, cmd), data, now));
        if (voltage) return;
    }
    assert(!"Honda voltage was not scheduled");
}

int main(void)
{
    static const vehicle_case captures[] = {
        {"BMW Z4 E85", e85_replies, OBD_PROTOCOL_ISO9141, 0x18, 13.857, false, false, METRIC_MASS_AIR_FLOW,
         9, 0.0, 10.20, 4.5},
        {"Toyota 86", toyota86_replies, OBD_PROTOCOL_CAN11_500, 0x7e8, 14.202, true, true, METRIC_AMBIENT_TEMP,
         13, 23.14, 12.94, 12.5},
        {"Mazda MX-5", mx5_replies, OBD_PROTOCOL_CAN11_500, 0x7e8, 13.850, true, true, METRIC_MASS_AIR_FLOW,
         12, 22.35, 11.76, 20.0},
        {"Honda", honda_replies, OBD_PROTOCOL_CAN29_500, 0x18daf111, 13.800, true, false, METRIC_MASS_AIR_FLOW,
         11, 25.88, 14.12, 8.0}
    };
    obd_session session;
    telemetry data;
    for (unsigned i = 0; i < sizeof(captures) / sizeof(captures[0]); i++) replay(&captures[i], &session, &data);
    /* A valid alternate should not replace the primary on a single missing sample. */
    const char *alternate = "18 DA F1 1D 04 41 42 35 84\r>";
    honda_voltage(&session, &data, alternate, 18000);
    assert(data.samples[METRIC_VOLTAGE].value == 13.8 && data.samples[METRIC_VOLTAGE].timestamp_ms < 18000);
    honda_voltage(&session, &data, alternate, 18200);
    assert(data.samples[METRIC_VOLTAGE].value == 13.7 && data.samples[METRIC_VOLTAGE].timestamp_ms == 18200);
    honda_voltage(&session, &data, lookup(honda_replies, "0142"), 18400);
    assert(data.samples[METRIC_VOLTAGE].value == 13.7);
    puts("OBD replay of four vehicle captures and source failover passed");
}
