#include <stdint.h>

extern void casync_task_start_trampoline(void);
extern void casync_task_return_trampoline(void);

/* -------------------------------------------------------------------------- */
static uint64_t* align_ptr_16(uint64_t* p)
{
    uint64_t value = (uint64_t)p;
    value &= 0xFFFFFFFFFFFFFFF0ULL;
    return (uint64_t*)value;
}

/* -------------------------------------------------------------------------- */
extern void* casync_init_stack(
    int (*function)(void*), void* arg, void* stack_buffer, int stack_size)
{
    uint16_t  cw;
    uint32_t  mxcsr;
    uint64_t  cw_and_mxcsr;
    uint64_t* sp = stack_buffer;
    int       stack_words = stack_size / sizeof(uint64_t);

    sp += stack_words; /* x86 grows downwards */
    sp = align_ptr_16(sp);

    /* Inherit x87 "CW" (control word) and SIMD "MXCSR" (control and status
     * register) from calling code */
    __asm__ volatile("fnstcw %0" : "=m"(cw));
    __asm__ volatile("stmxcsr %0" : "=m"(mxcsr));
    cw_and_mxcsr = cw | ((uint64_t)mxcsr << 32);

    /* Where to return to when task completes */
    *--sp = (uint64_t)casync_task_return_trampoline;

    /* Set up so we "return" to the task function when restoring context */
    *--sp = (uint64_t)function;

    *--sp = (uint64_t)arg; /* Gets popped into rdi */
    *--sp = (uint64_t)casync_task_start_trampoline;

    /* Context */
    *--sp = 0;                  /* flags */
    *--sp = 0xAAAAAAAAAAAAAAAA; /* rbx */
    *--sp = 0xBBBBBBBBBBBBBBBB; /* rbp */
    *--sp = 0x1515151515151515; /* r15 */
    *--sp = 0x1414141414141414; /* r14 */
    *--sp = 0x1313131313131313; /* r13 */
    *--sp = 0x1212121212121212; /* r12 */
    *--sp = cw_and_mxcsr;       /* cw + mxcsr*/

    return sp;
}
