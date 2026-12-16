#include <stdint.h>
#include "payload/mods_menu.h"
#include "menu_layout.h"
#include "payload_offsets.h"
#include "payload_bytes.h"

#define SYS_exit 1
#define SYS_read 3
#define SYS_write 4
#define SYS_open 5
#define SYS_close 6
#define SYS_unlink 10
#define SYS_chmod 15
#define SYS_llseek 140
#define SYS_flock 143
#define SYS_nanosleep 162
#define SYS_rename 38
#define SYS_mkdir 39

#define O_RDONLY 0
#define O_RDWR 2
#define O_SYNC 0x101000
#define O_CREAT 64

#define LOCK_EX 2
#define LOCK_NB 4
#define LOCK_UN 8

#define STATE_OFF 0x10e2c20u
#define NODES_OFF 0x10e2c80u
#define NODES_END 0x10e3000u
#define CAVE_OFF 0x1e300u
#define CAVE_END 0x1f000u
#define LOOK_OFF 0x9800u
#define LOOK_SIZE 0x1f0u
#define VTABLE_OFF 0x452e80u
#define PAGE_OFF 0x4c63b0u
#define NODE_VPTR_OFF 0x18f2d8u
#define PROPS_ON_OFF 0x1bc9acu
#define PROPS_OFF_OFF 0x1c755cu
#define PAGE_KIDS_OFF MM_MENU_PAGE_KIDS_OFF
#define STRING_LOOK_ID 0x04f18cu
#define STRING_LOGC3_ID 0x04f20bu
#define STRING_SLOG2_ID 0x04f6cfu
#define STRING_RECORD_MARKER 0x1eu

#define STATUS_PATH_PREFIX "/android/data/local/a6000tweak/alphaprism.status."
#define STATUS_TEMP_PREFIX "/android/data/local/a6000tweak/alphaprism.status.tmp."
#define LOCK_PATH "/android/data/local/a6000tweak/alphaprism.lock"

#define MAX_MAPS 2048
#define MAPS_CAPACITY 524288
#define MAX_TX 16
#define TX_CAPACITY 4096
#define NODE_BLOB_CAPACITY 512

struct memory_map {
    uint32_t start;
    uint32_t end;
    uint32_t offset;
    char perms[5];
    char path[192];
};

struct image {
    uint32_t base;
    uint32_t end;
    char path[192];
};

struct camera_layout {
    int pid;
    struct image view;
    struct image obj;
    struct image caution;
    struct image ptp;
    struct image mprdummy;
    struct image strings;
    struct image osal;
    struct memory_map maps[MAX_MAPS];
    int map_count;
};

struct transaction_region {
    uint32_t address;
    uint32_t size;
    unsigned char before[TX_CAPACITY];
    unsigned char after[TX_CAPACITY];
    int attempted;
};

static char maps_text[MAPS_CAPACITY];
static unsigned char transfer_buffer[TX_CAPACITY];
static struct transaction_region regions[MAX_TX];
static struct camera_layout layout;
static char result_message[160];
static char result_request[32];
static char result_debug[192];
static char status_path[128];
static char status_temp_path[128];
static unsigned char node_blob[NODE_BLOB_CAPACITY];
static unsigned region_count;
static int lock_fd = -1;
static int target_supported;
extern const unsigned char mm_payload[MM_PAYLOAD_SIZE];

void *memset(void *destination, int value, unsigned long size)
{
    unsigned char *bytes = destination;
    for (unsigned long i = 0; i < size; i++)
        bytes[i] = (unsigned char)value;
    return destination;
}

static long syscall3(long n, long a, long b, long c)
{
    register long r0 asm("r0") = a;
    register long r1 asm("r1") = b;
    register long r2 asm("r2") = c;
    register long r7 asm("r7") = n;
    asm volatile("svc 0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r7) : "memory");
    return r0;
}

static long syscall5(long n, long a, long b, long c, long d, long e)
{
    register long r0 asm("r0") = a;
    register long r1 asm("r1") = b;
    register long r2 asm("r2") = c;
    register long r3 asm("r3") = d;
    register long r4 asm("r4") = e;
    register long r7 asm("r7") = n;
    asm volatile("svc 0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r7) : "memory");
    return r0;
}

static int length(const char *text)
{
    int n = 0;
    while (text[n])
        n++;
    return n;
}

static void copy_text(char *dst, const char *src, unsigned limit)
{
    unsigned i = 0;
    while (src[i] && i + 1 < limit) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

static unsigned decimal_text(unsigned value, char output[11])
{
    static const unsigned places[10] = {
        1000000000u, 100000000u, 10000000u, 1000000u, 100000u,
        10000u, 1000u, 100u, 10u, 1u
    };
    unsigned used = 0;
    int started = 0;
    for (unsigned i = 0; i < 10; i++) {
        unsigned d = 0;
        while (value >= places[i]) {
            value -= places[i];
            d++;
        }
        if (d || started || i == 9) {
            output[used++] = (char)('0' + d);
            started = 1;
        }
    }
    output[used] = 0;
    return used;
}

static int same_text(const char *a, const char *b)
{
    int i = 0;
    while (a[i] && b[i] && a[i] == b[i])
        i++;
    return a[i] == b[i];
}

static int contains(const char *text, const char *part)
{
    int n = length(part);
    if (!n)
        return 1;
    for (int i = 0; text[i]; i++) {
        int j = 0;
        while (j < n && text[i + j] == part[j])
            j++;
        if (j == n)
            return 1;
    }
    return 0;
}

static int path_matches_name(const char *path, const char *name)
{
    const char *base = path;
    for (const char *p = path; *p; p++)
        if (*p == '/')
            base = p + 1;
    unsigned n = (unsigned)length(name);
    for (unsigned i = 0; i < n; i++)
        if (base[i] != name[i])
            return 0;
    if (!base[n])
        return 1;
    return same_text(base + n, " (deleted)");
}

static uint32_t parse_hex(const char *text, const char **end)
{
    uint32_t value = 0;
    int digits = 0;
    while (*text) {
        int d;
        if (*text >= '0' && *text <= '9')
            d = *text - '0';
        else if (*text >= 'a' && *text <= 'f')
            d = *text - 'a' + 10;
        else if (*text >= 'A' && *text <= 'F')
            d = *text - 'A' + 10;
        else
            break;
        value = (value << 4) | (uint32_t)d;
        text++;
        digits++;
    }
    if (end)
        *end = digits ? text : 0;
    return value;
}

static int read_file(const char *path, char *buffer, int capacity)
{
    int fd = (int)syscall5(SYS_open, (long)path, O_RDONLY, 0, 0, 0);
    if (fd < 0)
        return -1;
    int used = 0;
    while (used < capacity - 1) {
        long n = syscall3(SYS_read, fd, (long)(buffer + used), capacity - 1 - used);
        if (n < 0) {
            (void)syscall3(SYS_close, fd, 0, 0);
            return -1;
        }
        if (!n)
            break;
        used += (int)n;
    }
    if (used == capacity - 1) {
        (void)syscall3(SYS_close, fd, 0, 0);
        return -2;
    }
    buffer[used] = 0;
    (void)syscall3(SYS_close, fd, 0, 0);
    return used;
}

static int read_exact(int pid, uint32_t address, void *buffer, uint32_t size)
{
    char path[32] = "/proc/";
    char *p = path + 6;
    char digits[11];
    unsigned n = decimal_text((unsigned)pid, digits);
    for (unsigned i = 0; i < n; i++)
        *p++ = digits[i];
    const char suffix[] = "/mem";
    for (int i = 0; suffix[i]; i++)
        *p++ = suffix[i];
    *p = 0;

    int fd = (int)syscall5(SYS_open, (long)path, O_RDONLY, 0, 0, 0);
    if (fd < 0)
        return 0;
    long long offset;
    if (syscall5(SYS_llseek, fd, 0, (long)address, (long)&offset, 0) < 0) {
        (void)syscall3(SYS_close, fd, 0, 0);
        return 0;
    }
    long nread = syscall3(SYS_read, fd, (long)buffer, size);
    (void)syscall3(SYS_close, fd, 0, 0);
    return nread == (long)size;
}

static int write_exact(int pid, uint32_t address, const void *buffer, uint32_t size)
{
    char path[32] = "/proc/";
    char *p = path + 6;
    char digits[11];
    unsigned n = decimal_text((unsigned)pid, digits);
    for (unsigned i = 0; i < n; i++)
        *p++ = digits[i];
    const char suffix[] = "/mem";
    for (int i = 0; suffix[i]; i++)
        *p++ = suffix[i];
    *p = 0;

    int fd = (int)syscall5(SYS_open, (long)path, O_RDWR, 0, 0, 0);
    if (fd < 0)
        return 0;
    long long offset;
    if (syscall5(SYS_llseek, fd, 0, (long)address, (long)&offset, 0) < 0) {
        (void)syscall3(SYS_close, fd, 0, 0);
        return 0;
    }
    long nwritten = syscall3(SYS_write, fd, (long)buffer, size);
    (void)syscall3(SYS_close, fd, 0, 0);
    return nwritten == (long)size;
}

static int equal_bytes(const void *a, const void *b, uint32_t size)
{
    const unsigned char *x = a, *y = b;
    for (uint32_t i = 0; i < size; i++)
        if (x[i] != y[i])
            return 0;
    return 1;
}

static void set_message(const char *message)
{
    copy_text(result_message, message, sizeof(result_message));
}

static void append(char *dst, unsigned *at, const char *text);
static void append_number(char *dst, unsigned *at, unsigned value);

static void report_missing_mapping(const struct camera_layout *camera, const char *name)
{
    char details[512], candidates[512];
    char raw_name[128];
    unsigned at = 0, candidate_at = 0, matches = 0, zero_offset = 0, shown = 0;
    raw_name[0] = '/';
    copy_text(raw_name + 1, name, sizeof(raw_name) - 1);
    for (int i = 0; i < camera->map_count; i++) {
        const struct memory_map *map = &camera->maps[i];
        if (path_matches_name(map->path, name)) {
            matches++;
            if (map->offset == 0) {
                zero_offset++;
                if (shown < 2) {
                    if (shown)
                        append(candidates, &candidate_at, "; ");
                    append(candidates, &candidate_at, "base=");
                    append_number(candidates, &candidate_at, map->start);
                    append(candidates, &candidate_at, " path=");
                    append(candidates, &candidate_at, map->path);
                    shown++;
                }
            }
        }
    }
    candidates[candidate_at] = 0;
    copy_text(result_debug, candidates, sizeof(result_debug));
    append(details, &at, "Missing ");
    append(details, &at, name);
    append(details, &at, " (maps=");
    append_number(details, &at, (unsigned)camera->map_count);
    append(details, &at, ", hits=");
    append_number(details, &at, matches);
    append(details, &at, ", offset0=");
    append_number(details, &at, zero_offset);
    append(details, &at, ", raw=");
    append(details, &at, contains(maps_text, raw_name) ? "yes)" : "no)");
    details[at] = 0;
    set_message(details);
}

static void append(char *dst, unsigned *at, const char *text)
{
    for (unsigned i = 0; text[i] && *at + 1 < 512; i++)
        dst[(*at)++] = text[i];
}

static void append_number(char *dst, unsigned *at, unsigned value)
{
    char digits[11];
    unsigned n = decimal_text(value, digits);
    for (unsigned i = 0; i < n && *at + 1 < 512; i++)
        dst[(*at)++] = digits[i];
}

static int write_status(const char *state, int supported, int installed, int pid)
{
    char data[512];
    unsigned at = 0;
    append(data, &at, "state="); append(data, &at, state); append(data, &at, "\n");
    append(data, &at, "supported="); append(data, &at, supported ? "1\n" : "0\n");
    append(data, &at, "installed="); append(data, &at, installed ? "1\n" : "0\n");
    append(data, &at, "request="); append(data, &at, result_request); append(data, &at, "\n");
    append(data, &at, "model="); append(data, &at, supported ? "ILCE-6000\n" : "unknown\n");
    append(data, &at, "firmware="); append(data, &at, supported ? "3.21\n" : "unknown\n");
    append(data, &at, "pid="); append_number(data, &at, (unsigned)pid); append(data, &at, "\n");
    append(data, &at, "debug="); append(data, &at, result_debug); append(data, &at, "\n");
    append(data, &at, "message="); append(data, &at, result_message); append(data, &at, "\n");
    data[at] = 0;

    (void)syscall5(SYS_unlink, (long)status_temp_path, 0, 0, 0, 0);
    int fd = (int)syscall5(SYS_open, (long)status_temp_path, O_CREAT | O_RDWR, 0644, 0, 0);
    if (fd < 0)
        return 0;
    int ok = syscall3(SYS_write, fd, (long)data, at) == (long)at;
    (void)syscall3(SYS_close, fd, 0, 0);
    if (!ok || syscall5(SYS_rename, (long)status_temp_path, (long)status_path, 0, 0, 0) < 0) {
        (void)syscall5(SYS_unlink, (long)status_temp_path, 0, 0, 0, 0);
        return 0;
    }
    return 1;
}

static int add_map(const char *line, struct memory_map *map)
{
    const char *end;
    map->start = parse_hex(line, &end);
    if (!end || *end != '-')
        return 0;
    map->end = parse_hex(end + 1, &end);
    if (!end || *end != ' ')
        return 0;
    while (*end == ' ')
        end++;
    int i = 0;
    while (*end && *end != ' ' && i < 4)
        map->perms[i++] = *end++;
    map->perms[i] = 0;
    while (*end == ' ')
        end++;
    map->offset = parse_hex(end, &end);
    if (!end)
        return 0;
    while (*end == ' ')
        end++;
    while (*end && *end != ' ')
        end++;
    while (*end == ' ')
        end++;
    while (*end && *end != ' ')
        end++;
    while (*end == ' ')
        end++;
    i = 0;
    while (end[i] && end[i] != '\n' && end[i] != '\r' && i + 1 < (int)sizeof(map->path)) {
        map->path[i] = end[i];
        i++;
    }
    map->path[i] = 0;
    return map->end > map->start;
}

static int maps_for_pid(int pid, struct camera_layout *camera)
{
    char path[32] = "/proc/";
    char *p = path + 6;
    char digits[11];
    unsigned n = decimal_text((unsigned)pid, digits);
    for (unsigned i = 0; i < n; i++)
        *p++ = digits[i];
    const char suffix[] = "/maps";
    for (int i = 0; suffix[i]; i++)
        *p++ = suffix[i];
    *p = 0;
    int bytes = read_file(path, maps_text, sizeof(maps_text));
    if (bytes < 0)
        return 0;

    camera->pid = pid;
    camera->map_count = 0;
    char *line = maps_text;
    while (*line && camera->map_count < MAX_MAPS) {
        if (add_map(line, &camera->maps[camera->map_count]))
            camera->map_count++;
        while (*line && *line != '\n')
            line++;
        if (*line)
            line++;
    }
    return camera->map_count > 0;
}

static int find_image(struct camera_layout *camera, const char *name, struct image *image)
{
    int found = 0;
    for (int i = 0; i < camera->map_count; i++) {
        struct memory_map *map = &camera->maps[i];
        if (!map->path[0] || !path_matches_name(map->path, name))
            continue;
        if (same_text(name, "im.elf"))
            return 1;
        if (map->offset == 0) {
            if (found && !same_text(image->path, map->path))
                return 0;
            image->base = map->start;
            image->end = map->end;
            copy_text(image->path, map->path, sizeof(image->path));
            found = 1;
        } else if (found && same_text(image->path, map->path) && map->end > image->end) {
            image->end = map->end;
        }
    }
    return found;
}

static int find_camera(struct camera_layout *camera)
{
    camera->pid = 0;
    camera->map_count = 0;
    memset(&camera->view, 0, sizeof(camera->view));
    memset(&camera->obj, 0, sizeof(camera->obj));
    memset(&camera->caution, 0, sizeof(camera->caution));
    memset(&camera->ptp, 0, sizeof(camera->ptp));
    memset(&camera->mprdummy, 0, sizeof(camera->mprdummy));
    memset(&camera->strings, 0, sizeof(camera->strings));
    memset(&camera->osal, 0, sizeof(camera->osal));
    int found = 0;
    for (int pid = 1; pid <= 8192; pid++) {
        if (!maps_for_pid(pid, camera))
            continue;
        if (!find_image(camera, "im.elf", &camera->view))
            continue;
        if (found)
            return 0;
        found = 1;
        break;
    }
    if (!found) {
        set_message("No im.elf process mapping was found");
        return 0;
    }
    if (!find_image(camera, "viewUnified2.so", &camera->view)) {
        report_missing_mapping(camera, "viewUnified2.so");
        return 0;
    }
    if (!find_image(camera, "libObj.so", &camera->obj)) {
        report_missing_mapping(camera, "libObj.so");
        return 0;
    }
    if (!find_image(camera, "CautionConfig.so", &camera->caution)) {
        report_missing_mapping(camera, "CautionConfig.so");
        return 0;
    }
    if (!find_image(camera, "libptp.so", &camera->ptp)) {
        report_missing_mapping(camera, "libptp.so");
        return 0;
    }
    if (!find_image(camera, "libmprdummy.so", &camera->mprdummy)) {
        report_missing_mapping(camera, "libmprdummy.so");
        return 0;
    }
    if (!find_image(camera, "string_english.uxc", &camera->strings)) {
        report_missing_mapping(camera, "string_english.uxc");
        return 0;
    }
    if (!find_image(camera, "libosal_uipc.so", &camera->osal)) {
        report_missing_mapping(camera, "libosal_uipc.so");
        return 0;
    }
    return 1;
}

static int image_range_has(struct camera_layout *camera, const struct image *image,
                           uint32_t address, uint32_t size, char permission)
{
    if (address + size < address)
        return 0;
    for (int i = 0; i < camera->map_count; i++) {
        struct memory_map *map = &camera->maps[i];
        if (same_text(map->path, image->path) && address >= map->start &&
            address + size <= map->end &&
            contains(map->perms, permission == 'r' ? "r" : permission == 'w' ? "w" : "x"))
            return 1;
    }
    return 0;
}

static int image_or_bss_range_has(struct camera_layout *camera, const struct image *image,
                                  uint32_t address, uint32_t size, char permission)
{
    if (image_range_has(camera, image, address, size, permission))
        return 1;
    if (address + size < address)
        return 0;
    for (int i = 0; i < camera->map_count; i++) {
        struct memory_map *map = &camera->maps[i];
        if (map->start == image->end && !map->path[0] &&
            address >= map->start && address + size <= map->end &&
            contains(map->perms, permission == 'r' ? "r" : permission == 'w' ? "w" : "x"))
            return 1;
    }
    return 0;
}

static int process_range_has(struct camera_layout *camera, uint32_t address,
                             uint32_t size, char permission)
{
    if (address + size < address)
        return 0;
    for (int i = 0; i < camera->map_count; i++) {
        struct memory_map *map = &camera->maps[i];
        if (address >= map->start && address + size <= map->end &&
            contains(map->perms, permission == 'r' ? "r" : permission == 'w' ? "w" : "x"))
            return 1;
    }
    return 0;
}

static int read_physical_word(uint32_t address, uint32_t *value)
{
    int fd = (int)syscall5(SYS_open, (long)"/dev/mem", O_RDONLY, 0, 0, 0);
    if (fd < 0)
        return 0;
    long long offset;
    int ok = syscall5(SYS_llseek, fd, 0, (long)address, (long)&offset, 0) >= 0 &&
             syscall3(SYS_read, fd, (long)value, 4) == 4;
    (void)syscall3(SYS_close, fd, 0, 0);
    return ok;
}

static unsigned devmem_open_errno(const char *path, int flags)
{
    int fd = (int)syscall5(SYS_open, (long)path, flags, 0, 0, 0);
    if (fd < 0)
        return (unsigned)-fd;
    (void)syscall3(SYS_close, fd, 0, 0);
    return 0;
}

static unsigned target_devmem_open_errno(int pid, int flags)
{
    char path[64] = "/proc/";
    char *p = path + 6;
    char digits[11];
    unsigned n = decimal_text((unsigned)pid, digits);
    for (unsigned i = 0; i < n; i++)
        *p++ = digits[i];
    const char suffix[] = "/root/dev/mem";
    for (int i = 0; suffix[i]; i++)
        *p++ = suffix[i];
    *p = 0;
    return devmem_open_errno(path, flags);
}

static int process_cap_eff(int pid, uint32_t *cap_eff)
{
    char path[32] = "/proc/";
    char *p = path + 6;
    char digits[11];
    unsigned n = decimal_text((unsigned)pid, digits);
    for (unsigned i = 0; i < n; i++)
        *p++ = digits[i];
    const char suffix[] = "/status";
    for (int i = 0; suffix[i]; i++)
        *p++ = suffix[i];
    *p = 0;
    if (read_file(path, maps_text, sizeof(maps_text)) < 0)
        return 0;
    for (char *line = maps_text; *line; line++) {
        if (line[0] == 'C' && line[1] == 'a' && line[2] == 'p' &&
            line[3] == 'E' && line[4] == 'f' && line[5] == 'f' && line[6] == ':') {
            const char *end;
            const char *value = line + 7;
            while (*value == ' ' || *value == '\t')
                value++;
            *cap_eff = parse_hex(value, &end);
            return end != 0;
        }
    }
    return 0;
}

static int firmware_writers_match(void)
{
    uint32_t gamma, matrix;
    return read_physical_word(0x83b67414u, &gamma) && gamma == 0x30a8f500u &&
           read_physical_word(0x83b675e0u, &matrix) && matrix == 0x460cb570u;
}

static int target_path_has(struct camera_layout *camera, const struct image *image,
                           uint32_t address, uint32_t size, char permission);

static int firmware_writers_match_look(const struct mm_look *look)
{
    uint32_t gamma, matrix;
    uint32_t expected_gamma = look->froze_gamma ? 0x30a84770u : 0x30a8f500u;
    uint32_t expected_matrix = look->froze_matrix ? 0x460c4770u : 0x460cb570u;
    return read_physical_word(0x83b67414u, &gamma) && gamma == expected_gamma &&
           read_physical_word(0x83b675e0u, &matrix) && matrix == expected_matrix;
}

static int payload_matches(struct camera_layout *camera, uint32_t context_address)
{
    uint32_t address = camera->ptp.base + CAVE_OFF;
    if (!target_path_has(camera, &camera->ptp, address, MM_PAYLOAD_SIZE, 'r') ||
        !read_exact(camera->pid, address, transfer_buffer, MM_PAYLOAD_SIZE))
        return 0;
    for (uint32_t i = 0; i < MM_PAYLOAD_SIZE; i++) {
        unsigned char expected = mm_payload[i];
        if (i >= MM_CONTEXT_PTR_OFF && i < MM_CONTEXT_PTR_OFF + 4)
            expected = (unsigned char)(context_address >> ((i - MM_CONTEXT_PTR_OFF) * 8));
        if (transfer_buffer[i] != expected)
            return 0;
    }
    return 1;
}

struct sha256 {
    uint32_t state[8];
    uint64_t bits;
    unsigned char block[64];
    unsigned used;
};

static uint32_t rotate_right(uint32_t value, unsigned count)
{
    return (value >> count) | (value << (32 - count));
}

static void sha256_block(struct sha256 *sha, const unsigned char *block)
{
    static const uint32_t k[64] = {
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
        0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
        0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
        0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
        0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
        0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
    };
    uint32_t w[64];
    for (unsigned i = 0; i < 16; i++)
        w[i] = ((uint32_t)block[i * 4] << 24) | ((uint32_t)block[i * 4 + 1] << 16) |
               ((uint32_t)block[i * 4 + 2] << 8) | block[i * 4 + 3];
    for (unsigned i = 16; i < 64; i++) {
        uint32_t s0 = rotate_right(w[i - 15], 7) ^ rotate_right(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotate_right(w[i - 2], 17) ^ rotate_right(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    uint32_t a = sha->state[0], b = sha->state[1], c = sha->state[2], d = sha->state[3];
    uint32_t e = sha->state[4], f = sha->state[5], g = sha->state[6], h = sha->state[7];
    for (unsigned i = 0; i < 64; i++) {
        uint32_t s1 = rotate_right(e, 6) ^ rotate_right(e, 11) ^ rotate_right(e, 25);
        uint32_t choose = (e & f) ^ (~e & g);
        uint32_t t1 = h + s1 + choose + k[i] + w[i];
        uint32_t s0 = rotate_right(a, 2) ^ rotate_right(a, 13) ^ rotate_right(a, 22);
        uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = s0 + majority;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    sha->state[0] += a; sha->state[1] += b; sha->state[2] += c; sha->state[3] += d;
    sha->state[4] += e; sha->state[5] += f; sha->state[6] += g; sha->state[7] += h;
}

static void sha256_init(struct sha256 *sha)
{
    static const uint32_t initial[8] = {
        0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,
        0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19
    };
    for (unsigned i = 0; i < 8; i++)
        sha->state[i] = initial[i];
    sha->bits = 0;
    sha->used = 0;
}

static void sha256_update(struct sha256 *sha, const unsigned char *data, unsigned size)
{
    sha->bits += (uint64_t)size * 8;
    for (unsigned i = 0; i < size; i++) {
        sha->block[sha->used++] = data[i];
        if (sha->used == 64) {
            sha256_block(sha, sha->block);
            sha->used = 0;
        }
    }
}

static void sha256_final(struct sha256 *sha, unsigned char output[32])
{
    uint64_t bits = sha->bits;
    sha->block[sha->used++] = 0x80;
    if (sha->used > 56) {
        while (sha->used < 64)
            sha->block[sha->used++] = 0;
        sha256_block(sha, sha->block);
        sha->used = 0;
    }
    while (sha->used < 56)
        sha->block[sha->used++] = 0;
    for (int i = 7; i >= 0; i--)
        sha->block[sha->used++] = (unsigned char)(bits >> (i * 8));
    sha256_block(sha, sha->block);
    for (unsigned i = 0; i < 8; i++) {
        output[i * 4] = (unsigned char)(sha->state[i] >> 24);
        output[i * 4 + 1] = (unsigned char)(sha->state[i] >> 16);
        output[i * 4 + 2] = (unsigned char)(sha->state[i] >> 8);
        output[i * 4 + 3] = (unsigned char)sha->state[i];
    }
}

static int hash_file(const char *path, unsigned char digest[32])
{
    struct sha256 sha;
    unsigned char block[1024];
    int fd = (int)syscall5(SYS_open, (long)path, O_RDONLY, 0, 0, 0);
    if (fd < 0)
        return 0;
    sha256_init(&sha);
    for (;;) {
        long n = syscall3(SYS_read, fd, (long)block, sizeof(block));
        if (n < 0) {
            (void)syscall3(SYS_close, fd, 0, 0);
            return 0;
        }
        if (!n)
            break;
        sha256_update(&sha, block, (unsigned)n);
    }
    (void)syscall3(SYS_close, fd, 0, 0);
    sha256_final(&sha, digest);
    return 1;
}

static int hash_matches(const struct image *image, const char *expected)
{
    static const char hex[] = "0123456789abcdef";
    unsigned char digest[32];
    char actual[65];
    if (contains(image->path, "(deleted)") || !hash_file(image->path, digest))
        return 0;
    for (unsigned i = 0; i < 32; i++) {
        actual[i * 2] = hex[digest[i] >> 4];
        actual[i * 2 + 1] = hex[digest[i] & 15];
    }
    actual[64] = 0;
    return same_text(actual, expected);
}

static int check_firmware_hashes(struct camera_layout *camera)
{
    return hash_matches(&camera->view, "7fbfa8539717ba3dca0cb5a82cf976b50a2b97443972fe321a064cbb09a75588") &&
           hash_matches(&camera->obj, "8e8a937aed23c2783e7bbee8a4afa2fb4bcd897606f190b17dccadd207d05b6a") &&
           hash_matches(&camera->caution, "1ad489b97362dca2943bdd35b3d2bbf8ea8400164873cd65eb7afb97d62f9f39") &&
           hash_matches(&camera->ptp, "3f1545bce28d724620885ecd250f8ef8f1175ae58503aa1b212074b22e223113") &&
           hash_matches(&camera->mprdummy, "335410c77d1d35fb49cff36d3c81163cb5a8d071f3f7ca3fd201da03d5e798a0") &&
           hash_matches(&camera->strings, "297505316b879ab4b09939b27458143f315309b9bd8625e560aad4aafd2be247");
}

static int target_path_has(struct camera_layout *camera, const struct image *image,
                           uint32_t address, uint32_t size, char permission)
{
    return image_range_has(camera, image, address, size, permission);
}

static void report_range_failure(struct camera_layout *camera, const char *name,
                                 uint32_t address, uint32_t size, char permission)
{
    char details[512];
    unsigned at = 0;
    int found = 0;
    append(details, &at, "Range check failed: ");
    append(details, &at, name);
    set_message(details);

    at = 0;
    append(details, &at, "address=");
    append_number(details, &at, address);
    append(details, &at, " size=");
    append_number(details, &at, size);
    append(details, &at, " need=");
    char required[2] = {permission, 0};
    append(details, &at, required);
    for (int i = 0; i < camera->map_count; i++) {
        const struct memory_map *map = &camera->maps[i];
        if (address >= map->start && address < map->end) {
            found = 1;
            append(details, &at, " map=");
            append(details, &at, map->perms);
            append(details, &at, " remaining=");
            append_number(details, &at, map->end - address);
            append(details, &at, " path=");
            append(details, &at, map->path[0] ? map->path : "<anonymous>");
            break;
        }
    }
    if (!found)
        append(details, &at, "no mapping contains address");
    details[at] = 0;
    copy_text(result_debug, details, sizeof(result_debug));
}

static int read_resource(struct camera_layout *camera, uint32_t resource_id,
                         const char *expected, uint32_t *address, uint32_t *size)
{
    uint32_t start = camera->strings.base;
    uint32_t end = camera->strings.end;
    uint32_t length_bytes = end - start;
    unsigned matches = 0;
    unsigned char chunk[4096];

    if (end <= start || length_bytes > 16u * 1024u * 1024u ||
        !target_path_has(camera, &camera->strings, start, length_bytes, 'r'))
        return 0;
    for (uint32_t offset = 0; offset < length_bytes; offset += sizeof(chunk) - 3) {
        uint32_t amount = length_bytes - offset;
        if (amount > sizeof(chunk))
            amount = sizeof(chunk);
        if (!read_exact(camera->pid, start + offset, chunk, amount))
            return 0;
        for (uint32_t i = 0; i + 4 <= amount; i++) {
            uint32_t absolute = start + offset + i;
            if (chunk[i] != (unsigned char)resource_id ||
                chunk[i + 1] != (unsigned char)(resource_id >> 8) ||
                chunk[i + 2] != (unsigned char)(resource_id >> 16) ||
                chunk[i + 3] != STRING_RECORD_MARKER)
                continue;
            if (absolute + 4 + 128 > end)
                return 0;
            unsigned char text[128];
            if (!read_exact(camera->pid, absolute + 4, text, sizeof(text)))
                return 0;
            unsigned n = 0;
            while (n < sizeof(text) && text[n])
                n++;
            if (n == sizeof(text) || !same_text((const char *)text, expected))
                continue;
            matches++;
            *address = absolute + 4;
            *size = n + 1;
        }
    }
    return matches == 1;
}

static int read_page(struct camera_layout *camera, struct mm_menu_node *page, uint32_t *entries)
{
    uint32_t address = camera->view.base + PAGE_OFF;
    if (!image_or_bss_range_has(camera, &camera->view, address, sizeof(*page), 'r')) {
        report_range_failure(camera, "Setup page node", address, sizeof(*page), 'r');
        return 0;
    }
    if (!read_exact(camera->pid, address, page, sizeof(*page))) {
        set_message("Could not read Setup page node");
        return 0;
    }
    if (page->vptr != camera->caution.base + NODE_VPTR_OFF) {
        char details[512];
        unsigned at = 0;
        set_message("Setup page vptr mismatch");
        append(details, &at, "actual=");
        append_number(details, &at, page->vptr);
        append(details, &at, " expected=");
        append_number(details, &at, camera->caution.base + NODE_VPTR_OFF);
        append(details, &at, " count=");
        append_number(details, &at, page->count);
        append(details, &at, " kids=");
        append_number(details, &at, page->kids);
        details[at] = 0;
        copy_text(result_debug, details, sizeof(result_debug));
        return 0;
    }
    if (page->count == 0 || page->count > 5) {
        char details[512];
        unsigned at = 0;
        set_message("Unexpected Setup page child count");
        append(details, &at, "count=");
        append_number(details, &at, page->count);
        append(details, &at, " kids=");
        append_number(details, &at, page->kids);
        details[at] = 0;
        copy_text(result_debug, details, sizeof(result_debug));
        return 0;
    }
    if (!process_range_has(camera, page->kids, page->count * 4, 'r')) {
        report_range_failure(camera, "Setup page children", page->kids, page->count * 4, 'r');
        return 0;
    }
    if (!read_exact(camera->pid, page->kids, entries, page->count * 4)) {
        set_message("Could not read Setup page child array");
        return 0;
    }
    for (uint32_t i = 0; i < page->count; i++) {
        if (!entries[i]) {
            char details[512];
            unsigned at = 0;
            set_message("Setup page has a null child");
            append(details, &at, "index=");
            append_number(details, &at, i);
            append(details, &at, " count=");
            append_number(details, &at, page->count);
            details[at] = 0;
            copy_text(result_debug, details, sizeof(result_debug));
            return 0;
        }
    }
    return 1;
}

static int read_word(int pid, uint32_t address, uint32_t *value)
{
    return read_exact(pid, address, value, sizeof(*value));
}

static int memory_is_zero(int pid, uint32_t address, uint32_t size)
{
    while (size) {
        uint32_t amount = size < sizeof(transfer_buffer) ? size : sizeof(transfer_buffer);
        if (!read_exact(pid, address, transfer_buffer, amount))
            return 0;
        for (uint32_t i = 0; i < amount; i++)
            if (transfer_buffer[i])
                return 0;
        address += amount;
        size -= amount;
    }
    return 1;
}

static int check_stock_properties(struct camera_layout *camera, uint32_t offset, const char *name)
{
    uint32_t pair[2];
    uint32_t address = camera->caution.base + offset;
    if (!image_or_bss_range_has(camera, &camera->caution, address, sizeof(pair), 'r')) {
        report_range_failure(camera, name, address, sizeof(pair), 'r');
        return 0;
    }
    if (!read_exact(camera->pid, address, pair, sizeof(pair))) {
        char details[512];
        unsigned at = 0;
        set_message("Could not read stock menu property descriptor");
        append(details, &at, "address=");
        append_number(details, &at, address);
        details[at] = 0;
        copy_text(result_debug, details, sizeof(result_debug));
        return 0;
    }
    if (pair[1] != 6) {
        char message[160], details[512];
        unsigned message_at = 0, details_at = 0;
        append(message, &message_at, "Unexpected ");
        append(message, &message_at, name);
        append(message, &message_at, " property count");
        message[message_at] = 0;
        set_message(message);
        append(details, &details_at, "address=");
        append_number(details, &details_at, address);
        append(details, &details_at, " items=");
        append_number(details, &details_at, pair[0]);
        append(details, &details_at, " count=");
        append_number(details, &details_at, pair[1]);
        details[details_at] = 0;
        copy_text(result_debug, details, sizeof(result_debug));
        return 0;
    }
    uint32_t properties_size = pair[1] * sizeof(struct mm_menu_property);
    if (!image_or_bss_range_has(camera, &camera->caution, pair[0], properties_size, 'r')) {
        report_range_failure(camera, name, pair[0], properties_size, 'r');
        return 0;
    }
    return 1;
}

static int validate_installed_nodes(struct camera_layout *camera, uint32_t nodes,
                                    const struct mm_state *state, const struct mm_menu_node *page)
{
    struct mm_menu_node row, off, logc3, slog2;
    struct mm_menu_property_list row_list, off_list, logc3_list, slog2_list;
    struct mm_menu_property row_props[4], off_props[5], logc3_props[5], slog2_props[5];
    uint32_t expected_entries[5], original_entries[4], option_kids[3];
    uint32_t base = camera->obj.base + nodes;
    if (page->count != state->original_page_count + 1 ||
        state->original_page_count > 4 ||
        page->kids != base + PAGE_KIDS_OFF ||
        !read_exact(camera->pid, page->kids, expected_entries, page->count * 4) ||
        !read_exact(camera->pid, state->original_page_kids, original_entries,
                    state->original_page_count * 4))
        return 0;
    for (uint32_t i = 0; i < state->original_page_count; i++)
        if (!expected_entries[i] || expected_entries[i] != original_entries[i])
            return 0;
    if (expected_entries[state->original_page_count] != base)
        return 0;
    if (!read_exact(camera->pid, base, &row, sizeof(row)) ||
        !read_exact(camera->pid, base + 0x28, &off, sizeof(off)) ||
        !read_exact(camera->pid, base + 0x50, &logc3, sizeof(logc3)) ||
        !read_exact(camera->pid, base + 0x78, &slog2, sizeof(slog2)))
        return 0;
    if (row.vptr != camera->caution.base + NODE_VPTR_OFF ||
        row.kids != base + MM_MENU_LOOK_KIDS_OFF || row.count != 3 ||
        row.props != base + MM_MENU_ROW_DESC_OFF ||
        off.vptr != row.vptr || off.kids || off.count ||
        off.props != base + MM_MENU_OFF_DESC_OFF ||
        logc3.vptr != row.vptr || logc3.kids || logc3.count ||
        logc3.props != base + MM_MENU_LOGC3_DESC_OFF ||
        slog2.vptr != row.vptr || slog2.kids || slog2.count ||
        slog2.props != base + MM_MENU_SLOG2_DESC_OFF ||
        !read_exact(camera->pid, row.kids, option_kids, sizeof(option_kids)) ||
        option_kids[0] != base + 0x28 || option_kids[1] != base + 0x50 ||
        option_kids[2] != base + 0x78)
        return 0;
    if (!read_exact(camera->pid, row.props, &row_list, sizeof(row_list)) ||
        !read_exact(camera->pid, off.props, &off_list, sizeof(off_list)) ||
        !read_exact(camera->pid, logc3.props, &logc3_list, sizeof(logc3_list)) ||
        !read_exact(camera->pid, slog2.props, &slog2_list, sizeof(slog2_list)) ||
        row_list.count != 4 || off_list.count != 5 || logc3_list.count != 5 ||
        slog2_list.count != 5 || row_list.items != base + MM_MENU_ROW_PROPS_OFF ||
        off_list.items != base + MM_MENU_OFF_PROPS_OFF ||
        logc3_list.items != base + MM_MENU_LOGC3_PROPS_OFF ||
        slog2_list.items != base + MM_MENU_SLOG2_PROPS_OFF)
        return 0;
    if (!read_exact(camera->pid, row_list.items, row_props, sizeof(row_props)) ||
        !read_exact(camera->pid, off_list.items, off_props, sizeof(off_props)) ||
        !read_exact(camera->pid, logc3_list.items, logc3_props, sizeof(logc3_props)) ||
        !read_exact(camera->pid, slog2_list.items, slog2_props, sizeof(slog2_props)))
        return 0;
    return row_props[0].id == 0 && row_props[0].type == 0 && row_props[0].value == 0x0204f18c &&
           row_props[1].id == 0x0b && row_props[1].type == 1 && row_props[1].value == 2 &&
           row_props[2].id == 0x0c && row_props[2].type == 1 && row_props[2].value == 0 &&
           row_props[3].id == 0x0e && row_props[3].type == 1 && row_props[3].value == MM_PROC_LOOK &&
           off_props[0].id == 0 && off_props[0].value == 0x0204e109 &&
           off_props[3].id == 0x0f && off_props[3].value == MM_VALUE_OFF &&
           off_props[4].id == 0x10 && off_props[4].value == MM_VALUE_OFF &&
           logc3_props[0].id == 0 && logc3_props[0].value == 0x0204f20b &&
           logc3_props[3].id == 0x0f && logc3_props[3].value == MM_VALUE_LOGC3 &&
           logc3_props[4].id == 0x10 && logc3_props[4].value == MM_VALUE_LOGC3 &&
           slog2_props[0].id == 0 && slog2_props[0].value == 0x0204f6cf &&
           slog2_props[3].id == 0x0f && slog2_props[3].value == MM_VALUE_SLOG2 &&
           slog2_props[4].id == 0x10 && slog2_props[4].value == MM_VALUE_SLOG2;
}

static int inspect_layout(struct camera_layout *camera, struct mm_menu_node *page,
                          uint32_t *entries, uint32_t *look_text, uint32_t *look_size,
                          uint32_t *logc3_text, uint32_t *logc3_size, int installing,
                          int *installed)
{
    *installed = 0;
    target_supported = 0;
    if (!find_camera(camera)) {
        return 0;
    }
    if (!check_firmware_hashes(camera)) {
        set_message("Firmware fingerprint mismatch; no memory was changed");
        return 0;
    }

    uint32_t cave = camera->ptp.base + CAVE_OFF;
    uint32_t state_addr = camera->obj.base + STATE_OFF;
    uint32_t nodes = camera->obj.base + NODES_OFF;
    uint32_t look_addr = camera->mprdummy.base + LOOK_OFF;
    if (!target_path_has(camera, &camera->ptp, cave, CAVE_END - CAVE_OFF, 'x')) {
        report_range_failure(camera, "libptp code cave (execute)", cave, CAVE_END - CAVE_OFF, 'x');
        return 0;
    }
    if (!target_path_has(camera, &camera->ptp, cave, MM_PAYLOAD_SIZE, 'r')) {
        report_range_failure(camera, "libptp code cave (read)", cave, MM_PAYLOAD_SIZE, 'r');
        return 0;
    }
    if (!image_or_bss_range_has(camera, &camera->obj, state_addr, 64, 'w')) {
        report_range_failure(camera, "libObj state", state_addr, 64, 'w');
        return 0;
    }
    if (!image_or_bss_range_has(camera, &camera->obj, nodes, NODES_END - NODES_OFF, 'w')) {
        report_range_failure(camera, "libObj node storage", nodes, NODES_END - NODES_OFF, 'w');
        return 0;
    }
    if (!image_or_bss_range_has(camera, &camera->mprdummy, look_addr, LOOK_SIZE, 'w')) {
        report_range_failure(camera, "libmprdummy Look state", look_addr, LOOK_SIZE, 'w');
        return 0;
    }
    if (!target_path_has(camera, &camera->view, camera->view.base + VTABLE_OFF, 0x40, 'r')) {
        report_range_failure(camera, "viewUnified2 vtable", camera->view.base + VTABLE_OFF, 0x40, 'r');
        return 0;
    }
    if (!target_path_has(camera, &camera->caution, camera->caution.base + NODE_VPTR_OFF, 4, 'r')) {
        report_range_failure(camera, "CautionConfig node vptr", camera->caution.base + NODE_VPTR_OFF, 4, 'r');
        return 0;
    }

    struct mm_state state;
    if (!read_exact(camera->pid, state_addr, &state, sizeof(state))) {
        set_message("Unable to read the live menu state");
        return 0;
    }
    if (state.magic == MM_MAGIC && state.version == MM_VERSION) {
        struct mm_look look;
        uint32_t vtable[16];
        uint32_t page_kids[5];
        if (!read_exact(camera->pid, look_addr, &look, sizeof(look)) ||
            !read_exact(camera->pid, camera->view.base + VTABLE_OFF, vtable, sizeof(vtable)) ||
            !read_page(camera, page, page_kids) ||
            look.magic != MM_LOOK_MAGIC ||
            (look.applied != MM_VALUE_OFF && look.applied != MM_VALUE_LOGC3 &&
             look.applied != MM_VALUE_SLOG2) ||
            state.value != look.applied ||
            (look.applied == MM_VALUE_LOGC3 && (!look.froze_gamma || !look.froze_matrix)) ||
            (look.applied == MM_VALUE_SLOG2 &&
             (!look.froze_gamma || look.froze_matrix || look.matrix_written)) ||
            (look.applied == MM_VALUE_OFF && (look.froze_gamma || look.froze_matrix || look.matrix_written)) ||
            !firmware_writers_match_look(&look) ||
            !payload_matches(camera, state_addr) ||
            page->kids != nodes + PAGE_KIDS_OFF ||
            page->count != state.original_page_count + 1 ||
            !validate_installed_nodes(camera, NODES_OFF, &state, page) ||
            vtable[0x0c / 4] != ((cave + MM_GET_VALUE_OFF) | 1u) ||
            vtable[0x20 / 4] != ((cave + MM_IS_GRAY_OFF) | 1u) ||
            vtable[0x24 / 4] != ((cave + MM_IS_VALUE_GRAY_OFF) | 1u) ||
            vtable[0x30 / 4] != ((cave + MM_IS_INVALID_OFF) | 1u) ||
            vtable[0x38 / 4] != ((cave + MM_SET_VALUE_OFF) | 1u)) {
            set_message("Live AlphaPrism state is inconsistent; restart the camera");
            return 0;
        }
        if (!read_resource(camera, STRING_LOOK_ID, "Look", look_text, look_size) ||
            !read_resource(camera, STRING_LOGC3_ID, "LogC3", logc3_text, logc3_size)) {
            set_message("Installed menu labels failed live verification");
            return 0;
        }
        uint32_t slog2_text, slog2_size;
        if (!read_resource(camera, STRING_SLOG2_ID, "S-Log2", &slog2_text, &slog2_size) ||
            !target_path_has(camera, &camera->strings, slog2_text, slog2_size, 'r')) {
            set_message("Installed S-Log2 label failed live verification");
            return 0;
        }
        char details[512];
        unsigned details_at = 0;
        uint32_t cap_eff = 0;
        int has_cap_eff = process_cap_eff(camera->pid, &cap_eff);
        append(details, &details_at, "value=");
        append_number(details, &details_at, state.value);
        append(details, &details_at, " applied=");
        append_number(details, &details_at, look.applied);
        append(details, &details_at, " set_calls=");
        append_number(details, &details_at, state.set_calls);
        append(details, &details_at, " last_set=");
        append_number(details, &details_at, state.last_set_value);
        append(details, &details_at, " look_calls=");
        append_number(details, &details_at, look.calls);
        append(details, &details_at, " error=");
        append_number(details, &details_at, look.error);
        append(details, &details_at, " gamma_frozen=");
        append_number(details, &details_at, look.froze_gamma);
        append(details, &details_at, " matrix_frozen=");
        append_number(details, &details_at, look.froze_matrix);
        append(details, &details_at, " matrix_written=");
        append_number(details, &details_at, look.matrix_written);
        append(details, &details_at, " rw=");
        append_number(details, &details_at, devmem_open_errno("/dev/mem", O_RDWR));
        append(details, &details_at, " sync=");
        append_number(details, &details_at, devmem_open_errno("/dev/mem", O_RDWR | O_SYNC));
        append(details, &details_at, " cap_sys_rawio=");
        append(details, &details_at, has_cap_eff && (cap_eff & 0x20000u) ? "1" : "0");
        append(details, &details_at, " targetrw=");
        append_number(details, &details_at, target_devmem_open_errno(camera->pid, O_RDWR));
        append(details, &details_at, " targetsync=");
        append_number(details, &details_at, target_devmem_open_errno(camera->pid, O_RDWR | O_SYNC));
        details[details_at] = 0;
        copy_text(result_debug, details, sizeof(result_debug));
        *installed = 1;
        target_supported = 1;
        if (look.applied == MM_VALUE_LOGC3)
            set_message("Installed in RAM; Look is LogC3");
        else if (look.applied == MM_VALUE_SLOG2)
            set_message("Installed in RAM; Look is S-Log2");
        else
            set_message("Installed in RAM");
        return 1;
    }
    if (state.magic || state.version) {
        set_message("Menu state contains foreign data; restart the camera");
        return 0;
    }

    if (!check_stock_properties(camera, PROPS_ON_OFF, "On/Off option") ||
        !check_stock_properties(camera, PROPS_OFF_OFF, "Off option")) {
        return 0;
    }

    if (installing) {
        uint32_t off_text, off_size, slog2_text, slog2_size;
        if (!firmware_writers_match()) {
            set_message("ISP writer instructions are not stock; no memory was changed");
            return 0;
        }
        if (!read_page(camera, page, entries)) {
            return 0;
        }
        if (page->count > 4 ||
            !image_or_bss_range_has(camera, &camera->view, camera->view.base + PAGE_OFF + 4, 8, 'w')) {
            set_message("Setup page is already modified or not writable");
            return 0;
        }
        if (!memory_is_zero(camera->pid, state_addr, 64) ||
            !memory_is_zero(camera->pid, nodes, NODES_END - NODES_OFF) ||
            !memory_is_zero(camera->pid, look_addr, LOOK_SIZE) ||
            !memory_is_zero(camera->pid, cave, MM_PAYLOAD_SIZE)) {
            set_message("Installer storage is not unused; restart or inspect the camera");
            return 0;
        }
        uint32_t slots[5] = {0x1b475b, 0x1b4697, 0x1b467f, 0x1b463f, 0x1b460f};
        uint32_t slot_offsets[5] = {0x0c, 0x20, 0x24, 0x30, 0x38};
        for (unsigned i = 0; i < 5; i++) {
            uint32_t live;
            if (!read_word(camera->pid, camera->view.base + VTABLE_OFF + slot_offsets[i], &live) ||
                live != camera->view.base + slots[i]) {
                set_message("Sony menu handler bytes are not stock; no memory was changed");
                return 0;
            }
        }
        if (!read_resource(camera, STRING_LOOK_ID, "Silent Control Dial", look_text, look_size) ||
            !read_resource(camera, STRING_LOGC3_ID, "Silent Multi Controller", logc3_text, logc3_size) ||
        !read_resource(camera, STRING_SLOG2_ID, "S-Log2", &slog2_text, &slog2_size) ||
            !read_resource(camera, 0x04e109, "Off", &off_text, &off_size) ||
            *look_size < 5 || *logc3_size < 6 ||
            !target_path_has(camera, &camera->strings, *look_text, *look_size, 'r') ||
        !target_path_has(camera, &camera->strings, *logc3_text, *logc3_size, 'r') ||
        !target_path_has(camera, &camera->strings, slog2_text, slog2_size, 'r')) {
            set_message("Expected writable resource strings were not found");
            return 0;
        }
        (void)off_text;
        (void)off_size;
        *installed = 0;
        target_supported = 1;
        set_message("ILCE-6000 firmware 3.21 layout validated");
        return 1;
    }
    set_message("Look Menu is not installed");
    target_supported = 1;
    return 1;
}

static uint32_t make_nodes(const struct camera_layout *camera, const struct mm_menu_node *page,
                           const uint32_t *entries)
{
    const uint32_t base = camera->obj.base + NODES_OFF;
    const uint32_t vptr = camera->caution.base + NODE_VPTR_OFF;
    unsigned size;
    return mm_menu_build_nodes(node_blob, sizeof(node_blob), base, vptr,
                               page->count, entries, &size) ? size : 0;
}

static int add_region(uint32_t address, uint32_t size,
                      const void *before, const void *after)
{
    if (region_count >= MAX_TX || size > TX_CAPACITY)
        return 0;
    struct transaction_region *region = &regions[region_count++];
    region->address = address;
    region->size = size;
    region->attempted = 0;
    const unsigned char *old = before, *new_bytes = after;
    for (uint32_t i = 0; i < size; i++) {
        region->before[i] = old[i];
        region->after[i] = new_bytes[i];
    }
    return 1;
}

static int preflight_regions(int pid)
{
    for (unsigned i = 0; i < region_count; i++) {
        struct transaction_region *region = &regions[i];
        if (!read_exact(pid, region->address, transfer_buffer, region->size) ||
            !equal_bytes(transfer_buffer, region->before, region->size))
            return 0;
    }
    return 1;
}

static int rollback_regions(int pid)
{
    int good = 1;
    for (int i = (int)region_count - 1; i >= 0; i--) {
        struct transaction_region *region = &regions[i];
        if (!region->attempted)
            continue;
        if (!write_exact(pid, region->address, region->before, region->size) ||
            !read_exact(pid, region->address, transfer_buffer, region->size) ||
            !equal_bytes(transfer_buffer, region->before, region->size))
            good = 0;
    }
    return good;
}

static int apply_regions(int pid)
{
    for (unsigned i = 0; i < region_count; i++) {
        struct transaction_region *region = &regions[i];
        region->attempted = 1;
        if (!write_exact(pid, region->address, region->after, region->size) ||
            !read_exact(pid, region->address, transfer_buffer, region->size) ||
            !equal_bytes(transfer_buffer, region->after, region->size))
            return 0;
    }
    return 1;
}

static int prepare_install(struct camera_layout *camera, struct mm_menu_node *page,
                           const uint32_t *entries, uint32_t look_text, uint32_t look_size,
                           uint32_t logc3_text, uint32_t logc3_size)
{
    struct mm_state state_after;
    struct mm_look look_after;
    unsigned char cave_after[TX_CAPACITY];
    unsigned char zeros[TX_CAPACITY];
    uint32_t slots[5] = {0x1b475b, 0x1b4697, 0x1b467f, 0x1b463f, 0x1b460f};
    uint32_t slot_offsets[5] = {0x0c, 0x20, 0x24, 0x30, 0x38};
    uint32_t label_addresses[2] = {look_text, logc3_text};
    uint32_t label_sizes[2] = {look_size, logc3_size};
    const char *labels[2] = {"Look", "LogC3"};
    uint32_t code_size = MM_PAYLOAD_SIZE + ((4 - (MM_PAYLOAD_SIZE & 3)) & 3);
    uint32_t node_size = make_nodes(camera, page, entries);

    region_count = 0;
    for (unsigned i = 0; i < sizeof(zeros); i++)
        zeros[i] = 0;
    if (code_size > sizeof(cave_after) || node_size > NODE_BLOB_CAPACITY ||
        node_size > NODES_END - NODES_OFF)
        return 0;
    for (uint32_t i = 0; i < code_size; i++)
        cave_after[i] = i < MM_PAYLOAD_SIZE ? mm_payload[i] : 0;

    struct mm_state *state = &state_after;
    const uint32_t state_address = camera->obj.base + STATE_OFF;
    state->magic = MM_MAGIC;
    state->version = MM_VERSION;
    state->value = MM_VALUE_OFF;
    state->get_calls = 0;
    state->set_calls = 0;
    state->last_set_value = 0;
    state->seq = 0;
    state->orig_get = camera->view.base + slots[0];
    state->orig_gray = camera->view.base + slots[1];
    state->orig_vgray = camera->view.base + slots[2];
    state->orig_invalid = camera->view.base + slots[3];
    state->orig_set = camera->view.base + slots[4];
    state->look_addr = camera->mprdummy.base + LOOK_OFF;
    state->original_page_kids = page->kids;
    state->original_page_count = page->count;
    state->reserved = 0;
    for (unsigned i = 0; i < sizeof(look_after); i++)
        ((unsigned char *)&look_after)[i] = 0;
    look_after.magic = MM_LOOK_MAGIC;
    look_after.applied = MM_VALUE_OFF;
    mm_menu_put_u32(cave_after, MM_CONTEXT_PTR_OFF, state_address);

    if (!add_region(state_address, sizeof(state_after), zeros, &state_after) ||
        !add_region(camera->mprdummy.base + LOOK_OFF, sizeof(look_after), zeros, &look_after) ||
        !add_region(camera->obj.base + NODES_OFF, node_size, zeros, node_blob) ||
        !add_region(camera->ptp.base + CAVE_OFF, code_size, zeros, cave_after))
        return 0;

    for (unsigned i = 0; i < 2; i++) {
        unsigned char before[128], after[128];
        if (label_sizes[i] > sizeof(before) ||
            !read_exact(camera->pid, label_addresses[i], before, label_sizes[i]))
            return 0;
        for (unsigned j = 0; j < label_sizes[i]; j++)
            after[j] = 0;
        unsigned text_length = (unsigned)length(labels[i]);
        if (text_length + 1 > label_sizes[i])
            return 0;
        for (unsigned j = 0; j < text_length; j++)
            after[j] = (unsigned char)labels[i][j];
        if (!add_region(label_addresses[i], label_sizes[i], before, after))
            return 0;
    }

    for (unsigned i = 0; i < 5; i++) {
        uint32_t before = camera->view.base + slots[i];
        uint32_t after = camera->ptp.base + CAVE_OFF + i;
        switch (i) {
            case 0: after = camera->ptp.base + CAVE_OFF + MM_GET_VALUE_OFF; break;
            case 1: after = camera->ptp.base + CAVE_OFF + MM_IS_GRAY_OFF; break;
            case 2: after = camera->ptp.base + CAVE_OFF + MM_IS_VALUE_GRAY_OFF; break;
            case 3: after = camera->ptp.base + CAVE_OFF + MM_IS_INVALID_OFF; break;
            case 4: after = camera->ptp.base + CAVE_OFF + MM_SET_VALUE_OFF; break;
        }
        before = camera->view.base + slots[i];
        after |= 1u;
        if (!add_region(camera->view.base + VTABLE_OFF + slot_offsets[i], 4, &before, &after))
            return 0;
    }

    uint32_t old_kids = page->kids, new_kids = camera->obj.base + NODES_OFF + PAGE_KIDS_OFF;
    uint32_t old_count = page->count, new_count = old_count + 1;
    return add_region(camera->view.base + PAGE_OFF + 4, 4, &old_kids, &new_kids) &&
           add_region(camera->view.base + PAGE_OFF + 8, 4, &old_count, &new_count);
}

static int acquire_lock(int operation)
{
    int fd = (int)syscall5(SYS_open, (long)LOCK_PATH, O_CREAT | O_RDWR, 0600, 0, 0);
    if (fd < 0)
        return 0;
    if (syscall3(SYS_flock, fd, operation, 0) < 0) {
        (void)syscall3(SYS_close, fd, 0, 0);
        return 0;
    }
    lock_fd = fd;
    return 1;
}

static int acquire_status_lock(void)
{
    struct {
        long seconds;
        long nanoseconds;
    } delay = {0, 100000000};
    for (unsigned attempt = 0; attempt < 1200; attempt++) {
        if (acquire_lock(LOCK_EX | LOCK_NB))
            return 1;
        (void)syscall3(SYS_nanosleep, (long)&delay, 0, 0);
    }
    return 0;
}

static void release_lock(void)
{
    if (lock_fd < 0)
        return;
    (void)syscall3(SYS_flock, lock_fd, LOCK_UN, 0);
    (void)syscall3(SYS_close, lock_fd, 0, 0);
    lock_fd = -1;
}

static int install_look(void)
{
    struct mm_menu_node page;
    uint32_t entries[5] = {0};
    uint32_t look_text, look_size, logc3_text, logc3_size;
    int installed;
    if (!inspect_layout(&layout, &page, entries, &look_text, &look_size,
                        &logc3_text, &logc3_size, 1, &installed))
        return 0;
    if (installed)
        return 1;
    int target_pid = layout.pid;
    if (!prepare_install(&layout, &page, entries, look_text, look_size, logc3_text, logc3_size)) {
        set_message("Could not prepare the memory transaction");
        return 0;
    }
    if (!preflight_regions(target_pid)) {
        set_message("Live memory changed during preflight; no writes were made");
        return 0;
    }
    if (!apply_regions(target_pid)) {
        if (rollback_regions(target_pid)) {
            set_message("Install failed; every attempted write was rolled back");
        } else {
            target_supported = 0;
            set_message("Install failed and rollback could not be verified; restart the camera");
        }
        return 0;
    }

    if (!inspect_layout(&layout, &page, entries, &look_text, &look_size,
                        &logc3_text, &logc3_size, 1, &installed) || !installed) {
        if (rollback_regions(target_pid)) {
            target_supported = 1;
            set_message("Post-install verification failed; every write was rolled back");
        } else {
            target_supported = 0;
            set_message("Post-install verification and rollback failed; restart the camera");
        }
        return 0;
    }
    set_message("Installed in RAM");
    return 1;
}

static int valid_request(const char *request)
{
    int n = length(request);
    if (n < 1 || n >= (int)sizeof(result_request))
        return 0;
    for (int i = 0; i < n; i++)
        if (request[i] < '0' || request[i] > '9')
            return 0;
    copy_text(result_request, request, sizeof(result_request));
    return 1;
}

int __attribute__((used, noinline)) main_(int argc, char **argv)
{
    struct mm_menu_node page;
    uint32_t entries[5] = {0};
    uint32_t look_text, look_size, logc3_text, logc3_size;
    int installed = 0, ok = 0;
    if (argc != 3 || (!same_text(argv[1], "probe") && !same_text(argv[1], "status") &&
                      !same_text(argv[1], "install")) || !valid_request(argv[2])) {
        set_message("Usage: libmodsmenu.so probe|status|install REQUEST");
        return 2;
    }

    unsigned path_length = 0;
    copy_text(status_path, STATUS_PATH_PREFIX, sizeof(status_path));
    path_length = (unsigned)length(status_path);
    append(status_path, &path_length, result_request);
    status_path[path_length] = 0;
    copy_text(status_temp_path, STATUS_TEMP_PREFIX, sizeof(status_temp_path));
    path_length = (unsigned)length(status_temp_path);
    append(status_temp_path, &path_length, result_request);
    status_temp_path[path_length] = 0;

    (void)syscall3(SYS_mkdir, (long)"/android/data/local/a6000tweak", 0777, 0);
    if (syscall3(SYS_chmod, (long)"/android/data/local/a6000tweak", 0777, 0) < 0) {
        set_message("Unable to make the AlphaPrism status directory readable by the app");
        (void)write_status("error", 0, 0, 0);
        return 1;
    }
    if (same_text(argv[1], "install")) {
        if (!acquire_lock(LOCK_EX | LOCK_NB)) {
            set_message("Another AlphaPrism installation is already running");
            (void)write_status("error", 0, 0, 0);
            return 1;
        }
        set_message("Installing");
        if (!write_status("installing", 1, 0, 0)) {
            release_lock();
            return 1;
        }
        ok = install_look();
    } else {
        if (!acquire_status_lock()) {
            set_message("Timed out waiting for AlphaPrism installation to finish");
            (void)write_status("error", 0, 0, 0);
            return 1;
        }
        ok = inspect_layout(&layout, &page, entries, &look_text, &look_size,
                            &logc3_text, &logc3_size, 1, &installed);
    }

    if (ok) {
        installed = same_text(argv[1], "install") ? 1 : installed;
        if (!same_text(argv[1], "install") && !installed)
            (void)write_status("not_installed", 1, 0, layout.pid);
        else
            (void)write_status("installed", 1, 1, layout.pid);
        release_lock();
        return 0;
    }
    (void)write_status(target_supported ? "error" : "unsupported", target_supported, 0, layout.pid);
    release_lock();
    return 1;
}

void __attribute__((naked, noreturn)) _start(void)
{
    asm volatile(
        "ldr r0, [sp]\n"
        "add r1, sp, #4\n"
        "bl main_\n"
        "mov r7, #1\n"
        "svc 0\n");
}
