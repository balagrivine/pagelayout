#ifndef __CODEC_H__
#define __CODEC_H__

#include <stdint.h>
#include <string.h>
#include <stdlib.h>

#include "types.h"

static inline void encode_uint16_be(uint8_t *buf, uint16_t val) {
    buf[0] = val >> 8;
    buf[1] = val;
}

static inline void encode_uint32_be(uint8_t *buf, uint32_t val) {
    buf[0] = val >> 24;
    buf[1] = val >> 16;
    buf[2] = val >> 8;
    buf[3] = val;
}

static inline uint32_t decode_uint32_be(uint8_t *buf) {
    return (uint32_t)buf[0] << 24 | (uint32_t)buf[1] << 16 | (uint32_t)buf[2] |
           (uint32_t)buf[3];
}

static inline uint16_t decode_uint16_be(uint8_t *buf) {
    return (uint16_t)buf[0] << 8 | (uint16_t)buf[1];
}

static inline void encode_be_cell_pointer(const cell_pointer_t *src,
                                          uint8_t *buf) {
    encode_uint16_be(buf, src->id);
    buf += 2;
    encode_uint16_be(buf, src->length);
    buf += 2;
    encode_uint16_be(buf, src->offset);
    buf += 2;
}

static inline void decode_be_cell_offset(cell_pointer_t *dst, uint8_t *buf) {
    if (!dst)
        return;
    dst->id = decode_uint16_be(buf);
    buf += 2;
    dst->length = decode_uint16_be(buf);
    buf += 2;
    dst->offset = decode_uint16_be(buf);
}

static inline void encode_cell(cell_t cell, uint8_t *buf) {
    encode_uint32_be(buf, cell.key_size);
    buf += 4;
    encode_uint32_be(buf, cell.value_size);
    buf += 4;
    memcpy(buf, cell.data, cell.key_size);
    buf += 4;
    memcpy(buf, cell.data + cell.key_size, cell.value_size);
    buf += 4;
}

static inline void decode_cell(cell_t *cell, uint8_t *buf) {
    if (!cell)
        return;

    cell->key_size = decode_uint32_be(buf);
    buf += 4;
    cell->value_size = decode_uint32_be(buf);
    buf += 4;

    memcpy(cell->data, buf, cell->key_size);
    buf += 4;

        return;
    memcpy(cell->data + cell->key_size, buf, cell->value_size);
    buf += 4;
}

static inline void encode_be_header(const page_header_t *hdr, uint8_t *out) {
    if (!hdr || !out) return;
    encode_uint16_be(out, hdr->fragmented_bytes);
    out += 2;
    encode_uint16_be(out, hdr->page_version);
    out += 2;
    encode_uint16_be(out, hdr->checksum);
    out += 2;
    encode_uint16_be(out, hdr->lower);
    out += 2;
    encode_uint16_be(out, hdr->upper);
    out += 2;
    encode_uint16_be(out, hdr->slot_count);
    out += 2;
}
#endif /* __CODEC_H__ */
