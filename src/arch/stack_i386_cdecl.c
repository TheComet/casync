#include <stdint.h>

extern void casync_task_return_trampoline(void);
extern void casync_get_cw(uint16_t* cw);
extern void casync_get_csr(uint32_t* csr);

/* -------------------------------------------------------------------------- */
static uint32_t* align_ptr_16(uint32_t* p)
{
    uint32_t value = (uint32_t)p;
    value &= 0xFFFFFFF0ULL;
    return (uint32_t*)value;
}

/* -------------------------------------------------------------------------- */
extern void* casync_init_stack(
    int (*function)(void*), void* arg, void* stack_buffer, int stack_size)
{
    uint16_t  cw;
    uint32_t  mxcsr;
    uint32_t* sp = stack_buffer;
    int       stack_words = stack_size / sizeof(uint32_t);

    sp += stack_words; /* x86 grows downwards */
    sp = align_ptr_16(sp);

    /* Inherit x87 "CW" (control word) and SIMD "MXCSR" (control and status
     * register) from calling code */
    casync_get_cw(&cw);
    casync_get_csr(&mxcsr);

    /* Adjust stack so "function" is aligned to 16 */
    sp -= 3;
    /* Co-routine argument 1 */
    *--sp = (uint32_t)arg;
    /* Where to return to when task completes */
    *--sp = (uint32_t)casync_task_return_trampoline;
    /* Set up so we "return" to the task function when restoring context */
    *--sp = (uint32_t)function;

    /* Context */
    *--sp = 0;          /* flags */
    *--sp = 0xBBBBBBBB; /* ebx */
    *--sp = 0x44444444; /* ebp */
    *--sp = 0x55555555; /* esi */
    *--sp = 0xDDDDDDDD; /* edi */
    *--sp = cw;
    *--sp = mxcsr;

    return sp;
}
