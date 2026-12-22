// Single-threaded slotted page layout to:
// • Store variable-size records with a minimal overhead.
// • Reclaim space occupied by the removed records.
// • Reference records in the page without regard to their exact locations.
#include "types.h"
#include <assert.h>
#include <inttypes.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static inline int page_compare_keys(uint8_t *key_a, uint32_t key_a_size,
                                    uint8_t *key_b, uint32_t key_b_size) {
    uint32_t min_key_len = key_a_size < key_b_size ? key_a_size : key_b_size;

    int cmp = memcmp(key_a, key_b, min_key_len);
    if (cmp != 0) {
        return cmp;
    }

    if (key_a_size < key_b_size)
        return -1;
    if (key_a_size > key_b_size)
        return 1;

    return 0;
}

void page_assert_invariants(uint8_t *page_buf) {
    assert(page_buf != NULL);
    page_header_t header;
    memcpy(&header, page_buf, sizeof(page_header_t));
    assert(header.upper - header.lower >= 0);
    assert(header.lower >= sizeof(page_header_t));
    assert(header.upper <= PAGE_SIZE);
    assert(header.upper >= header.lower);
}

int page_init(uint64_t page_id, page_t **alloc_page) {
    if (!alloc_page)
        return -1;

    page_t *new_page = calloc(1, sizeof(*new_page));
    if (!new_page) {
        return -1;
    }

    new_page->page_id = page_id;
    new_page->magic = (uint32_t)PAGE_MAGIC;

    page_header_t header = {
        .page_version = PAGE_VERSION,
        .checksum = 0,
        .lower = sizeof(page_header_t),
        .upper = PAGE_SIZE,
        .slot_count = 0,
    };

    memcpy(new_page->data, &header, sizeof(page_header_t));

    *alloc_page = new_page;
    return 0;
}

void page_destroy(page_t **page) {
    if (!page || !*page)
        return;
    free(*page);
    *page = NULL;
}

int page_insert_record(page_t *page, uint8_t *key, uint8_t *value,
                       uint32_t key_size, uint32_t value_size) {
    if (!page || !key || !value || key_size == 0 || value_size == 0) {
        return -1;
    }

    page_header_t header;
    memcpy(&header, page->data, sizeof(page_header_t));
    uint8_t *base = (uint8_t *)page->data;

    uint32_t data_size = key_size + value_size + sizeof(cell_t);
    uint32_t total_space_required =
        data_size + sizeof(cell_pointer_t) + sizeof(cell_t);

    if (header.upper - header.lower < total_space_required) {
        return -2;
    }

    header.upper -= data_size;
    uint8_t *cell = base + header.upper;

    cell_t cell_hdr = {
        .key_size = key_size,
        .value_size = value_size,
    };

    memcpy(cell, &cell_hdr, sizeof(cell_hdr));

    memcpy(cell + offsetof(cell_t, data), key, key_size);
    memcpy(cell + offsetof(cell_t, data) + key_size, value, value_size);

    cell_pointer_t cell_pointer;
    memcpy(&cell_pointer, base + header.lower, sizeof(cell_pointer));

    cell_pointer.id = header.slot_count;
    cell_pointer.offset = header.upper;
    cell_pointer.length = key_size + value_size;
    memcpy(base + header.lower, &cell_pointer, sizeof(cell_pointer));

    header.lower += sizeof(cell_pointer_t);
    header.slot_count++;

    return 0;
}

int page_remove_record(page_t *page, uint16_t slot_id) {
    if (!page)
        return -1;

    page_header_t hdr;
    memcpy(&hdr, page->data, sizeof(hdr));

    if (slot_id > hdr.slot_count) {
        return -1;
    }

    uint8_t *slot_array = page->data + sizeof(page_header_t);
    size_t entry_offset = (size_t)slot_id * sizeof(cell_pointer_t);

    cell_pointer_t slot;
    memcpy(&slot, slot_array + entry_offset, sizeof(slot));

    if (slot.id != slot_id || slot.offset == 0 || slot.length == 0) {
        return -1;
    }

    uint16_t freed_bytes = slot.length;

    if (slot.offset == hdr.upper) {
        hdr.upper += freed_bytes;
    } else {
        hdr.fragmented_bytes += freed_bytes;
    }

    slot.offset = 0;
    slot.length = 0;
    memcpy(slot_array + entry_offset, &slot, sizeof(slot));

    page->flags |= IS_DIRTY;
    memcpy(page->data, &hdr, sizeof(hdr));

    return 0;
}

int page_get_record(page_t *page, uint16_t slot_id, uint8_t **key,
                    uint32_t *key_size, uint8_t **value, uint32_t *value_size) {
    if (!page || !key || !key_size || !value || !value_size)
        return -1;

    page_header_t hdr;
    memcpy(&hdr, page->data, sizeof(hdr));

    if (slot_id > hdr.slot_count)
        return -1;

    uint8_t *slot_dir = page->data + sizeof(hdr);
    cell_pointer_t cell_ptr;

    memcpy(&cell_ptr, slot_dir + ((size_t)slot_id * sizeof(cell_ptr)),
           sizeof(cell_ptr));

    // The referenced data record was already deleted
    if (cell_ptr.id != slot_id || cell_ptr.offset == 0 || cell_ptr.length == 0)
        return -1;

    // Bounds guard against corrupted page offsets before computing payload
    // pointers
    if ((size_t)cell_ptr.offset + sizeof(cell_t) > PAGE_SIZE) {
        return -1;
    }

    uint8_t *cell_addr = page->data + cell_ptr.offset;
    cell_t cell;
    memcpy(&cell, cell_addr, sizeof(cell_t));

    if ((size_t)cell_ptr.offset + offsetof(cell_t, data) + cell.key_size +
            cell.value_size >
        PAGE_SIZE) {
        return -1;
    }

    *key_size = cell.key_size;
    *value_size = cell.value_size;
    *key = cell_addr + offsetof(cell_t, data);
    *value = *key + cell.key_size;

    return 0;
}

int page_find_slot(page_t *page, uint8_t *key, uint32_t key_size,
                   uint16_t *out_slot_id) {
    if (!page || !key || key_size == 0)
        return -1;

    page_header_t hdr;
    memcpy(&hdr, page->data, sizeof(hdr));

    const uint8_t *slot_array = page->data + sizeof(page_header_t);
    int low = 0;
    int high = (int32_t)hdr.slot_count;

    while (low <= high) {
        int mid = low + (high - low) / 2;

        cell_pointer_t cell_ptr;
        memcpy(&cell_ptr, slot_array + (mid * sizeof(cell_ptr)),
               sizeof(cell_ptr));

        uint8_t *cell_addr = page->data + cell_ptr.offset;
        cell_t cell;

        memcpy(&cell, cell_addr, sizeof(cell));
        uint8_t *cell_key = cell_addr + offsetof(cell_t, data);

        int cmp = page_compare_keys(key, key_size, cell_key, cell.key_size);
        if (cmp == 0) {
            *out_slot_id = (uint16_t)mid;
            return 0;
        }

        if (cmp < 0)
            high = mid - 1;
        else
            low = mid + 1;
    }

    *out_slot_id = low;
    return RECORD_NOT_FOUND;
}

int page_update_record(page_t *page, uint16_t slot_id, uint8_t *value,
                       uint32_t value_size) {
    if (!page || !value || value_size == 0) {
        return -1;
    }

    page_header_t hdr;
    memcpy(&hdr, page->data, sizeof(page_header_t));

    if (slot_id > hdr.slot_count) {
        return -1;
    }

    uint8_t *slot_array = page->data + sizeof(page_header_t);

    cell_pointer_t cell_ptr;
    memcpy(&cell_ptr, slot_array + ((size_t)slot_id * sizeof(cell_pointer_t)),
           sizeof(cell_pointer_t));

    if (cell_ptr.offset == 0 || cell_ptr.length == 0) {
        return -1;
    }

    uint32_t key_size = cell_ptr.length - value_size;

    uint8_t *cell_addr = (uint8_t *)page->data + cell_ptr.offset;

    memcpy(cell_addr + offsetof(cell_t, value_size), &value_size,
           sizeof(uint32_t));
    memcpy(cell_addr + offsetof(cell_t, data) + key_size, value, value_size);

    return 0;
}
