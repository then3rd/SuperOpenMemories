#include <assert.h>
#include <stdint.h>
#include "menu_layout.h"

static uint32_t word(const unsigned char *data, unsigned offset)
{
    return (uint32_t)data[offset] | ((uint32_t)data[offset + 1] << 8) |
           ((uint32_t)data[offset + 2] << 16) | ((uint32_t)data[offset + 3] << 24);
}

int main(void)
{
    unsigned char blob[MM_MENU_BLOB_SIZE];
    const uint32_t base = 0x21000000;
    const uint32_t vptr = 0x220018f2;
    const uint32_t entries[] = {0x11111111, 0x22222222, 0x33333333, 0x44444444};
    unsigned size = 0;
    assert(mm_menu_build_nodes(blob, sizeof(blob), base, vptr, 4, entries, &size));
    assert(size == MM_MENU_BLOB_SIZE);
    assert(word(blob, 0) == vptr);
    assert(word(blob, 4) == base + MM_MENU_LOOK_KIDS_OFF);
    assert(word(blob, 8) == 3);
    assert(word(blob, 12) == base + MM_MENU_ROW_DESC_OFF);
    assert(word(blob, 0x28 + 12) == base + MM_MENU_OFF_DESC_OFF);
    assert(word(blob, 0x50 + 12) == base + MM_MENU_LOGC3_DESC_OFF);
    assert(word(blob, 0x78 + 12) == base + MM_MENU_SLOG2_DESC_OFF);
    assert(word(blob, MM_MENU_LOOK_KIDS_OFF) == base + 0x28);
    assert(word(blob, MM_MENU_LOOK_KIDS_OFF + 4) == base + 0x50);
    assert(word(blob, MM_MENU_LOOK_KIDS_OFF + 8) == base + 0x78);
    for (unsigned i = 0; i < 4; i++)
        assert(word(blob, MM_MENU_PAGE_KIDS_OFF + i * 4) == entries[i]);
    assert(word(blob, MM_MENU_PAGE_KIDS_OFF + 16) == base);
    assert(word(blob, MM_MENU_ROW_PROPS_OFF + 36) == 0x0e &&
           word(blob, MM_MENU_ROW_PROPS_OFF + 44) == 0xf1);
    assert(word(blob, MM_MENU_OFF_PROPS_OFF) == 0 &&
           word(blob, MM_MENU_OFF_PROPS_OFF + 8) == 0x0204e109);
    assert(word(blob, MM_MENU_OFF_PROPS_OFF + 36) == 0x0f &&
           word(blob, MM_MENU_OFF_PROPS_OFF + 44) == 1);
    assert(word(blob, MM_MENU_LOGC3_PROPS_OFF) == 0 &&
           word(blob, MM_MENU_LOGC3_PROPS_OFF + 8) == 0x0204f20b);
    assert(word(blob, MM_MENU_LOGC3_PROPS_OFF + 36) == 0x0f &&
           word(blob, MM_MENU_LOGC3_PROPS_OFF + 44) == 0);
    assert(word(blob, MM_MENU_SLOG2_PROPS_OFF) == 0 &&
           word(blob, MM_MENU_SLOG2_PROPS_OFF + 8) == 0x0204f6cf);
    assert(word(blob, MM_MENU_SLOG2_PROPS_OFF + 36) == 0x0f &&
           word(blob, MM_MENU_SLOG2_PROPS_OFF + 44) == 2);
    assert(!mm_menu_build_nodes(blob, sizeof(blob), base, vptr, 0, entries, &size));
    assert(!mm_menu_build_nodes(blob, sizeof(blob), base, vptr, 5, entries, &size));
    return 0;
}
