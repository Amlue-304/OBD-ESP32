#include "obd.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
int main(void)
{
    obd_response r; unsigned value;
    double metric;
    obd_response_reset(&r);
    const char *part1 = "7E8 04 41 0C 1A";
    const char *part2 = " F8\r7E9 04 41 0C 00 00\r>";
    assert(obd_response_append(&r, (const uint8_t *)part1, strlen(part1)) == 0);
    assert(obd_response_append(&r, (const uint8_t *)part2, strlen(part2)) == 1);
    assert(obd_parse_value(r.bytes, 0x0c, &value) && value == 1726);
    assert(obd_parse_value("7E8 03 41 0D 00 \r7E9 03 41 0D 00\r>", 0x0d, &value) && value == 0);
    assert(!obd_parse_value("7E9 03 41 0D 45\r>", 0x0d, &value));
    assert(!obd_parse_value("7E8 03 41 0C 00\r>", 0x0c, &value));
    assert(!obd_parse_value("NO DATA\r>", 0x0d, &value));
    assert(!obd_parse_value("7E8 03 41 0D 42\r", 0x0d, &value));
    assert(!obd_parse_value("7E8 03 41 0D 01\r7E8 03 41 0D 02\r>", 0x0d, &value));
    assert(obd_parse_metric("7E8 03 41 05 7D\r7E9 03 41 05 7C\r>", 0x05, &metric) && metric == 85);
    assert(obd_parse_metric("7E8 03 41 5C 7F\r>", 0x5c, &metric) && metric == 87);
    assert(obd_parse_metric("7E8 03 41 0F 58\r>", 0x0f, &metric) && metric == 48);
    assert(obd_parse_metric("7E8 03 41 0B 66\r>", 0x0b, &metric) && metric == 102);
    assert(obd_parse_metric("7E8 03 41 33 66\r>", 0x33, &metric) && metric == 102);
    assert(obd_parse_metric("7E8 03 41 05 00\r>", 0x05, &metric) && metric == -40);
    assert(obd_parse_metric("7E8 04 41 42 30 20\r>", 0x42, &metric) && metric > 12.319 && metric < 12.321);
    assert(obd_parse_metric("7E8 03 41 2F 94\r>", 0x2f, &metric) && metric > 58.03 && metric < 58.05);
    assert(!obd_parse_metric("7E8 03 41 42 30\r>", 0x42, &metric));
    int source = -1;
    uint32_t mask;
    assert(obd_parse_kline_support("48 6B 12 41 00 00 18 00 01 1F\r"
                                   "48 6B 10 41 00 00 10 00 00 14\r>",
                                   OBD_PROTOCOL_ISO9141, 0, &source, &mask));
    assert(source == 0x10 && mask == 0x00100000);
    assert(!obd_parse_kline_metric("48 6B 12 41 0C 1A F8 24\r>", OBD_PROTOCOL_ISO9141, 0x0c, source, &metric));
    assert(obd_parse_kline_metric("48 6B 10 41 0C 1A F8 22\r>", OBD_PROTOCOL_ISO9141, 0x0c, source, &metric) && metric == 1726);
    assert(!obd_parse_kline_metric("48 6B 12 41 0C 1A F8 00\r>", OBD_PROTOCOL_ISO9141, 0x0c, 0x12, &metric));
    assert(!obd_parse_kline_metric("48 6B 12 41 0C 1A F8 24\r48 6B 12 41 0C 00 00 12\r>",
                                   OBD_PROTOCOL_ISO9141, 0x0c, 0x12, &metric));
    assert(obd_parse_kline_metric("80 F1 12 04 41 0C 1A F8 E6\r>", OBD_PROTOCOL_KWP_FAST, 0x0c, 0x12, &metric) && metric == 1726);
    assert(!obd_parse_kline_metric("85 F1 12 41 0C 1A F8 E7\r>", OBD_PROTOCOL_KWP_SLOW, 0x0c, 0x12, &metric));
    obd_response_reset(&r);
    assert(obd_response_append(&r, (const uint8_t *)">junk", 5) == -1);
    obd_response_reset(&r);
    uint8_t large[OBD_RESPONSE_MAX + 1]; memset(large, 'A', sizeof(large));
    assert(obd_response_append(&r, large, sizeof(large)) == -1);
    puts("OBD response tests passed");
}
