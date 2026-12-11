#include "obd.h"
#include <string.h>
#include <ctype.h>

void obd_response_reset(obd_response *r) { memset(r, 0, sizeof(*r)); }
int obd_response_append(obd_response *r, const uint8_t *bytes, size_t len)
{
    if (r->error || r->done || (!bytes && len)) return -1;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = bytes[i];
        if (r->done) {
            if (c != ' ' && c != '\r' && c != '\n') { r->error = true; return -1; }
        } else {
            if (r->len >= OBD_RESPONSE_MAX) { r->error = true; return -1; }
            r->bytes[r->len++] = (char)c;
            r->bytes[r->len] = '\0';
            if (c == '>') r->done = true;
        }
    }
    return r->done ? 1 : 0;
}

static bool hex(const char *text, size_t length, uint32_t *value)
{
    *value = 0;
    for (size_t i = 0; i < length; i++) {
        unsigned char ch = (unsigned char)toupper((unsigned char)text[i]);
        unsigned digit;
        if (ch >= '0' && ch <= '9') digit = ch - '0';
        else if (ch >= 'A' && ch <= 'F') digit = ch - 'A' + 10;
        else return false;
        *value = (*value << 4) | digit;
    }
    return true;
}

bool obd_protocol_is_kline(obd_protocol protocol)
{
    return protocol >= OBD_PROTOCOL_ISO9141 && protocol <= OBD_PROTOCOL_KWP_FAST;
}

unsigned obd_metric_width(uint8_t pid)
{
    switch (pid) {
        case 0x0c: case 0x10: case 0x42: return 2;
        case 0x0d: case 0x05: case 0x5c: case 0x0f: case 0x0b:
        case 0x33: case 0x2f: case 0x46: case 0x04: case 0x11: case 0x0e: return 1;
        default: return 0;
    }
}

double obd_metric_value(uint8_t pid, uint32_t data)
{
    switch (pid) {
        case 0x0c: return data / 4.0;
        case 0x10: return data / 100.0;
        case 0x42: return data / 1000.0;
        case 0x05: case 0x5c: case 0x0f: case 0x46: return (int)data - 40;
        case 0x2f: case 0x04: case 0x11: return data * 100.0 / 255.0;
        case 0x0e: return data / 2.0 - 64.0;
        default: return data;
    }
}

typedef struct { const char *text; size_t length; } field;

static unsigned split(const char *line, const char *end, field *fields, unsigned capacity)
{
    unsigned count = 0;
    while (line < end) {
        while (line < end && isspace((unsigned char)*line)) line++;
        if (line == end) break;
        if (count == capacity) return 0;
        const char *start = line;
        while (line < end && !isspace((unsigned char)*line)) line++;
        fields[count++] = (field){start, (size_t)(line - start)};
    }
    return count;
}

static bool read_bytes(const field *fields, unsigned count, uint8_t *bytes)
{
    for (unsigned i = 0; i < count; i++) {
        uint32_t value;
        if (fields[i].length != 2 || !hex(fields[i].text, 2, &value)) return false;
        bytes[i] = (uint8_t)value;
    }
    return true;
}

static bool can_frame(const field *fields, unsigned count, obd_protocol protocol,
                      unsigned payload_length, uint32_t *source, uint8_t *payload)
{
    unsigned start = 1;
    if (protocol == OBD_PROTOCOL_CAN29_500 && fields[0].length == 2) {
        if (count < 5) return false;
        uint8_t address[4];
        if (!read_bytes(fields, 4, address)) return false;
        *source = (uint32_t)address[0] << 24 | (uint32_t)address[1] << 16 |
                  (uint32_t)address[2] << 8 | address[3];
        start = 4;
    } else {
        size_t length = protocol == OBD_PROTOCOL_CAN29_500 ? 8 : 3;
        if (fields[0].length != length || !hex(fields[0].text, length, source)) return false;
    }
    if (protocol == OBD_PROTOCOL_CAN29_500) {
        if ((*source & UINT32_C(0xffffff00)) != UINT32_C(0x18daf100)) return false;
    } else if (*source < 0x7e8 || *source > 0x7ef) return false;

    if (start < count && fields[start].length == 1) {
        uint32_t dlc;
        if (!hex(fields[start].text, 1, &dlc) || dlc != count - start - 1) return false;
        start++;
    }
    unsigned length = count - start;
    uint8_t bytes[8];
    if (length < payload_length + 1 || length > sizeof(bytes) ||
        !read_bytes(fields + start, length, bytes) || bytes[0] != payload_length)
        return false;
    memcpy(payload, bytes + 1, payload_length);
    return true;
}

static bool kline_frame(const field *fields, unsigned count, obd_protocol protocol,
                        unsigned payload_length, uint32_t *source, uint8_t *payload)
{
    uint8_t bytes[11];
    unsigned start = 3;
    if (count < start + payload_length + 1 || count > sizeof(bytes) ||
        !read_bytes(fields, count, bytes)) return false;
    uint8_t checksum = 0;
    for (unsigned i = 0; i < count - 1; i++) checksum += bytes[i];
    if (checksum != bytes[count - 1]) return false;

    if (protocol == OBD_PROTOCOL_ISO9141) {
        if (bytes[0] != 0x48 || bytes[1] != 0x6b) return false;
    } else {
        if ((bytes[0] & 0xc0) != 0x80 || bytes[1] != 0xf1) return false;
        unsigned length = bytes[0] & 0x3f;
        if (length == 0) length = bytes[start++];
        if (length != payload_length) return false;
    }
    if (count != start + payload_length + 1) return false;
    *source = bytes[2];
    memcpy(payload, bytes + start, payload_length);
    return true;
}

unsigned obd_read_replies(const char *response, obd_protocol protocol, uint8_t pid, unsigned width,
                          obd_reply out[OBD_MAX_ECUS])
{
    bool kline = obd_protocol_is_kline(protocol);
    if ((!kline && protocol != OBD_PROTOCOL_CAN11_500 && protocol != OBD_PROTOCOL_CAN29_500) ||
        !response || !strchr(response, '>') || width == 0 || width > 4) return 0;

    unsigned replies = 0;
    for (const char *line = response; *line && *line != '>';) {
        const char *end = line + strcspn(line, "\r\n>");
        field fields[13]; /* Four CAN ID bytes, optional DLC, and eight data bytes. */
        unsigned count = split(line, end, fields, sizeof(fields) / sizeof(fields[0]));
        line = end + strspn(end, "\r\n");
        if (!count) continue;
        uint8_t payload[6];
        uint32_t source;
        bool valid = kline ? kline_frame(fields, count, protocol, width + 2, &source, payload)
                           : can_frame(fields, count, protocol, width + 2, &source, payload);
        if (!valid || payload[0] != 0x41 || payload[1] != pid) continue;

        uint32_t data = 0;
        for (unsigned i = 0; i < width; i++) data = (data << 8) | payload[i + 2];
        unsigned i = 0;
        while (i < replies && out[i].source != source) i++;
        if (i < replies) {
            if (out[i].data != data) out[i].conflict = true;
        } else if (replies < OBD_MAX_ECUS) {
            out[replies++] = (obd_reply){source, data, false};
        } else {
            /* A truncated responder list would depend on message arrival order. */
            return 0;
        }
    }
    return replies;
}

static bool reply_from(const char *response, obd_protocol protocol, uint8_t pid, unsigned width,
                       uint32_t source, uint32_t *data)
{
    obd_reply replies[OBD_MAX_ECUS];
    unsigned count = obd_read_replies(response, protocol, pid, width, replies);
    for (unsigned i = 0; i < count; i++) {
        if (replies[i].source == source && !replies[i].conflict) {
            *data = replies[i].data;
            return true;
        }
    }
    return false;
}

bool obd_parse_metric(const char *response, uint8_t pid, double *value)
{
    uint32_t data;
    if (!value || !reply_from(response, OBD_PROTOCOL_CAN11_500, pid, obd_metric_width(pid), 0x7e8, &data))
        return false;
    *value = obd_metric_value(pid, data);
    return true;
}

bool obd_parse_value(const char *response, uint8_t pid, unsigned *value)
{
    double result;
    if (!value || (pid != 0x0c && pid != 0x0d) || !obd_parse_metric(response, pid, &result)) return false;
    *value = (unsigned)result;
    return true;
}

bool obd_parse_support(const char *response, uint8_t page, uint32_t *mask)
{
    return mask && (page == 0 || page == 0x20 || page == 0x40) &&
        reply_from(response, OBD_PROTOCOL_CAN11_500, page, 4, 0x7e8, mask);
}
