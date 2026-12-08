#include "accel_records.h"
#include <string.h>
#ifdef ESP_PLATFORM
#include "nvs.h"
#endif

/* Stored layout version; a different layout is ignored rather than misread. */
typedef struct { uint8_t version; accel_records records; } stored_records;
enum { RECORDS_VERSION = 1 };

#ifdef ESP_PLATFORM
static bool valid(const accel_records *records)
{
    if (records->count > ACCEL_RECORD_LIMIT) return false;
    for (unsigned i = 0; i < records->count; i++) {
        if (!records->runs[i].elapsed_ms) return false;
        if (i && records->runs[i].elapsed_ms < records->runs[i - 1].elapsed_ms) return false;
    }
    return true;
}
#endif

void accel_records_load(accel_records *records)
{
    memset(records, 0, sizeof(*records));
#ifdef ESP_PLATFORM
    stored_records stored;
    size_t size = sizeof stored;
    nvs_handle_t handle;
    if (nvs_open("accel", NVS_READONLY, &handle) != ESP_OK) return;
    if (nvs_get_blob(handle, "best", &stored, &size) == ESP_OK && size == sizeof stored &&
        stored.version == RECORDS_VERSION && valid(&stored.records)) *records = stored.records;
    nvs_close(handle);
#endif
}

unsigned accel_records_insert(accel_records *records, accel_record run)
{
    if (!run.elapsed_ms) return 0;
    unsigned at = 0;
    /* A tie ranks below the earlier run. */
    while (at < records->count && records->runs[at].elapsed_ms <= run.elapsed_ms) at++;
    if (at >= ACCEL_RECORD_LIMIT) return 0;
    unsigned keep = records->count < ACCEL_RECORD_LIMIT ? records->count : ACCEL_RECORD_LIMIT - 1;
    memmove(&records->runs[at + 1], &records->runs[at], (keep - at) * sizeof(accel_record));
    records->runs[at] = run;
    if (records->count < ACCEL_RECORD_LIMIT) records->count++;
    return at + 1;
}

bool accel_records_save(const accel_records *records)
{
#ifdef ESP_PLATFORM
    stored_records stored = { .version = RECORDS_VERSION, .records = *records };
    nvs_handle_t handle;
    if (nvs_open("accel", NVS_READWRITE, &handle) != ESP_OK) return false;
    esp_err_t rc = nvs_set_blob(handle, "best", &stored, sizeof stored);
    if (rc == ESP_OK) rc = nvs_commit(handle);
    nvs_close(handle);
    return rc == ESP_OK;
#else
    (void)records;
    return true;
#endif
}

bool accel_records_clear(accel_records *records)
{
    memset(records, 0, sizeof(*records));
    return accel_records_save(records);
}
