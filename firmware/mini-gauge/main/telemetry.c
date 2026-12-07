#include "telemetry.h"
#include <string.h>
/* Barometric pressure changes slowly; boost accepts an older reading of it. */
enum { BOOST_BAROMETRIC_AGE_MS = 60000 };
void telemetry_clear(telemetry *data) { memset(data, 0, sizeof(*data)); }
void telemetry_clear_extremes(telemetry *data) { if (data) memset(data->extremes, 0, sizeof(data->extremes)); }
static void widen(telemetry *data, metric_id id, double value)
{
    metric_extremes *e = &data->extremes[id];
    if (!e->valid) { *e = (metric_extremes){value, value, true}; return; }
    if (value < e->min) e->min = value;
    if (value > e->max) e->max = value;
}
void telemetry_record(telemetry *data, metric_id id, double value, int64_t now_ms)
{
    if (!data || id < 0 || id >= METRIC_COUNT || id == METRIC_BOOST) return;
    data->samples[id] = (metric_sample){value, now_ms, true};
    widen(data, id, value);
    double boost;
    if ((id == METRIC_MANIFOLD || id == METRIC_BAROMETRIC) &&
        data->samples[METRIC_MANIFOLD].timestamp_ms == now_ms &&
        telemetry_get(data, METRIC_BOOST, now_ms, 0, &boost))
        widen(data, METRIC_BOOST, boost);
}
bool telemetry_get(const telemetry *data, metric_id id, int64_t now_ms, int64_t max_age_ms, double *out)
{
    if (!data || !out || id < 0 || id >= METRIC_COUNT || max_age_ms < 0) return false;
    if (id == METRIC_BOOST) {
        double manifold, barometric;
        if (!telemetry_get(data, METRIC_MANIFOLD, now_ms, max_age_ms, &manifold) ||
            !telemetry_get(data, METRIC_BAROMETRIC, now_ms,
                           max_age_ms > BOOST_BAROMETRIC_AGE_MS ? max_age_ms : BOOST_BAROMETRIC_AGE_MS,
                           &barometric)) return false;
        *out = (manifold - barometric) / 100.0;
        return true;
    }
    const metric_sample *s = &data->samples[id];
    if (!s->valid || s->timestamp_ms < 0 || now_ms < s->timestamp_ms || now_ms - s->timestamp_ms > max_age_ms) return false;
    *out = s->value; return true;
}
bool telemetry_extremes(const telemetry *data, metric_id id, double *min, double *max)
{
    if (!data || id < 0 || id >= METRIC_COUNT || !data->extremes[id].valid) return false;
    if (min) *min = data->extremes[id].min;
    if (max) *max = data->extremes[id].max;
    return true;
}
