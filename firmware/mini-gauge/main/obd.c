#include "obd.h"
#include <string.h>
#include <ctype.h>
#include <stdio.h>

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

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}
static bool byte(const char *s, unsigned *out)
{
    int a = hex_digit(s[0]), b = hex_digit(s[1]);
    if (a < 0 || b < 0) return false;
    *out = (unsigned)(a * 16 + b);
    return true;
}
static unsigned metric_width(uint8_t pid)
{
    switch (pid) {
        case 0x0c: case 0x42: return 2;
        case 0x0d: case 0x05: case 0x5c: case 0x0f: case 0x0b:
        case 0x33: case 0x2f: case 0x46: return 1;
        default: return 0;
    }
}
static double metric_value(uint8_t pid, unsigned data)
{
    switch (pid) {
        case 0x0c: return data / 4.0;
        case 0x42: return data / 1000.0;
        case 0x05: case 0x5c: case 0x0f: case 0x46: return (int)data - 40;
        case 0x2f: return data * 100.0 / 255.0;
        default: return data;
    }
}
bool obd_parse_metric(const char *response, uint8_t pid, double *value)
{
    if (!response || !value || !strchr(response, '>')) return false;
    unsigned width = metric_width(pid);
    if (!width) return false;
    bool found = false;
    double result = 0;
    const char *line = response;
    while (*line && *line != '>') {
        const char *end = line;
        while (*end && *end != '\r' && *end != '\n' && *end != '>') end++;
        char tokens[16][9]; unsigned count = 0;
        const char *p = line;
        while (p < end && count < 16) {
            while (p < end && isspace((unsigned char)*p)) p++;
            const char *start = p;
            while (p < end && !isspace((unsigned char)*p)) p++;
            size_t n = (size_t)(p - start);
            if (!n) break;
            if (n > 8) { count = 0; break; }
            memcpy(tokens[count], start, n); tokens[count][n] = 0; count++;
        }
        if (count >= 5 && strcmp(tokens[0], "7E8") == 0) {
            unsigned len, mode, got_pid, a, b = 0;
            bool ok = strlen(tokens[1]) == 2 && byte(tokens[1], &len) && len == width + 2 &&
                      strlen(tokens[2]) == 2 && byte(tokens[2], &mode) && mode == 0x41 &&
                      strlen(tokens[3]) == 2 && byte(tokens[3], &got_pid) && got_pid == pid &&
                      strlen(tokens[4]) == 2 && byte(tokens[4], &a);
            if (width == 2) ok = ok && count >= 6 && strlen(tokens[5]) == 2 && byte(tokens[5], &b);
            if (ok) {
                double v = metric_value(pid, width == 2 ? a * 256 + b : a);
                if (found && result != v) return false;
                found = true; result = v;
            }
        }
        line = end;
        while (*line == '\r' || *line == '\n') line++;
    }
    if (found) *value = result;
    return found;
}

/* ATH1 includes the K-line header and the additive checksum. A Mode 01 reply
 * fits in 11 bytes even with the separate KWP payload length byte. */
static bool kline_frame(const char *line, const char *end, obd_protocol protocol,
                        uint8_t pid, unsigned width, int *source, uint32_t *data)
{
    uint8_t bytes[11];
    unsigned count = 0;
    uint8_t checksum = 0;
    while (line < end) {
        if (isspace((unsigned char)*line)) {
            line++;
            continue;
        }
        unsigned value;
        if (count == sizeof(bytes) || end - line < 2 || !byte(line, &value)) return false;
        bytes[count++] = (uint8_t)value;
        checksum += (uint8_t)value;
        line += 2;
        if (line < end && !isspace((unsigned char)*line)) return false;
    }
    unsigned payload = 3;
    unsigned length = width + 2;
    if (count < payload + length + 1 || (uint8_t)(checksum - bytes[count - 1]) != bytes[count - 1])
        return false;
    if (protocol == OBD_PROTOCOL_ISO9141) {
        if (bytes[0] != 0x48 || bytes[1] != 0x6b) return false;
    } else {
        if ((bytes[0] & 0xc0) != 0x80 || bytes[1] != 0xf1) return false;
        unsigned reported = bytes[0] & 0x3f;
        if (reported == 0) reported = bytes[payload++];
        if (reported != length) return false;
    }
    if (count != payload + length + 1 || bytes[payload] != 0x41 || bytes[payload + 1] != pid)
        return false;
    *source = bytes[2];
    *data = 0;
    for (unsigned i = payload + 2; i < count - 1; i++) *data = (*data << 8) | bytes[i];
    return true;
}

static bool parse_kline(const char *response, obd_protocol protocol, uint8_t pid,
                        unsigned width, int *source, uint32_t *data)
{
    if (!response || !strchr(response, '>')) return false;
    int selected = -1;
    uint32_t result = 0;
    bool conflict = false;
    for (const char *line = response; *line && *line != '>';) {
        const char *end = line + strcspn(line, "\r\n>");
        int address;
        uint32_t value;
        if (kline_frame(line, end, protocol, pid, width, &address, &value) &&
            (*source < 0 || address == *source)) {
            if (address == selected) {
                if (value != result) conflict = true;
            } else if (selected < 0 || address == 0x10 || (selected != 0x10 && address < selected)) {
                selected = address;
                result = value;
                conflict = false;
            }
        }
        line = end + strspn(end, "\r\n");
    }
    if (selected < 0 || conflict) return false;
    *source = selected;
    *data = result;
    return true;
}

bool obd_parse_kline_support(const char *response, obd_protocol protocol, uint8_t page,
                            int *source, uint32_t *mask)
{
    return source && mask && (page == 0 || page == 0x20 || page == 0x40) &&
        parse_kline(response, protocol, page, 4, source, mask);
}

bool obd_parse_kline_metric(const char *response, obd_protocol protocol, uint8_t pid,
                           int source, double *value)
{
    unsigned width = metric_width(pid);
    uint32_t data;
    if (!width || !value || source < 0 || !parse_kline(response, protocol, pid, width, &source, &data))
        return false;
    *value = metric_value(pid, data);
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
    if (!response || !mask || !strchr(response, '>') || (page != 0 && page != 0x20 && page != 0x40)) return false;
    bool found = false; uint32_t result = 0;
    const char *line = response;
    while (*line && *line != '>') {
        const char *end = line;
        while (*end && *end != '\r' && *end != '\n' && *end != '>') end++;
        size_t n = (size_t)(end - line);
        if (n > 0 && n < 128) {
            char buf[128], source[4]; unsigned len, mode, pid, a,b,c,d;
            memcpy(buf,line,n); buf[n] = 0;
            if (sscanf(buf, "%3s %x %x %x %x %x %x %x", source, &len, &mode, &pid, &a, &b, &c, &d) == 8 &&
                strcmp(source,"7E8") == 0 && len == 6 && mode == 0x41 && pid == page &&
                a <= 255 && b <= 255 && c <= 255 && d <= 255) {
                uint32_t value = (a<<24) | (b<<16) | (c<<8) | d;
                if (found && result != value) return false;
                found = true; result = value;
            }
        }
        line = end; while (*line == '\r' || *line == '\n') line++;
    }
    if (found) *mask = result;
    return found;
}
