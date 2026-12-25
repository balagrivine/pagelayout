#ifndef __TYPES_H__
#define __TYPES_H__

#include <stdint.h>

#ifndef PAGE_SIZE
#define PAGE_SIZE (8 * 1024) // 8kb page
#endif
#define HEADER_SIZE                                                            \
    12 // 2 bytes each each(page_zersion, checksum, free_space, pointer offset, cell
       // offset, fragmented_bytes)

#ifndef PAGE_VERSION
#define PAGE_VERSION 1
#endif

#define PAGE_MAGIC 0x50414745 // "PAGE"

/* Page header flags */
#define IS_DIRTY 0x01
#define IS_LEAF 0x02

#define PAGE_FULL -2
#define RECORD_EXISTS -3
#define RECORD_NOT_FOUND -4

/*
 * page_header_t
 * holds information about the page that can be used for
 * navigation, maintenance and optimizations
 */
typedef struct {
    uint16_t fragmented_bytes;
    uint16_t page_version;
    uint16_t checksum;
    uint16_t lower;
    uint16_t upper;
    uint16_t slot_count;
    uint16_t flags;
} page_header_t;

typedef struct {
    uint16_t offset;
    uint16_t length;
    uint8_t is_deleted;
} cell_pointer_t;

typedef struct cell_t {
    uint32_t key_size;
    uint32_t value_size;
    uint8_t *data;
} cell_t;

typedef struct page {
    uint64_t page_id;
    uint32_t magic;
    uint8_t is_dirty;
    uint8_t data[PAGE_SIZE];
} page_t;

/* page_init
 * Initializes a new database page, backed by a PAGE_SIZE long buffer
 * @param page_id unique identifier of the page
 * @param out alloc_page new page allocated on the heap, owned by the caller
 * @returns 0 on success, -1 on failure
 * */
int page_init(uint64_t page_id, page_t **alloc_page);

/*
 * page_destroy
 * Frees the underlying page buffer and renders the page unusable
 * @param page the page to free
 */
void page_destroy(page_t **page);

/*
 * page_insert_record
 * inserts a new record inside the slotted page, the records remain logically ordered by slot id
 * @param page the page to insert new record into
 * @param key key to be inserted
 * @param key_size the size of the key in bytes
 * @param value the value to be inserted
 * @param value_size the size of the value in bytes
 * @returns 0 on success, -1 in failure
 */
int page_insert_record(page_t *page, uint8_t *key, uint8_t *value, uint32_t key_size,
                uint32_t value_size);

/*
 * page_remove_record
 * removes a record from a page
 * @param page the page to remove a record from
 * @param slot_id index into the record to be removed
 * @returns 0 on success, -1 on failure
 */
int page_remove_record(page_t *page, uint16_t slot_id);

/*
 * page_get_record
 * gets a page record indexed by slot_id
 * @returns 0 on success, -1 on failure
 */
int page_get_record(page_t *page, uint16_t slot_id, uint8_t **key, uint32_t *key_size, uint8_t **value, uint32_t *value_size);

/*
 * page_assert_invariants
 * asserts that the page invariants hold after any number of page operations
 */
void page_assert_invariants(uint8_t *page_buf);

/*
 * page_find_slot
 * finds a slot in the page's slot_array, that references the cell storing key
 * @param page the page to find a slot from
 * @param key the key to find it's corresponding cell pointer in the slot array
 * @param key_size the size of the key in bytes
 * @param out slot_id holds the resolved index into the page slot array
 * @returns 0 on success, -1 on failure
 */
int page_find_slot(page_t *page, uint8_t *key, uint32_t key_size, uint16_t *slot_id);

/*
 * page_update_record
 * updates an already existng page record with a new value/value-size pair
 * @param page the page to update the value from
 * @param slot_id index into the slot_array whose coressponding cell is to be updated
 * @param value the new value to be written
 * @param value_size size of the new value in bytes
 * @returns 0 on success, -1 on failure
 */
int page_update_record(page_t *page, uint16_t slot_id, uint8_t *value, uint32_t value_size);

/*
 * page_compact
 * performc compaction on  page, freeing all deleted records still occupying space
 * @param page the page to perform compaction against
 * @returns 0 on success, -1 on failure
 */
int page_compact(page_t *page);

#endif /* __TYPES_H__ */
