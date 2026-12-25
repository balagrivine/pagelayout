#include "types.h"
#include <assert.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static inline uint8_t *generate_random_key(uint32_t key_size) {
    uint8_t *buf = (uint8_t *)malloc(key_size);
    if (!buf)
        return NULL;

    const char charset[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
    size_t charset_size = sizeof(charset) - 1;

    for (size_t i = 0; i < key_size; i++) {
        buf[i] = (uint8_t)charset[rand() % (int)charset_size];
    }

    return buf;
}

void test_page_init(void) {
    typedef struct {
        const char *name;
        uint64_t page_id;
        page_t *page;
        int expected_rc;
        int expected_free_space_rem;
        int expected_page_id;
        uint8_t success;
    } TestCase;

    TestCase cases[] = {
        {
            .name = "creates a new page when correct args are passed",
            .page_id = 124,
            .expected_rc = 0,
            .success = 1,
        },
    };

    size_t num_cases = sizeof(cases) / sizeof(cases[0]);

    for (size_t i = 0; i < num_cases; i++) {
        TestCase tc = cases[i];

        page_t *page = NULL;
        int ret = page_init(tc.page_id, &page);
        if (ret != tc.expected_rc) {
            fprintf(stderr, "[FAIL %s\n] -- Expected %d as return code, got %d",
                    tc.name, tc.expected_rc, ret);
            exit(1);
        }

        if (tc.success) {
            assert(page != NULL);
            page_header_t header;
            memcpy(&header, page->data, sizeof(page_header_t));

            assert(header.lower ==
                   sizeof(page_header_t)); // Next offset should be right
                                           // past the sizeof the header

            assert(page->page_id == tc.page_id);
            page_assert_invariants(page->data);
        }

        page_destroy(&page);
    }
}

void test_page_insert_record(void) {
    typedef struct {
        const char *name;
        uint8_t success;
        uint8_t *key;
        uint32_t key_size;
        uint8_t *value;
        uint32_t value_size;
        int expected_rc;
    } TestCase;

    TestCase cases[] = {
        {
            .name = "inserts a record into the page when enough free space in "
                    "available",
            .success = 1,
            .key = generate_random_key(13),
            .key_size = 13,
            .value = generate_random_key(26),
            .value_size = 26,
            .expected_rc = 0,
        },
        {
            .name =
                "fails when you insert a record greater than available space",
            .success = 0,
            .key = generate_random_key(4 * 1024),
            .key_size = 4 * 1024, // 4kb
            .value = generate_random_key(5 * 1024),
            .value_size = 5 * 1024, // 5kb
            .expected_rc = -2,
        },
        {
            .name = "fails on invalid arguments passed",
            .success = 0,
            .key = generate_random_key(15),
            .key_size = 0,
            .value = generate_random_key(7),
            .value_size = 7,
            .expected_rc = -1,
        },
    };

    size_t num_cases = sizeof(cases) / sizeof(cases[0]);

    page_t *page = NULL;
    uint16_t slot_count = 0;

    for (size_t i = 0; i < num_cases; i++) {
        TestCase tc = cases[i];

        assert(page_init(1, &page) == 0);
        assert(page != NULL);

        int ret = page_insert_record(page, tc.key, tc.value, tc.key_size,
                                     tc.value_size);
        if (ret != tc.expected_rc) {
            fprintf(stderr,
                    "[FAIL %s\n] -- Expected %d as return code, got %d\n",
                    tc.name, tc.expected_rc, ret);
            exit(1);
        }

        if (tc.success) {
            slot_count++;
            page_header_t hdr;
            memcpy(&hdr, page->data, sizeof(page_header_t));

            assert(hdr.slot_count == slot_count);
        }

        page_assert_invariants(page->data);
        page_destroy(&page);
        free(tc.key);
        free(tc.value);
    }
}

void test_page_remove_record(void) {
#define KEY_SIZE 13
#define VALUE_SIZE 17
    typedef struct {
        char *name;
        uint8_t success;
        uint8_t *key;
        uint32_t key_size;
        uint8_t *value;
        uint32_t value_size;
        int expected_ret;
        uint8_t record_exists;
        uint16_t slot_id;
    } TestCase;

    TestCase cases[] = {
        {
            .name = "succeeds when a record that exists is removed",
            .success = 1,
            .key = generate_random_key((uint32_t)KEY_SIZE),
            .key_size = (uint32_t)KEY_SIZE,
            .value = generate_random_key((uint32_t)VALUE_SIZE),
            .value_size = (uint32_t)VALUE_SIZE,
            .expected_ret = 0,
            .record_exists = 1,
        },
        {
            .name = "fails to delete a record when an invalid/corrupt slot id "
                    "is provided",
            .success = 0,
            .key = generate_random_key((uint32_t)KEY_SIZE),
            .key_size = (uint32_t)KEY_SIZE,
            .value = generate_random_key((uint32_t)VALUE_SIZE),
            .value_size = (uint32_t)VALUE_SIZE,
            .expected_ret = -1,
            .record_exists = 0,
            .slot_id = UINT16_MAX,
        },
    };

    size_t num_cases = sizeof(cases) / sizeof(cases[0]);

    page_t *page = NULL;
    page_init(1, &page);
    assert(page != NULL);
    page_assert_invariants(page->data);

    for (size_t i = 0; i < num_cases; i++) {
        TestCase tc = cases[i];

        if (tc.record_exists) {
            assert(page_insert_record(page, tc.key, tc.value, tc.key_size,
                                      tc.value_size) == 0);
            page_assert_invariants(page->data);

            uint16_t target_slot_id = 0;
            assert(page_find_slot(page, tc.key, tc.key_size, &target_slot_id) ==
                   0);

            int ret = page_remove_record(page, target_slot_id);
            if (ret != tc.expected_ret) {
                fprintf(stderr,
                        "[FAIL %s\n] -- Expected %d as return code, got %d\n",
                        tc.name, tc.expected_ret, ret);
                exit(1);
            };
            page_assert_invariants(page->data);
            // Fails when you try to delete the already removed record
            assert(page_remove_record(page, target_slot_id) == -1);

            assert(page_find_slot(page, tc.key, tc.key_size, &target_slot_id) ==
                   0);
            cell_pointer_t target_slot;
            size_t offset = sizeof(page_header_t) +
                            ((size_t)target_slot_id * sizeof(cell_pointer_t));
            memcpy(&target_slot, page->data + offset, sizeof(cell_pointer_t));
            assert(target_slot.is_deleted);
        } else {
            int ret = page_remove_record(page, tc.slot_id);
            if (ret != tc.expected_ret) {
                fprintf(stderr,
                        "[FAIL %s\n] -- Expected %d as return code, got %d\n",
                        tc.name, tc.expected_ret, ret);
                exit(1);
            };
        }
        free(tc.key);
        free(tc.value);
    }
    page_destroy(&page);
}

void test_page_get_record(void) {
#define KEY_SIZE 13
#define VALUE_SIZE 17
    typedef struct {
        char *name;
        uint8_t success;
        uint8_t *key;
        uint32_t key_size;
        uint8_t *value;
        uint32_t value_size;
        int expected_ret;
    } TestCase;

    TestCase cases[] = {
        {
            .name = "successfully returns the page record when it exists in "
                    "the page",
            .success = 1,
            .key = generate_random_key((uint32_t)KEY_SIZE),
            .key_size = (uint32_t)KEY_SIZE,
            .value = generate_random_key((uint32_t)VALUE_SIZE),
            .value_size = (uint32_t)VALUE_SIZE,
            .expected_ret = 0,
        },
    };

    size_t num_cases = sizeof(cases) / sizeof(cases[0]);

    page_t *page = NULL;
    page_init(1, &page);
    assert(page != NULL);
    page_assert_invariants(page->data);

    for (size_t i = 0; i < num_cases; i++) {
        TestCase tc = cases[i];

        assert(page_insert_record(page, tc.key, tc.value, tc.key_size,
                                  tc.value_size) == 0);
        page_assert_invariants(page->data);

        uint16_t target_slot_id = 0;
        assert(page_find_slot(page, tc.key, tc.key_size, &target_slot_id) == 0);

        uint8_t *key;
        uint8_t *value;
        uint32_t key_size, value_size = 0;
        int ret = page_get_record(page, target_slot_id, &key, &key_size, &value,
                                  &value_size);
        if (ret != tc.expected_ret) {
            fprintf(stderr,
                    "[FAIL %s\n] -- Expected %d as return code, got %d\n",
                    tc.name, tc.expected_ret, ret);
            exit(1);
        };
        assert(memcmp(key, tc.key, key_size) == 0);
        assert(memcmp(value, tc.value, value_size) == 0);

        page_assert_invariants(page->data);
        assert(page_remove_record(page, target_slot_id) == 0);

        assert(page_get_record(page, target_slot_id, &key, &key_size, &value,
                               &value_size) == -1);

        free(tc.key);
        free(tc.value);
    }

    page_destroy(&page);
}

int main(void) {
    srand((unsigned int)time(NULL));

    test_page_init();
    test_page_insert_record();
    test_page_remove_record();
    test_page_get_record();
    fprintf(stdout, "SUCCESS\n");
}
