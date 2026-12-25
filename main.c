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

static inline void page_read_header(const uint8_t *base, page_header_t *hdr) {
    memcpy(hdr, base, sizeof(page_header_t));
}

static inline void page_write_header(uint8_t *base, page_header_t *hdr) {
    memcpy(base, hdr, sizeof(page_header_t));
}

static inline void page_read_cell_pointer(const uint8_t *base, uint16_t slot_id,
                                          cell_pointer_t *ptr) {
    const uint8_t *slot_array = base + sizeof(page_header_t);
    size_t cell_offset = (size_t)slot_id * sizeof(cell_pointer_t);

    memcpy(ptr, slot_array + cell_offset, sizeof(cell_pointer_t));
}

static inline void page_write_cell_pointer(uint8_t *base, uint16_t slot_id,
                                           cell_pointer_t *ptr) {
    uint8_t *slot_array = base + sizeof(page_header_t);
    size_t cell_offset = (size_t)slot_id * sizeof(cell_pointer_t);

    memcpy(slot_array + cell_offset, ptr, sizeof(cell_pointer_t));
}

static inline void page_read_cell(cell_t *cell, uint8_t *base,
                                  uint16_t offset) {
    uint8_t *cell_addr = base + offset;
    memcpy(&cell->key_size, cell_addr, sizeof(cell->key_size));
    memcpy(&cell->value_size, cell_addr + sizeof(cell->key_size),
           sizeof(cell->value_size));
    cell->data = cell_addr + offsetof(cell_t, data);
}

static inline void page_write_cell(uint8_t *base, uint32_t key_size,
                                   uint32_t value_size, uint8_t *key,
                                   uint8_t *value) {
    cell_t cell = {
        .key_size = key_size,
        .value_size = value_size,
    };

    memcpy(base, &cell, sizeof(cell_t));

    memcpy(base + offsetof(cell_t, data), key, key_size);
    memcpy(base + offsetof(cell_t, data) + key_size, value, value_size);
}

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
    page_read_header(page->data, &header);

    uint8_t *base = (uint8_t *)page->data;

    uint32_t data_size = key_size + value_size + sizeof(cell_t);
    uint32_t total_space_required = data_size + sizeof(cell_pointer_t);
    uint32_t total_free_space =
        ((uint32_t)header.upper - (uint32_t)header.lower) +
        (uint32_t)header.fragmented_bytes;
    uint32_t contiguous_free_space = header.upper - header.lower;

    if (total_free_space < total_space_required) {
        return -2;
    }

    if (contiguous_free_space < total_space_required) {
        if (page_compact(page) != 0) {
            return -1;
        }
    }

    uint16_t insertion_slot = 0;
    int ret = page_find_slot(page, key, key_size, &insertion_slot);
    if (ret == -1) {
        return -1;
    } else if (ret == 0) {
        return RECORD_EXISTS;
    }

    if (insertion_slot > header.slot_count) {
        return -1;
    }

    header.upper -= data_size;
    uint8_t *cell_address = base + header.upper;

    page_write_cell(cell_address, key_size, value_size, key, value);

    uint8_t *slots = base + sizeof(page_header_t);
    size_t slot_stride = sizeof(cell_pointer_t);

    if (insertion_slot < header.slot_count) {
        memmove(slots + (insertion_slot + 1) * slot_stride,
                slots + (insertion_slot * slot_stride),
                (header.slot_count - insertion_slot) * slot_stride);
    }

    cell_pointer_t cell_ptr = {
        .offset = header.upper,
        .length = key_size + value_size,
    };

    page_write_cell_pointer(page->data, insertion_slot, &cell_ptr);

    header.lower += sizeof(cell_pointer_t);
    header.slot_count++;

    page_write_header(page->data, &header);

    return 0;
}

int page_remove_record(page_t *page, uint16_t slot_id) {
    if (!page)
        return -1;

    page_header_t hdr;
    page_read_header(page->data, &hdr);

    if (slot_id > hdr.slot_count) {
        return -1;
    }

    cell_pointer_t slot;
    page_read_cell_pointer(page->data, slot_id, &slot);

    if (slot.is_deleted) {
        return -1;
    }

    uint16_t freed_bytes = slot.length;

    if (slot.offset == hdr.upper) {
        hdr.upper += freed_bytes;
    } else {
        hdr.fragmented_bytes += freed_bytes;
    }

    slot.is_deleted |= 1;
    page_write_cell_pointer(page->data, slot_id, &slot);

    page->is_dirty |= IS_DIRTY;
    memcpy(page->data, &hdr, sizeof(hdr));

    return 0;
}

int page_get_record(page_t *page, uint16_t slot_id, uint8_t **key,
                    uint32_t *key_size, uint8_t **value, uint32_t *value_size) {
    if (!page || !key || !key_size || !value || !value_size)
        return -1;

    page_header_t hdr;
    page_read_header(page->data, &hdr);

    if (slot_id > hdr.slot_count) {
        return -1;
    }

    cell_pointer_t cell_ptr;
    page_read_cell_pointer(page->data, slot_id, &cell_ptr);

    if (cell_ptr.is_deleted) {
        return -1;
    }

    // Bounds guard against corrupted page offsets before computing payload
    // pointers
    if ((size_t)cell_ptr.offset + sizeof(cell_t) > PAGE_SIZE) {
        return -1;
    }

    cell_t cell;
    page_read_cell(&cell, page->data, cell_ptr.offset);

    if ((size_t)cell_ptr.offset + offsetof(cell_t, data) + cell.key_size +
            cell.value_size >
        PAGE_SIZE) {
        return -1;
    }

    *key_size = cell.key_size;
    *value_size = cell.value_size;
    uint8_t *cell_addr = page->data + cell_ptr.offset;
    *key = cell_addr + offsetof(cell_t, data);
    *value = *key + cell.key_size;

    return 0;
}

int page_find_slot(page_t *page, uint8_t *key, uint32_t key_size,
                   uint16_t *out_slot_id) {
    if (!page || !key || key_size == 0 || !out_slot_id)
        return -1;

    page_header_t hdr;
    page_read_header(page->data, &hdr);

    int low = 0;
    int high = (int32_t)hdr.slot_count - 1;

    while (low <= high) {
        int mid = low + (high - low) / 2;

        cell_pointer_t cell_ptr;
        page_read_cell_pointer(page->data, mid, &cell_ptr);

        cell_t cell;
        page_read_cell(&cell, page->data, cell_ptr.offset);

        int cmp = page_compare_keys(key, key_size, cell.data, cell.key_size);
        if (cmp == 0) {
            *out_slot_id = (uint16_t)mid;
            return 0;
        }

        if (cmp < 0)
            high = mid - 1;
        else
            low = mid + 1;
    }

    *out_slot_id = (uint16_t)low;
    return RECORD_NOT_FOUND;
}

int page_update_record(page_t *page, uint16_t slot_id, uint8_t *value,
                       uint32_t value_size) {
    if (!page || !value || value_size == 0) {
        return -1;
    }

    page_header_t hdr;
    page_read_header(page->data, &hdr);

    if (slot_id > hdr.slot_count) {
        return -1;
    }

    cell_pointer_t cell_ptr;
    page_read_cell_pointer(page->data, slot_id, &cell_ptr);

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

int page_compact(page_t *page) {
    if (!page) {
        return -1;
    }

    page_header_t hdr;
    page_read_header(page->data, &hdr);

    if (hdr.fragmented_bytes == 0) {
        return 0;
    }

    uint8_t scratch[PAGE_SIZE];
    memset(scratch, 0, PAGE_SIZE);

    uint16_t upper = PAGE_SIZE;
    uint16_t live_count = 0;

    for (uint16_t i = 0; i < hdr.slot_count; i++) {
        cell_pointer_t ptr;
        page_read_cell_pointer(page->data, i, &ptr);

        if (ptr.is_deleted) {
            continue;
        }

        cell_t cell;
        page_read_cell(&cell, page->data, ptr.offset);

        size_t data_size = (size_t)ptr.length + sizeof(cell_t);
        upper -= data_size;
        memcpy(scratch + upper, page->data + ptr.offset, data_size);

        ptr.offset = upper;
        page_write_cell_pointer(scratch, live_count, &ptr);
        live_count++;
    }

    hdr.slot_count = live_count;
    hdr.lower = sizeof(page_header_t) + (live_count * sizeof(cell_pointer_t));
    hdr.upper = upper;
    hdr.fragmented_bytes = 0;
    page_write_header(scratch, &hdr);

    memcpy(page->data, scratch, PAGE_SIZE);

    return 0;
}
