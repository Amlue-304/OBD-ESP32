#include "obd_adapter.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static size_t field(uint8_t *out, uint8_t type, const void *value, size_t len)
{
    out[0] = (uint8_t)(len + 1); out[1] = type; memcpy(out + 2, value, len); return len + 2;
}
static obd_adapter_adv parse(const uint8_t *data, size_t len)
{
    obd_adapter_adv adv; obd_adapter_parse_adv(data, len, &adv); return adv;
}
static obd_gatt_char ch16(uint16_t handle, uint16_t uuid, uint8_t props)
{
    return (obd_gatt_char){handle, props, {.len = 2, .uuid16 = uuid}};
}

static void names(void)
{
    bool cx;
    assert(obd_adapter_rank_name("OBDLink CX", &cx) == OBD_ADAPTER_CX && cx);
    assert(obd_adapter_rank_name("obdlink cx 1234", &cx) == OBD_ADAPTER_CX && cx);
    const char *generic[] = {"OBDII", "OBD2", "IOS-Vlink", "V-LINK", "Vgate iCar Pro", "ELM327 v1.5", "KONNWEI", "Viecar", "OBDLink MX+"};
    for (unsigned i = 0; i < sizeof(generic) / sizeof(generic[0]); i++) {
        assert(obd_adapter_rank_name(generic[i], &cx) == OBD_ADAPTER_NAME); assert(!cx);
    }
    assert(obd_adapter_rank_name("iPhone", &cx) == OBD_ADAPTER_NONE);
    assert(obd_adapter_rank_name("", &cx) == OBD_ADAPTER_NONE);
    assert(obd_adapter_rank_name(NULL, &cx) == OBD_ADAPTER_NONE);
}

static void adverts(void)
{
    uint8_t buf[62]; size_t n = 0;
    uint8_t flags = 6; n += field(buf + n, 0x01, &flags, 1);
    n += field(buf + n, 0x09, "OBDLink CX", 10);
    obd_adapter_adv a = parse(buf, n);
    assert(a.rank == OBD_ADAPTER_CX && a.cx && !strcmp(a.name, "OBDLink CX"));

    /* Name in the scan response after the advertising data; short then complete name. */
    n = 0; n += field(buf + n, 0x08, "OBD", 3); n += field(buf + n, 0x09, "OBDII-BLE", 9);
    a = parse(buf, n); assert(a.rank == OBD_ADAPTER_NAME && !strcmp(a.name, "OBDII-BLE"));

    /* Unnamed device that advertises FFF0, FFE0 or 18F0. */
    const uint16_t services[] = {0xfff0, 0xffe0, 0x18f0};
    for (unsigned i = 0; i < 3; i++) {
        uint8_t list[4] = {0x0f, 0x18, (uint8_t)services[i], (uint8_t)(services[i] >> 8)};
        n = field(buf, 0x03, list, 4); a = parse(buf, n);
        assert(a.rank == OBD_ADAPTER_SERVICE && a.name[0] == 0);
    }
    /* vLinker 128-bit service. */
    const uint8_t vlinker[16] = {0xf2,0xc3,0xf0,0xae,0xa9,0xfa,0x15,0x8c,0x9d,0x49,0xae,0x73,0x71,0x0a,0x81,0xe7};
    n = field(buf, 0x07, vlinker, 16); assert(parse(buf, n).rank == OBD_ADAPTER_SERVICE);

    /* Unrelated device, non-ASCII name bytes, truncated and padded data. */
    uint8_t heart[2] = {0x0d, 0x18}; n = field(buf, 0x03, heart, 2); assert(parse(buf, n).rank == OBD_ADAPTER_NONE);
    const uint8_t utf8[] = {'O','B','D',0xe5,0x9b,0xbd}; n = field(buf, 0x09, utf8, sizeof(utf8));
    a = parse(buf, n); assert(a.rank == OBD_ADAPTER_NAME && !strcmp(a.name, "OBD???"));
    n = field(buf, 0x09, "OBDLink CX", 10); assert(parse(buf, n - 3).rank == OBD_ADAPTER_NONE);
    memset(buf + n, 0, 8); assert(parse(buf, n + 8).rank == OBD_ADAPTER_CX);
    assert(parse(NULL, 10).rank == OBD_ADAPTER_NONE);
    char longname[40]; memset(longname, 'E', sizeof(longname));
    n = field(buf, 0x09, longname, sizeof(longname)); a = parse(buf, n);
    assert(strlen(a.name) == OBD_ADAPTER_NAME_MAX);
}

static void services(void)
{
    obd_uuid s = {.len = 2};
    s.uuid16 = 0xfff0; assert(obd_adapter_service_priority(&s) == 1);
    s.uuid16 = 0xffe0; assert(obd_adapter_service_priority(&s) == 2);
    s.uuid16 = 0x18f0; assert(obd_adapter_service_priority(&s) == 3);
    s.uuid16 = 0x1800; assert(obd_adapter_service_priority(&s) == 0);
    s.uuid16 = 0x180a; assert(obd_adapter_service_priority(&s) == 0);
    s.uuid16 = 0xfe59; assert(obd_adapter_service_priority(&s) == 0);
    s.uuid16 = 0xae30; assert(obd_adapter_service_priority(&s) == 9);
    obd_uuid nus = {.len = 16, .uuid128 = {0x9e,0xca,0xdc,0x24,0x0e,0xe5,0xa9,0xe0,0x93,0xf3,0xa3,0xb5,0x01,0x00,0x40,0x6e}};
    assert(obd_adapter_service_priority(&nus) == 4);
    obd_uuid other = {.len = 16}; assert(obd_adapter_service_priority(&other) == 9);
}

static void choose(void)
{
    obd_gatt_choice c;
    /* OBDLink CX / FFF0: FFF1 notify, FFF2 write with response. */
    obd_uuid fff0 = {.len = 2, .uuid16 = 0xfff0};
    obd_gatt_char cx[] = {ch16(0x10, 0xfff2, OBD_PROP_WRITE), ch16(0x12, 0xfff1, OBD_PROP_NOTIFY)};
    assert(obd_adapter_choose(&fff0, cx, 2, &c) && c.notify == 1 && c.write == 0 && c.write_response && !c.indicate);
    /* Clone FFF0 whose FFF2 is write-without-response only. */
    obd_gatt_char clone[] = {ch16(0x10, 0xfff1, OBD_PROP_NOTIFY | OBD_PROP_READ), ch16(0x12, 0xfff2, OBD_PROP_WRITE_NR)};
    assert(obd_adapter_choose(&fff0, clone, 2, &c) && c.notify == 0 && c.write == 1 && !c.write_response);
    /* FFE0 / FFE1 carries both directions. */
    obd_uuid ffe0 = {.len = 2, .uuid16 = 0xffe0};
    obd_gatt_char hm10[] = {ch16(0x20, 0xffe1, OBD_PROP_NOTIFY | OBD_PROP_WRITE_NR | OBD_PROP_READ)};
    assert(obd_adapter_choose(&ffe0, hm10, 1, &c) && c.notify == 0 && c.write == 0 && !c.write_response);
    /* 18F0: 2AF0 notify, 2AF1 write. */
    obd_uuid x18f0 = {.len = 2, .uuid16 = 0x18f0};
    obd_gatt_char icar[] = {ch16(0x30, 0x2af1, OBD_PROP_WRITE | OBD_PROP_WRITE_NR), ch16(0x32, 0x2af0, OBD_PROP_NOTIFY)};
    assert(obd_adapter_choose(&x18f0, icar, 2, &c) && c.notify == 1 && c.write == 0 && c.write_response);
    /* Unknown vendor service: generic pick, separate write preferred, indicate accepted. */
    obd_uuid vendor = {.len = 16};
    obd_gatt_char v[] = {ch16(0x40, 0x0001, OBD_PROP_READ), ch16(0x42, 0x0002, OBD_PROP_INDICATE),
                         ch16(0x44, 0x0003, OBD_PROP_WRITE_NR), ch16(0x46, 0x0004, OBD_PROP_WRITE)};
    assert(obd_adapter_choose(&vendor, v, 4, &c) && c.notify == 1 && c.write == 3 && c.write_response && c.indicate);
    /* FFF0 missing FFF2 still works through the generic fallback. */
    obd_gatt_char partial[] = {ch16(0x10, 0xfff1, OBD_PROP_NOTIFY | OBD_PROP_WRITE)};
    assert(obd_adapter_choose(&fff0, partial, 1, &c) && c.notify == 0 && c.write == 0);
    /* No notify, or nothing writable: rejected. */
    obd_gatt_char readonly[] = {ch16(0x50, 0x2a29, OBD_PROP_READ)};
    assert(!obd_adapter_choose(&vendor, readonly, 1, &c));
    obd_gatt_char listen[] = {ch16(0x50, 0xfff1, OBD_PROP_NOTIFY)};
    assert(!obd_adapter_choose(&fff0, listen, 1, &c));
    assert(!obd_adapter_choose(&fff0, NULL, 0, &c));
}

int main(void)
{
    names(); adverts(); services(); choose();
    puts("OBD adapter: names, adverts, services and characteristic choice passed");
    return 0;
}
