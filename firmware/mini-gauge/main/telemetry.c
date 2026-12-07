#include "telemetry.h"
#include <string.h>
void telemetry_clear(telemetry *data) { memset(data, 0, sizeof(*data)); }
bool telemetry_get(const telemetry *data, metric_id id, int64_t now_ms, int64_t max_age_ms, double *out)
{
    if (!data || !out || id < 0 || id >= METRIC_COUNT || max_age_ms < 0) return false;
    if (id == METRIC_BOOST) {
        double manifold, barometric;
        if (!telemetry_get(data, METRIC_MANIFOLD, now_ms, max_age_ms, &manifold) ||
            !telemetry_get(data, METRIC_BAROMETRIC, now_ms, max_age_ms, &barometric)) return false;
        *out = (manifold - barometric) / 100.0;
        return true;
    }
    const metric_sample *s = &data->samples[id];
    if (!s->valid || s->timestamp_ms < 0 || now_ms < s->timestamp_ms || now_ms - s->timestamp_ms > max_age_ms) return false;
    *out = s->value; return true;
}
