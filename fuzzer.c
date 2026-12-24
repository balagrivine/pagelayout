#include "types.h"
#include <assert.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define DEFAULT_WRITE_OPS 10000

#ifndef WRITE_OPS
#define WRITE_OPS DEFAULT_WRITE_OPS
#endif

#ifndef KEY_SIZE
#define KEY_SIZE 13
#endif

#ifndef VALUE_SIZE
#define VALUE_SIZE 17
#endif

typedef enum {
    key = 0,
    value = 1,
} entity_type;

uint8_t *generate_fuzzer_workload(entity_type type) {
    size_t size = (type == key) ? KEY_SIZE : VALUE_SIZE;

    uint8_t *buf = (uint8_t *)calloc(WRITE_OPS, size);
    if (!buf)
        return NULL;

    const char charset[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
    size_t charset_size = sizeof(charset) - 1;

    for (size_t i = 0; i < WRITE_OPS * size; i++) {
        buf[i] = (uint8_t)charset[rand() % (int)charset_size];
    }

    return buf;
}

void fuzz_page_insertions(void) {
    page_t *page = NULL;
    uint64_t page_id = 1;
    size_t inserted = 0;

    assert(page_init(page_id, &page) == 0);
    assert(page != NULL);
    page_assert_invariants(page->data);

    uint8_t *keys = generate_fuzzer_workload(key);
    uint8_t *values = generate_fuzzer_workload(value);

    int last_ret = 0;
    for (size_t i = 0; i < WRITE_OPS; i++) {
        int ret =
            page_insert_record(page, keys + (i * KEY_SIZE),
                               values + (i * VALUE_SIZE), KEY_SIZE, VALUE_SIZE);
        if (ret == 0) {
            inserted++;
        } else {
            last_ret = ret;
            break;
        }
    }

    page_header_t hdr;
    memcpy(&hdr, page->data, sizeof(page_header_t));
    int free_space_remaining = (int)hdr.upper - (int)hdr.lower;

    printf("=== Successfully inserted %zu records. "
           "===\n\tLast operation exited with return code %d.\n\tFree space "
           "remaining: %d bytes\n\tFragmented bytes: %d\n\tSlot count: %d\n",
           inserted, last_ret, free_space_remaining, (int)hdr.fragmented_bytes,
           (int)hdr.slot_count);

    page_assert_invariants(page->data);

    for (size_t i = 0; i < inserted; i++) {
        uint8_t *expected_key = keys + (i * KEY_SIZE);
        uint8_t *expected_value = values + (i * VALUE_SIZE);

        uint16_t slot_id = 0;
        assert(page_find_slot(page, expected_key, KEY_SIZE, &slot_id) == 0);

        uint8_t *stored_key, *stored_value = NULL;
        uint32_t stored_ksize, stored_vsize = 0;
        assert(page_get_record(page, slot_id, &stored_key, &stored_ksize,
                               &stored_value, &stored_vsize) == 0);

        assert(memcmp(stored_key, expected_key, KEY_SIZE) == 0);
        assert(memcmp(stored_value, expected_value, VALUE_SIZE) == 0);
    }
    free(keys);
    free(values);
    page_destroy(&page);
}

int main(void) {
    srand((unsigned int)time(NULL));

    fuzz_page_insertions();
}
