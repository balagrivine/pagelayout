## Pagelayout

This is the binary format representation for B-tree engine slotted-page design.

It follows the 4-sectioned layout of any slotted page design:
- *Page header*
- *Slot array*
- *Free space*
- *Cells containing page records*

### Page header
Contains metadata about the page, primarily used for page navigation, maintenance and optimization.
```c
typedef struct {
    uint16_t fragmented_bytes;
    uint16_t page_version;
    uint16_t checksum;
    uint16_t lower; // Start of free space
    uint16_t upper; // End of free space
    uint16_t slot_count; // Number of records already inserted in the page
    uint16_t flags;
} page_header_t;
```

The slot array grows from the region marked lower towards upped, while the actual key-value records are inserted from the page region marked upper towards lower.

These are the page invariants the header must hold. We check for these invariants after every successful/failed page operation in out fuzz tests.
```c
void page_assert_invariants(uint8_t *page_buf) {
    page_header_t header;
    memcpy(&header, page_buf, sizeof(page_header_t));
    assert(header.upper - header.lower >= 0);
    assert(header.lower >= sizeof(page_header_t));
    assert(header.upper <= PAGE_SIZE);
    assert(header.upper >= header.lower);
}
```

### Slot array
The region within the page that holds pointers to the cell. Each slot array entry holds a cell_pointer_t element.
```c
typedef struct {
    uint16_t offset;
    uint16_t length;
} cell_pointer_t;
```

The `offset` is an address into the page buffer where the corresponding cell was inserted. The `length` holds the key + value size of the cell.

### Free space
The region between the page's upper and lower bounds. Page insertions will fail if the amount of free space remaining is less that the total size of the record to be inserted. The total size is calculated by:
```c
  uint32_t data_size = key_size + value_size + sizeof(cell_t);
  uint32_t total_space_required = data_size + sizeof(cell_pointer_t);
```

### Cell
This is the region that grows from the end of the page, storing variable-sized records being inserted into the page.

### Fuzzing
The fuzz tests generate randomized input, testing different page sizes, key and value sizes, number of operations all to find where our assumptions break, and the page crubmles when faced with real world page operations.

The fuzzer is still in development, currently only supporting page insert operations.

To run the fuzz test suite:
```shell
gcc -fsanitize=address,undefined -Wall -Wextra -Werror -DWRITE_OPS=100 -DPAGE_SIZE=8192 -DKEY_SIZE=7 -DVALUE_SIZE=4 -o fuzz main.c fuzzer.c

./fuzz
```

## Contributing
Fork the repo and clone it. It's all a learning prototype so open issues, submit pull requests.
