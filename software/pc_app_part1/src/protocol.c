#include "protocol.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int hex_nibble(char c)
{
    if ((c >= '0') && (c <= '9')) return (int)(c - '0');
    if ((c >= 'A') && (c <= 'F')) return (int)(c - 'A' + 10);
    if ((c >= 'a') && (c <= 'f')) return (int)(c - 'a' + 10);
    return -1;
}

static bool parse_hex_byte(const char *s, uint8_t *out)
{
    if ((s == NULL) || (out == NULL) || (s[0] == '\0') || (s[1] == '\0') || (s[2] != '\0')) {
        return false;
    }
    int hi = hex_nibble(s[0]);
    int lo = hex_nibble(s[1]);
    if ((hi < 0) || (lo < 0)) {
        return false;
    }
    *out = (uint8_t)((hi << 4) | lo);
    return true;
}

uint8_t proto_calc_checksum(const char *body)
{
    uint8_t cs = 0U;
    if (body == NULL) {
        return 0U;
    }
    for (size_t i = 0; body[i] != '\0'; i++) {
        cs ^= (uint8_t)body[i];
    }
    return cs;
}

int proto_build_command(char *out_buf, size_t out_size, const char *cmd_body)
{
    if ((out_buf == NULL) || (cmd_body == NULL) || (out_size < 8U)) {
        return -1;
    }
    uint8_t cs = proto_calc_checksum(cmd_body);
    int n = snprintf(out_buf, out_size, "$%s*%02X\r\n", cmd_body, (unsigned int)cs);
    if ((n < 0) || ((size_t)n >= out_size)) {
        return -1;
    }
    return n;
}

int proto_build_corrupt_command(char *out_buf, size_t out_size, const char *cmd_body)
{
    if ((out_buf == NULL) || (cmd_body == NULL) || (out_size < 8U)) {
        return -1;
    }
    uint8_t bad_cs = (uint8_t)(proto_calc_checksum(cmd_body) ^ 0xFFU);
    int n = snprintf(out_buf, out_size, "$%s*%02X\r\n", cmd_body, (unsigned int)bad_cs);
    if ((n < 0) || ((size_t)n >= out_size)) {
        return -1;
    }
    return n;
}

static bool parse_ble_payload_hex(const char *s, uint8_t out[PROTO_BLE_PAYLOAD_LEN])
{
    if ((s == NULL) || (out == NULL) || (strlen(s) != (PROTO_BLE_PAYLOAD_LEN * 2U))) {
        return false;
    }
    for (size_t i = 0; i < PROTO_BLE_PAYLOAD_LEN; i++) {
        int hi = hex_nibble(s[i * 2U]);
        int lo = hex_nibble(s[i * 2U + 1U]);
        if ((hi < 0) || (lo < 0)) {
            return false;
        }
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return true;
}

static int16_t round_to_i16(float val)
{
    return (int16_t)((val >= 0.0f) ? (val + 0.5f) : (val - 0.5f));
}

static uint16_t round_to_u16(float val)
{
    if (val <= 0.0f) return 0U;
    return (uint16_t)(val + 0.5f);
}

void proto_format_ble_payload(const uint8_t bytes[PROTO_BLE_PAYLOAD_LEN],
                              char *hex_out, size_t hex_size,
                              char *dec_out, size_t dec_size)
{
    if (bytes == NULL) {
        return;
    }
    if ((hex_out != NULL) && (hex_size > 0U)) {
        snprintf(hex_out, hex_size,
                 "%02X %02X %02X %02X %02X %02X %02X %02X",
                 (unsigned int)bytes[0], (unsigned int)bytes[1],
                 (unsigned int)bytes[2], (unsigned int)bytes[3],
                 (unsigned int)bytes[4], (unsigned int)bytes[5],
                 (unsigned int)bytes[6], (unsigned int)bytes[7]);
    }
    if ((dec_out != NULL) && (dec_size > 0U)) {
        snprintf(dec_out, dec_size,
                 "%u %u %u %u %u %u %u %u",
                 (unsigned int)bytes[0], (unsigned int)bytes[1],
                 (unsigned int)bytes[2], (unsigned int)bytes[3],
                 (unsigned int)bytes[4], (unsigned int)bytes[5],
                 (unsigned int)bytes[6], (unsigned int)bytes[7]);
    }
}

void proto_build_ble_payload_from_sample(sensor_sample_t *s)
{
    if (s == NULL) {
        return;
    }
    int16_t  ble_aht_t = (s->aht_ok && ((s->sensor_mask & 0x01U) != 0U)) ? round_to_i16(s->aht_temp * 100.0f)  : 0;
    uint16_t ble_aht_h = (s->aht_ok && ((s->sensor_mask & 0x02U) != 0U)) ? round_to_u16(s->aht_hum * 100.0f)   : 0U;
    uint16_t ble_bmp_p = (s->bmp_ok && ((s->sensor_mask & 0x04U) != 0U)) ? round_to_u16(s->bmp_press * 10.0f)  : 0U;
    int16_t  ble_bmp_t = (s->bmp_ok && ((s->sensor_mask & 0x08U) != 0U)) ? round_to_i16(s->bmp_temp * 100.0f)  : 0;

    s->ble_payload[0] = (uint8_t)((uint16_t)ble_aht_t & 0xFFU);
    s->ble_payload[1] = (uint8_t)(((uint16_t)ble_aht_t >> 8) & 0xFFU);
    s->ble_payload[2] = (uint8_t)(ble_aht_h & 0xFFU);
    s->ble_payload[3] = (uint8_t)((ble_aht_h >> 8) & 0xFFU);
    s->ble_payload[4] = (uint8_t)(ble_bmp_p & 0xFFU);
    s->ble_payload[5] = (uint8_t)((ble_bmp_p >> 8) & 0xFFU);
    s->ble_payload[6] = (uint8_t)((uint16_t)ble_bmp_t & 0xFFU);
    s->ble_payload[7] = (uint8_t)(((uint16_t)ble_bmp_t >> 8) & 0xFFU);

    proto_format_ble_payload(s->ble_payload,
                             s->payload_hex, sizeof(s->payload_hex),
                             s->payload_dec, sizeof(s->payload_dec));
}

static bool parse_data_body(const char *body, sensor_sample_t *d)
{
    unsigned long id = 0, period = 0, ble_int = 0;
    unsigned int filter = 0, mask = 0;
    int alert = 0, aht_ok = 1, bmp_ok = 1;
    float at = 0.0f, ah = 0.0f, bp = 0.0f, bt = 0.0f, ba = 0.0f;
    char payload_raw[32] = {0};

    /* Hỗ trợ chuẩn 15 trường (có 8B BLE payload hex16), 14 trường (aht_ok, bmp_ok) và 12 trường */
    int matched = sscanf(body,
                         "DATA,%lu,%f,%f,%f,%f,%f,%lu,%lu,%u,%u,%d,%d,%d,%16[0-9A-Fa-f]",
                         &id, &at, &ah, &bp, &bt, &ba,
                         &period, &ble_int, &filter, &mask,
                         &alert, &aht_ok, &bmp_ok, payload_raw);
    if ((matched != 14) && (matched != 13) && (matched != 11)) {
        return false;
    }

    if ((period < 200UL) || (period > 60000UL) ||
        (ble_int < 20UL) || (ble_int > 10240UL) ||
        (filter > 3U) || (mask < 1U) || (mask > 15U)) {
        return false;
    }

    d->sample_id           = (uint32_t)id;
    d->aht_temp            = at;
    d->aht_hum             = ah;
    d->bmp_press           = bp;
    d->bmp_temp            = bt;
    d->bmp_alt             = ba;
    d->sample_period_ms    = (uint32_t)period;
    d->ble_adv_interval_ms = (uint32_t)ble_int;
    d->filter_mode         = (uint8_t)filter;
    d->sensor_mask         = (uint8_t)mask;
    d->temp_alert          = (alert != 0);
    d->aht_ok              = (matched >= 13) ? (aht_ok != 0) : true;
    d->bmp_ok              = (matched >= 13) ? (bmp_ok != 0) : true;

    if ((matched == 14) && parse_ble_payload_hex(payload_raw, d->ble_payload)) {
        proto_format_ble_payload(d->ble_payload,
                                 d->payload_hex, sizeof(d->payload_hex),
                                 d->payload_dec, sizeof(d->payload_dec));
    } else {
        proto_build_ble_payload_from_sample(d);
    }
    return true;
}

static bool parse_cfg_body(const char *body, mcu_config_t *cfg)
{
    unsigned long period = 0, ble_int = 0;
    unsigned int filter = 0, mask = 0, stream = 0;
    float thresh = 0.0f;
    char name[PROTO_DEVICE_NAME_MAX + 1] = {0};

    int matched = sscanf(body,
                         "CFG,PERIOD=%lu,BLE_INT=%lu,FILTER=%u,MASK=%u,STREAM=%u,THRESH=%f,NAME=%14[^\r\n*]",
                         &period, &ble_int, &filter, &mask, &stream, &thresh, name);
    if (matched != 7) {
        return false;
    }

    cfg->sample_period_ms    = (uint32_t)period;
    cfg->ble_adv_interval_ms = (uint32_t)ble_int;
    cfg->filter_mode         = (uint8_t)filter;
    cfg->sensor_mask         = (uint8_t)mask;
    cfg->stream_uart_enable  = (stream != 0U);
    cfg->temp_alert_thresh   = thresh;
    snprintf(cfg->device_name, sizeof(cfg->device_name), "%s", name);
    cfg->synced              = true;
    return true;
}

proto_frame_type_t proto_parse_line(const char *raw_line, proto_parsed_frame_t *out)
{
    if ((raw_line == NULL) || (out == NULL)) {
        return FRAME_NONE;
    }
    memset(out, 0, sizeof(*out));

    char buf[PROTO_MAX_FRAME_LEN];
    snprintf(buf, sizeof(buf), "%s", raw_line);

    size_t len = strlen(buf);
    while ((len > 0U) && ((buf[len - 1U] == '\r') || (buf[len - 1U] == '\n'))) {
        buf[--len] = '\0';
    }
    if (len == 0U) {
        out->type = FRAME_NONE;
        return FRAME_NONE;
    }

    /* Các dòng log chẩn đoán tự do từ MCU (SCAN:I2C, TEST:SPI, banner boot...) */
    if (buf[0] != '$') {
        out->type = FRAME_TEXT_LOG;
        snprintf(out->text, sizeof(out->text), "%s", buf);
        return FRAME_TEXT_LOG;
    }

    /* Khung giao thức bắt buộc có dạng $<BODY>*<XX> */
    char *star = strrchr(buf + 1, '*');
    if (star == NULL) {
        out->type = FRAME_MALFORMED;
        snprintf(out->text, sizeof(out->text), "%s", buf);
        return FRAME_MALFORMED;
    }

    uint8_t rx_cs = 0U;
    if (!parse_hex_byte(star + 1, &rx_cs)) {
        out->type = FRAME_BAD_CHECKSUM;
        snprintf(out->text, sizeof(out->text), "%s", buf);
        return FRAME_BAD_CHECKSUM;
    }

    *star = '\0';
    const char *body = buf + 1;
    uint8_t calc_cs = proto_calc_checksum(body);
    if (calc_cs != rx_cs) {
        out->type = FRAME_BAD_CHECKSUM;
        snprintf(out->text, sizeof(out->text),
                 "calc=0x%02X != recv=0x%02X (%s)",
                 (unsigned int)calc_cs, (unsigned int)rx_cs, body);
        return FRAME_BAD_CHECKSUM;
    }

    if (strncmp(body, "DATA,", 5) == 0) {
        if (parse_data_body(body, &out->data)) {
            out->type = FRAME_DATA;
            return FRAME_DATA;
        }
        out->type = FRAME_MALFORMED;
        snprintf(out->text, sizeof(out->text), "%s", body);
        return FRAME_MALFORMED;
    }

    if (strncmp(body, "CFG,", 4) == 0) {
        if (parse_cfg_body(body, &out->cfg)) {
            out->type = FRAME_CFG;
            return FRAME_CFG;
        }
        out->type = FRAME_MALFORMED;
        snprintf(out->text, sizeof(out->text), "%s", body);
        return FRAME_MALFORMED;
    }

    if (strncmp(body, "ACK,", 4) == 0) {
        out->type = FRAME_ACK;
        snprintf(out->text, sizeof(out->text), "%s", body + 4);
        return FRAME_ACK;
    }

    if (strncmp(body, "ERR,", 4) == 0) {
        out->type = FRAME_ERR;
        snprintf(out->text, sizeof(out->text), "%s", body + 4);
        return FRAME_ERR;
    }

    if (strncmp(body, "PONG,", 5) == 0) {
        out->type = FRAME_PONG;
        snprintf(out->text, sizeof(out->text), "%s", body + 5);
        return FRAME_PONG;
    }

    out->type = FRAME_MALFORMED;
    snprintf(out->text, sizeof(out->text), "%s", body);
    return FRAME_MALFORMED;
}

const char *proto_filter_name(uint8_t mode)
{
    switch (mode) {
        case 0: return "RAW";
        case 1: return "MovAvg(5)";
        case 2: return "EMA(0.3)";
        case 3: return "Median(3)";
        default: return "UNKNOWN";
    }
}
