/* example4 demonstrates:
 *   1) Overriding default memory allocator functions
 *   2) Using guard pages to detect and recover from stack overflows and memory
 *      faults.
 */

#include "casync/casync.h"

#include <assert.h>
#include <signal.h>
#include <stdio.h>
#include <sys/mman.h>
#include <unistd.h>

static int fib(int n)
{
    if (n <= 2)
        return n;
    casync_yield();
    return fib(n - 1) + fib(n - 2);
}

static int recursive_coro(void* arg)
{
    int n = (int)(intptr_t)arg;
    printf("fib(%d) = %d\n", n, fib(n));
    return 0;
}

static int do_null_pointer_deref(void* arg)
{
    printf("Time to dereference NULL!\n");
    *(volatile int*)0 = 69; /* This is cursed */
    printf("NULL has been dereferenced (but this won't be reached)\n");
    return (void)arg, 0;
}
/*
 * NOTE: Please keep in mind that this only works as long as the interrupted
 * co-routine is not holding onto any locks at the time of the stack
 * overflow. This includes calls to glibc. There is no easy way to undo or
 * clean up state by the co-routine at this point.
 *  - One idea for recovery might be to have multiple guard pages. While it
 *    is technically not legal to call mprotect() from within a signal
 *    handler, in this case, you can probably get away with unprotecting
 *    the page that was written into. Returning from the signal handler
 *    would then allow the co-routine to continue execution. If it still
 *    ends up hitting the next page after that, only then could it be treated
 *    as a hard fault.
 *  - Expanding on the idea above, one could pre-allocate a larger "backup
 *    stack" for emergencies like this one. Since memcpy() is fine to use in
 *    signal handlers, the current stack could be copied over to the backup
 *    stack, and then it would be possible to restore execution to the
 *    backup stack. */
static void handle_stack_overflow(int sig)
{
    /* Since we do not return from this signal handler, we have to manually
     * unmask SIGSEGV for the current thread. I'm not 100% sure if there is any
     * other state that would be restored by returning, but this works in
     * practice. */
    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGSEGV);
    sigprocmask(SIG_UNBLOCK, &mask, NULL);

    /* Un-schedules current co-routine and restores context to next co-routine.
     * (this function does not return).
     *
     * This works because SIGSEGV is guaranteed to be called in the same
     * execution context as the co-routine that was interrupted (and also on the
     * same thread). As far as the scheduler is concerned, nothing is wrong. */
    casync_exit(0);
    (void)sig;
}

static void* alloc_stack(int* size)
{
    int page_size = sysconf(_SC_PAGE_SIZE);

    uint8_t* stack = mmap(
        NULL,
        page_size * 8,
        PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANONYMOUS,
        -1,
        0);
    assert(stack != MAP_FAILED);

    /*
     * Recall that on x86/64 the stack pointer grows downwards. Also recall (or
     * refer to casync.c) that the co-routine header will be written into the
     * beginning of this memory. This necessarily means that the first page must
     * be writable, and cannot be used as a guard page. We must therefore
     * protect the second and the last page, and let the stack pointer move
     * between those two pages.
     *       _______________________
     *      | coro header (page 1)  |
     *      |-----------------------|
     *      | Guard page (Page 2)   |
     *      | Page 3                |
     *      | Page 4                |
     *      | Page 5                |
     *      | Page 6                |
     *      | Page 7                | <--- Stack pointer must start here
     *      | Guard page (Page 8)   |
     *      |_______________________|
     */
    mprotect(stack + page_size * 1, page_size, PROT_NONE);
    mprotect(stack + page_size * 7, page_size, PROT_NONE);

    /* We will return a size that is one page smaller than the actual size
     * allocated. This is so the stack pointer initially points to page 7 (the
     * first writable page) instead of page 8. */
    *size = page_size * 7;

    return stack;
}

static void free_stack(void* stack, int size)
{
    /* Don't forget to add back the page we removed */
    int page_size = sysconf(_SC_PAGE_SIZE);
    munmap(stack, size + page_size);
}

int main(void)
{
    int result;

    static unsigned char alt_stack[SIGSTKSZ] __attribute__((aligned(16)));
    struct sigaction     sa = {0};
    stack_t              ss = {0};

    /* The signal handler cannot execute on the active thread's stack, because
     * it will have overflown. We can use sigaltstack() to configure an
     * "alternative stack" used by the signal handler to get around this
     * problem. */
    ss.ss_sp = alt_stack;
    ss.ss_size = sizeof(alt_stack);
    sigaltstack(&ss, NULL);

    sa.sa_handler = handle_stack_overflow;
    sa.sa_flags = SA_ONSTACK; /* Make sure to use the alternative stack */
    sigaction(SIGSEGV, &sa, NULL);

    fprintf(
        stderr,
        "Running recursive_coro() twice -- Second will print a result after "
        "the first one explodes.\n");
    /* clang-format off */
    result = casync_gather_with_allocator(alloc_stack, free_stack,
        recursive_coro, (void*)10000,  /* explode the stack */
        recursive_coro, (void*)20,
        NULL);
    /* clang-format on */

    fprintf(
        stderr,
        "Running recursive_coro() twice -- First will print a result after "
        "the second one explodes.\n");
    /* clang-format off */
    result = casync_gather_with_allocator(alloc_stack, free_stack,
        recursive_coro, (void*)20,
        recursive_coro, (void*)10000,  /* explode the stack */
        NULL);
    /* clang-format on */

    fprintf(stderr, "Running recursive_coro() twice -- Both will explode\n");
    /* clang-format off */
    result = casync_gather_with_allocator(alloc_stack, free_stack,
        recursive_coro, (void*)10000,  /* explode the stack */
        recursive_coro, (void*)10000,  /* explode the stack */
        NULL);
    /* clang-format on */

    fprintf(stderr, "Running do_null_pointer_deref() twice.\n");
    /* clang-format off */
    result = casync_gather_with_allocator(alloc_stack, free_stack,
        do_null_pointer_deref, NULL,
        do_null_pointer_deref, NULL,
        NULL);
    /* clang-format on */

    return result;
}
