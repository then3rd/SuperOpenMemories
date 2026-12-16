#ifndef A6000_MODS_MENU_H
#define A6000_MODS_MENU_H

#include <stdint.h>

#define MM_MAGIC 0x53444f4du
#define MM_VERSION 1u
#define MM_PROC_LOOK 0xf1
#define MM_LOOK_MAGIC 0x4b4f4f4cu
#define MM_VALUE_LOGC3 0u
#define MM_VALUE_OFF 1u
#define MM_VALUE_SLOG2 2u

struct mm_state {
    uint32_t magic;
    uint32_t version;
    uint32_t value;
    uint32_t get_calls;
    uint32_t set_calls;
    uint32_t last_set_value;
    uint32_t seq;
    uint32_t orig_get;
    uint32_t orig_gray;
    uint32_t orig_vgray;
    uint32_t orig_invalid;
    uint32_t orig_set;
    uint32_t look_addr;
    uint32_t original_page_kids;
    uint32_t original_page_count;
    uint32_t reserved;
};

struct mm_look {
    uint32_t magic;
    uint32_t applied;
    uint32_t error;
    uint32_t calls;
    uint32_t saved_gamma[96];
    uint32_t saved_matrix[9];
    uint32_t new_matrix[9];
    uint32_t froze_gamma;
    uint32_t froze_matrix;
    uint32_t matrix_written;
    uint32_t reserved[3];
};

_Static_assert(sizeof(struct mm_state) == 64, "menu state must be 64 bytes");
_Static_assert(sizeof(struct mm_look) == 0x1f0, "look state must be 0x1f0 bytes");

#endif
