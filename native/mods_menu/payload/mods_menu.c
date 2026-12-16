#include "mods_menu.h"

#define SYS_read 3
#define SYS_write 4
#define SYS_open 5
#define SYS_close 6
#define SYS_munmap 91
#define SYS_llseek 140
#define SYS_mmap2 192
#define O_RDWR 2
#define O_SYNC 0x101000

#define ISP_PAGE 0xf3215000u
#define ISP_GAMMA 0x300u
#define ISP_MATRIX 0x50cu
#define GAMMA_WRITER 0x83b67414u
#define MATRIX_WRITER 0x83b675e0u
#define GAMMA_ORIGINAL 0x30a8f500u
#define GAMMA_RETURN 0x30a84770u
#define MATRIX_ORIGINAL 0x460cb570u
#define MATRIX_RETURN 0x460c4770u

const volatile uint32_t mm_context_ptr __attribute__((section(".mmctx"), used)) = 0;
static const char devmem_path[] __attribute__((used)) = "/dev/mem";
static const uint32_t logc3_gamma[96] __attribute__((used)) = {
#include "look_logc3.inc"
};
static const uint32_t slog2_gamma[96] __attribute__((used)) = {
#include "look_slog2.inc"
};
static const int32_t awg3_coefficients[9] __attribute__((used)) = {
    10344, 4437, 1604, 603, 12993, 2788, 285, 2438, 13662
};

typedef int (*get_fn)(void *, int, int *);
typedef int (*id_fn)(void *, int);
typedef int (*id_value_fn)(void *, int, int);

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

static long syscall6(long n, long a, long b, long c, long d, long e, long f)
{
    register long r0 asm("r0") = a;
    register long r1 asm("r1") = b;
    register long r2 asm("r2") = c;
    register long r3 asm("r3") = d;
    register long r4 asm("r4") = e;
    register long r5 asm("r5") = f;
    register long r7 asm("r7") = n;
    asm volatile("svc 0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5), "r"(r7) : "memory");
    return r0;
}

static volatile struct mm_state *context(void)
{
    uint32_t address;
    asm volatile("adr %0, mm_context_ptr\n\tldr %0, [%0]" : "=r"(address));
    return (volatile struct mm_state *)(uintptr_t)address;
}

static int physical_read(long fd, uint32_t address, uint32_t *value)
{
    long long offset;
    if (syscall5(SYS_llseek, fd, 0, (long)address, (long)&offset, 0) < 0)
        return -1;
    return syscall5(SYS_read, fd, (long)value, 4, 0, 0) == 4 ? 0 : -1;
}

static int physical_write(long fd, uint32_t address, uint32_t value)
{
    long long offset;
    if (syscall5(SYS_llseek, fd, 0, (long)address, (long)&offset, 0) < 0)
        return -1;
    return syscall5(SYS_write, fd, (long)&value, 4, 0, 0) == 4 ? 0 : -1;
}

static int32_t signed16(uint32_t value)
{
    return (int32_t)(int16_t)(uint16_t)value;
}

static int transform_matrix(const volatile uint32_t *stock, volatile uint32_t *result)
{
    const int32_t *coefficients;
    asm volatile("adr %0, awg3_coefficients" : "=r"(coefficients));
    uint32_t any = 0;
    for (int i = 0; i < 9; i++)
        any |= stock[i] & 0xffffu;
    if (!any)
        return 0;

    for (int row = 0; row < 3; row++) {
        int32_t out[3];
        int32_t sum = 0;
        for (int col = 0; col < 3; col++) {
            int32_t value = 0;
            for (int k = 0; k < 3; k++)
                value += coefficients[row * 3 + k] * signed16(stock[k * 3 + col]);
            out[col] = (value + 8192) >> 14;
            sum += out[col];
        }
        out[row] += 1024 - sum;
        for (int col = 0; col < 3; col++)
            result[row * 3 + col] = (uint32_t)out[col] & 0xffffu;
    }
    return 1;
}

static int restore_look(long fd, volatile uint32_t *gamma, volatile uint32_t *matrix,
                        volatile struct mm_look *look)
{
    int failed = 0;
    uint32_t writer;

    if (look->froze_gamma) {
        for (int i = 0; i < 96; i++)
            gamma[i] = look->saved_gamma[i];
        if (physical_read(fd, GAMMA_WRITER, &writer) < 0)
            failed = 1;
        else if (writer == GAMMA_RETURN)
            failed |= physical_write(fd, GAMMA_WRITER, GAMMA_ORIGINAL) < 0;
        else if (writer != GAMMA_ORIGINAL)
            failed = 1;
        look->froze_gamma = 0;
    }

    if (look->froze_matrix) {
        if (look->matrix_written)
            for (int i = 0; i < 9; i++)
                matrix[i] = look->saved_matrix[i];
        if (physical_read(fd, MATRIX_WRITER, &writer) < 0)
            failed = 1;
        else if (writer == MATRIX_RETURN)
            failed |= physical_write(fd, MATRIX_WRITER, MATRIX_ORIGINAL) < 0;
        else if (writer != MATRIX_ORIGINAL)
            failed = 1;
        look->froze_matrix = 0;
        look->matrix_written = 0;
    }

    if (!failed)
        look->applied = MM_VALUE_OFF;
    return failed;
}

static int apply_logc3(long fd, volatile uint32_t *gamma, volatile uint32_t *matrix,
                       volatile struct mm_state *state)
{
    volatile struct mm_look *look = (volatile struct mm_look *)(uintptr_t)state->look_addr;
    const uint32_t *gamma_curve;
    asm volatile("adr %0, logc3_gamma" : "=r"(gamma_curve));
    uint32_t gamma_writer, matrix_writer;
    if (physical_read(fd, GAMMA_WRITER, &gamma_writer) < 0 ||
        physical_read(fd, MATRIX_WRITER, &matrix_writer) < 0 ||
        gamma_writer != GAMMA_ORIGINAL || matrix_writer != MATRIX_ORIGINAL)
        return 2;

    if (physical_write(fd, GAMMA_WRITER, GAMMA_RETURN) < 0)
        return 3;
    look->froze_gamma = 1;
    for (int i = 0; i < 96; i++)
        look->saved_gamma[i] = gamma[i];

    if (physical_write(fd, MATRIX_WRITER, MATRIX_RETURN) < 0) {
        (void)restore_look(fd, gamma, matrix, look);
        return 3;
    }
    look->froze_matrix = 1;
    for (int i = 0; i < 9; i++)
        look->saved_matrix[i] = matrix[i];

    for (int i = 0; i < 96; i++)
        gamma[i] = gamma_curve[i];
    if (transform_matrix(look->saved_matrix, look->new_matrix)) {
        for (int i = 0; i < 9; i++)
            matrix[i] = look->new_matrix[i];
        look->matrix_written = 1;
    }
    look->applied = MM_VALUE_LOGC3;
    return 0;
}

static int apply_slog2(long fd, volatile uint32_t *gamma, volatile struct mm_state *state)
{
    volatile struct mm_look *look = (volatile struct mm_look *)(uintptr_t)state->look_addr;
    const uint32_t *gamma_curve;
    asm volatile("adr %0, slog2_gamma" : "=r"(gamma_curve));
    uint32_t gamma_writer, matrix_writer;
    if (physical_read(fd, GAMMA_WRITER, &gamma_writer) < 0 ||
        physical_read(fd, MATRIX_WRITER, &matrix_writer) < 0 ||
        gamma_writer != GAMMA_ORIGINAL || matrix_writer != MATRIX_ORIGINAL)
        return 2;
    if (physical_write(fd, GAMMA_WRITER, GAMMA_RETURN) < 0)
        return 3;
    look->froze_gamma = 1;
    for (int i = 0; i < 96; i++)
        look->saved_gamma[i] = gamma[i];
    for (int i = 0; i < 96; i++)
        gamma[i] = gamma_curve[i];
    look->applied = MM_VALUE_SLOG2;
    return 0;
}

static uint32_t set_look(uint32_t value)
{
    volatile struct mm_state *state = context();
    volatile struct mm_look *look = (volatile struct mm_look *)(uintptr_t)state->look_addr;
    const char *path;
    asm volatile("adr %0, devmem_path" : "=r"(path));
    look->calls++;
    if (value != MM_VALUE_OFF && value != MM_VALUE_LOGC3 && value != MM_VALUE_SLOG2) {
        look->error = 6;
        return look->applied;
    }
    if (value == look->applied)
        return value;

    long fd = syscall5(SYS_open, (long)path, O_RDWR, 0, 0, 0);
    if (fd < 0) {
        look->error = 1;
        return look->applied;
    }
    long sync_fd = syscall5(SYS_open, (long)path, O_RDWR | O_SYNC, 0, 0, 0);
    if (sync_fd < 0) {
        (void)syscall5(SYS_close, fd, 0, 0, 0, 0);
        look->error = 1;
        return look->applied;
    }

    long mapped = syscall6(SYS_mmap2, 0, 0x1000, 3, 1, sync_fd, ISP_PAGE >> 12);
    if ((unsigned long)mapped > (unsigned long)-4096) {
        look->error = 3;
    } else {
        volatile uint32_t *gamma = (volatile uint32_t *)(uintptr_t)(mapped + ISP_GAMMA);
        volatile uint32_t *matrix = (volatile uint32_t *)(uintptr_t)(mapped + ISP_MATRIX);
        int restore_error = restore_look(fd, gamma, matrix, look);
        look->error = restore_error ? 5 : 0;
        if (!restore_error) {
            if (value == MM_VALUE_LOGC3)
                look->error = (uint32_t)apply_logc3(fd, gamma, matrix, state);
            else if (value == MM_VALUE_SLOG2)
                look->error = (uint32_t)apply_slog2(fd, gamma, state);
        }
        (void)syscall5(SYS_munmap, mapped, 0x1000, 0, 0, 0);
    }
    (void)syscall5(SYS_close, sync_fd, 0, 0, 0, 0);
    (void)syscall5(SYS_close, fd, 0, 0, 0, 0);
    return look->applied;
}

__attribute__((used)) int mm_get_value(void *manager, int id, int *out)
{
    volatile struct mm_state *state = context();
    if (id == MM_PROC_LOOK && state->magic == MM_MAGIC && state->version == MM_VERSION) {
        state->get_calls++;
        if (out)
            *out = (int)state->value;
        return 1;
    }
    return ((get_fn)(uintptr_t)state->orig_get)(manager, id, out);
}

__attribute__((used)) int mm_is_gray(void *manager, int id)
{
    volatile struct mm_state *state = context();
    if (id == MM_PROC_LOOK && state->magic == MM_MAGIC && state->version == MM_VERSION)
        return ((volatile struct mm_look *)(uintptr_t)state->look_addr)->magic == MM_LOOK_MAGIC ? 0 : 1;
    return ((id_fn)(uintptr_t)state->orig_gray)(manager, id);
}

__attribute__((used)) int mm_is_value_gray(void *manager, int id, int value)
{
    volatile struct mm_state *state = context();
    if (id == MM_PROC_LOOK && state->magic == MM_MAGIC && state->version == MM_VERSION)
        return 0;
    return ((id_value_fn)(uintptr_t)state->orig_vgray)(manager, id, value);
}

__attribute__((used)) int mm_is_invalid(void *manager, int id)
{
    volatile struct mm_state *state = context();
    if (id == MM_PROC_LOOK && state->magic == MM_MAGIC && state->version == MM_VERSION)
        return 0;
    return ((id_fn)(uintptr_t)state->orig_invalid)(manager, id);
}

__attribute__((used)) int mm_set_value(void *manager, int id, int value)
{
    volatile struct mm_state *state = context();
    if (id == MM_PROC_LOOK && state->magic == MM_MAGIC && state->version == MM_VERSION) {
        state->last_set_value = (uint32_t)value;
        state->set_calls++;
        state->seq++;
        state->value = set_look((uint32_t)value);
        return 1;
    }
    return ((id_value_fn)(uintptr_t)state->orig_set)(manager, id, value);
}
