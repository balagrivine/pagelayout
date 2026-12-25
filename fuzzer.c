#include "types.h"
#include <assert.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define DEFAULT_WRITE_OPS 256
#define DEFAULT_DELETE_OPS 225

#ifndef WRITE_OPS
#define WRITE_OPS DEFAULT_WRITE_OPS
#endif

#ifndef DELETE_OPS
#define DELETE_OPS DEFAULT_DELETE_OPS
#endif

#ifndef KEY_SIZE
#define KEY_SIZE 5
#endif

#ifndef VALUE_SIZE
#define VALUE_SIZE 7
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

int *generate_unique_randoms(int n) {
    int size = n + 1;
    int *arr = malloc(size * sizeof(int));
    if (arr == NULL) {
        return NULL;
    }

    for (int i = 0; i < size; i++) {
        arr[i] = i;
    }

    // Shuffle using the Fisher-Yates algorithm
    for (int i = size - 1; i > 0; i--) {
        int j = rand() % (i + 1);

        int temp = arr[i];
        arr[i] = arr[j];
        arr[j] = temp;
    }

    return arr;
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
        page_assert_invariants(page->data);
    }

    page_header_t hdr;
    memcpy(&hdr, page->data, sizeof(page_header_t));
    int free_space_remaining = (int)hdr.upper - (int)hdr.lower;

    printf("=== Successfully inserted %zu records. "
           "===\n\tLast operation exited with return code %d.\n\tFree space "
           "remaining: %d bytes\n\tFragmented bytes: %d\n\tSlot count: %d\n",
           inserted, last_ret, free_space_remaining, (int)hdr.fragmented_bytes,
           (int)hdr.slot_count);

    // Assert that every stored key is equal to what was written at the time of
    // insertion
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

    size_t slots = (size_t)hdr.slot_count - 1;
    for (size_t i = 0; i < (size_t)slots; i++) {
        uint8_t *small_key, *small_value, *large_key, *large_value = NULL;
        uint32_t small_ksize, small_vsize, large_ksize, large_vsize = 0;

        assert(page_get_record(page, i, &small_key, &small_ksize, &small_value,
                               &small_vsize) == 0);
        assert(page_get_record(page, i + 1, &large_key, &large_ksize,
                               &large_value, &large_vsize) == 0);
        assert(small_ksize == KEY_SIZE && large_ksize == KEY_SIZE);
        int cmp = memcmp(small_key, large_key, KEY_SIZE);
        if (cmp >= 0) {
            printf("Order violation at slot %zu: %.*s >= %.*s (cmp=%d)\n", i,
                   KEY_SIZE, small_key, KEY_SIZE, large_key, cmp);
            assert(cmp < 0);
        }
    }
    free(keys);
    free(values);
    page_destroy(&page);
}

void fuzz_page_compaction(void) {
    page_t *page = NULL;
    uint64_t page_id = 1;

    assert(page_init(page_id, &page) == 0);
    assert(page != NULL);
    page_assert_invariants(page->data);

    uint8_t *keys = generate_fuzzer_workload(key);
    uint8_t *values = generate_fuzzer_workload(value);

    for (int ins = 0; ins < WRITE_OPS; ins++) {
        int ret = page_insert_record(page, keys + (ins * KEY_SIZE),
                                     values + (ins * VALUE_SIZE), KEY_SIZE,
                                     VALUE_SIZE);
        if (ret != 0) {
            break;
        }
    }

    page_header_t hdr;
    memcpy(&hdr, page->data, sizeof(page_header_t));
    double delete_slots = (double)(hdr.slot_count - 1) * 0.95;
    int *slot_ids = generate_unique_randoms((int)delete_slots);

    for (int i = 0; i < (int)delete_slots; i++) {
        assert(page_remove_record(page, (uint16_t)slot_ids[i]) == 0);
    }
    page_assert_invariants(page->data);

    memcpy(&hdr, page->data, sizeof(page_header_t));

    assert(hdr.fragmented_bytes > 0);
    page_compact(page);
    page_assert_invariants(page->data);

    // Ensure that slots remain sorted after compaction
    size_t slots = (size_t)hdr.slot_count - 1;
    size_t remaining_slots = slots - delete_slots;
    for (size_t i = 0; i < remaining_slots; i++) {
        uint8_t *small_key, *small_value, *large_key, *large_value = NULL;
        uint32_t small_ksize, small_vsize, large_ksize, large_vsize = 0;

        assert(page_get_record(page, i, &small_key, &small_ksize, &small_value,
                               &small_vsize) == 0);
        assert(page_get_record(page, i + 1, &large_key, &large_ksize,
                               &large_value, &large_vsize) == 0);
        assert(small_ksize == KEY_SIZE && large_ksize == KEY_SIZE);
        int cmp = memcmp(small_key, large_key, KEY_SIZE);
        if (cmp >= 0) {
            printf("Order violation at slot %zu: %.*s >= %.*s (cmp=%d)\n", i,
                   KEY_SIZE, small_key, KEY_SIZE, large_key, cmp);
            assert(cmp < 0);
        }
    }

    memcpy(&hdr, page->data, sizeof(page_header_t));
    assert(hdr.fragmented_bytes == 0);

    int free_space_remaining = (int)hdr.upper - (int)hdr.lower;

    printf("=== Successfully deleted %.0f records. ===\n\tFree space "
           "remaining: %d bytes\n\tSlot count: %d\n",
           delete_slots, free_space_remaining, (int)hdr.slot_count);

    free(keys);
    free(values);
    keys = NULL;
    values = NULL;
    keys = generate_fuzzer_workload(key);
    values = generate_fuzzer_workload(value);

    double new_inserts = delete_slots * 0.75;
    for (int i = 0; i < (int)new_inserts; i++) {
        assert(page_insert_record(page, keys + (i * KEY_SIZE),
                                  values + (i * VALUE_SIZE), KEY_SIZE,
                                  VALUE_SIZE) == 0);
    }
    page_assert_invariants(page->data);
    memcpy(&hdr, page->data, sizeof(page_header_t));
    assert(hdr.fragmented_bytes == 0);
    free(keys);
    free(values);
    free(slot_ids);
    page_destroy(&page);
}

int main(void) {
    srand((unsigned int)time(NULL));

    fuzz_page_insertions();
    fuzz_page_compaction();
}
