#include "casync/casync.h"

#include <assert.h>
#include <stdarg.h>
#include <stdlib.h>

#if defined(_MSC_VER)
#    define THREADLOCAL __declspec(thread)
#else
#    define THREADLOCAL __thread
#endif

/*
 * Each block of stack memory begins with a "casync_coro" structure as its
 * header. The workable stack memory follows immediately after. When a
 * co-routine is switched in, the CPU's stack pointer will point into this
 * memory. When a co-routine is switched out, the CPU's stack pointer is saved
 * into the "stack" member so it can be restored later:
 *
 *                            ______________
 *                           | stack* ----------+
 *                           | next*        |   |
 *                           | size         |   |
 *                           |--------------|   |
 *                           |              |   |
 *                                  ...         |
 *                           |              |   |
 *                           |(top of stack)|<--+
 *                           |______________|
 *
 * This means on x86/64 (or other platforms where stacks grow downwards) a stack
 * overflow will overwrite the fields in this structure.
 * example5.c shows how you can use mmap() and mprotect() to detect and handle
 * those cases.
 *
 * There are two lists of co-routines: The "active" list and the "finished"
 * list. The active list is circular, meaning, repeatedly selecting the
 * "active->next" co-routine will eventually land you back where you started.
 * This allows us to easily run each co-routine in succession and return back to
 * the main thread.
 *
 * Co-routines that complete (by returning) are taken out of the active list
 * and placed into the finished list. The finished list also acts as a freelist.
 * casync_start() re-uses the stack memory to start new co-routines. Once all
 * co-routines are done, the finished list is freed (if necessary).
 *
 *                     +-------------------------------------------------------+
 *                     |    ______________               ______________        |
 *                   +-+-->| stack*       |---+     |-->| stack*       |---+   |
 *                   |     | next*        |---|-----+   | next*        |---|---+
 *                   |     | size         |   |         | size         |   |
 *                   |     |--------------|   |         |--------------|   |
 *                   |     |              |   |         |              |   |
 *                   |            ...         |                ...         |
 *                   |     |              |   |         |(top of stack)|<--+
 *      ___________  |     |(top of stack)|<--+         |              |
 *  +->| active*   |-+     |______________|             |______________|
 *  |  | finished* |---+
 *  |  |___________|   |
 *  |                  |
 *  |                  |     ______________               ______________
 *  current_group      +-->| stack*       |         |-->| stack*       |
 *                         | next*        |---------+   | next*        |--> NULL
 *                         | size         |             | size         |
 *                         |--------------|             |--------------|
 *                         |              |             |              |
 *                                ...                          ...
 *                         |              |             |              |
 *                         |              |             |              |
 *                         |______________|             |______________|
 *
 * There is a special co-routine known as the "control", which does not have
 * any stack memory. Instead, it is used to save/restore the main thread. The
 * control co-routine can never be "finished", because there is no callback
 * function associated with it. Detecting completion of all co-routines is done
 * by checking if the control points to itself, i.e. "active->next == active".
 * This works because the active list is circular.
 *
 * Finally, there is a global pointer "casync_current_group". This has two
 * purposes:
 *   1) The active co-routine must be global in order for the scheduler to be
 *      able to find the next co-routine.
 *   2) It is possible to nest groups, i.e. a co-routine in a group can start
 *      another group of co-routines. The global pointer lets us recursively
 *      walk the "tree" of groups as execution transfers to each co-routine.
 */

struct casync_coro
{
    /* The CPU stack pointer is saved here.
     * NOTE: This MUST be placed at base+0 in the struct, because the asm code
     * depends on it being there. */
    void* stack;

    /* Scheduler uses this to select the next co-routine.
     * NOTE: This MUST be placed at base+4 (32-bit) / base+8 (64-bit) in the
     * struct, because the asm code depends on it being there. */
    struct casync_coro* next;

    /* Size (in bytes) of the stack memory. The size is necessary because on
     * x86/64, the stack grows downwards, so we need it to find the end of the
     * stack memory in order to initialize it with casync_init_stack() */
    int stack_size;
};

struct casync_group
{
    /* Points to the currently executing co-routine. When the scheduler changes
     * co-routine, it will update this pointer to: "active = active->next". Keep
     * in mind that the active list is a circular list. Repeatedly selecting the
     * next co-routine will eventually land you back at the first co-routine
     * again. NOTE: This MUST be placed at base+0 in the struct, because the asm
     * code depends on it being there. */
    struct casync_coro* active;

    /* When a co-routine completes, it is unlinked from the "active" list and
     * placed here into the "finished" list. "finshed" also acts as a freelist.
     */
    struct casync_coro* finished;

    /* This is used to save/restore the main thread. It does not have any stack
     * memory (well, not quite true. It points to the main thread's stack) */
    struct casync_coro control;

    /* Allocator functions for stack memory */
    void* (*alloc_stack)(int* size);

    /* If any co-routine returns a non-zero value, then it is saved here */
    int result;
};

THREADLOCAL struct casync_group* casync_current_group;

/* Implemented in assembly. This will load "sp" into the CPU's stack pointer,
 * and then pop all context from that stack and return, effectively "starting"
 * or "returning" to that co-routine. */
extern void casync_restore(void* sp);

/* Architecture dependent function. This will initialize the stack memory in
 * such a way so that it can be "restored" */
extern void* casync_init_stack(
    int (*function)(void*), void* arg, void* stack_buffer, int stack_size);

/* -------------------------------------------------------------------------- */
void casync_exit(int return_code)
{
    struct casync_coro *t, *prev;

    if (return_code != 0)
        casync_current_group->result = return_code;

    /* Take current co-routine out of the group */
    prev = t = casync_current_group->active;
    while (prev->next != t)
        prev = prev->next;
    prev->next = t->next;

    /* Insert active co-routine into finished list */
    t->next = casync_current_group->finished;
    casync_current_group->finished = t;

    /* Switch to next active co-routine */
    casync_current_group->active = prev->next;
    casync_restore(prev->next->stack);
}

/* -------------------------------------------------------------------------- */
void* casync_next(void* sp)
{
    struct casync_coro*  active;
    struct casync_group* group;

    group = casync_current_group;
    if (group == NULL)
        return sp;

    active = casync_current_group->active;
    active->stack = sp;
    active = active->next;
    casync_current_group->active = active;
    return active->stack;
}

/* -------------------------------------------------------------------------- */
int casync_result(void)
{
    if (casync_current_group != NULL)
        return casync_current_group->result;
    return 0;
}

/* -------------------------------------------------------------------------- */
static void
add_coro_to_active_list(struct casync_group* group, struct casync_coro* coro)
{
    struct casync_coro* prev = group->active;
    while (prev->next != group->active)
        prev = prev->next;
    prev->next = coro;
    coro->next = group->active;
}

/* -------------------------------------------------------------------------- */
static void group_init(struct casync_group* group)
{
    /* Initial state is to have the control point to itself (no other
     * co-routines), and make control the active co-routine */
    group->control.next = &group->control;
    group->active = &group->control;
    group->finished = NULL;
    group->alloc_stack = NULL;
}

/* -------------------------------------------------------------------------- */
static void group_start_new_coro(
    struct casync_group* group, int (*function)(void*), void* arg)
{
    struct casync_coro* coro = group->finished;
    if (coro != NULL) /* Try to re-use memory from the freelist first */
        group->finished = group->finished->next;
    else
    {
        int stack_size = 0;
        coro = group->alloc_stack(&stack_size);
        coro->stack_size = stack_size;
        assert(stack_size > 0);
    }

    coro->stack = casync_init_stack(function, arg, coro, coro->stack_size);
    add_coro_to_active_list(group, coro);
}

/* -------------------------------------------------------------------------- */
static void group_start_static(
    struct casync_group* group, int (*function)(void*), void* arg)
{
    /* Take memory from freelist */
    struct casync_coro* coro = group->finished;
    assert(coro != NULL);
    group->finished = group->finished->next;

    coro->stack = casync_init_stack(function, arg, coro, coro->stack_size);
    add_coro_to_active_list(group, coro);
}

/* -------------------------------------------------------------------------- */
void casync_start_static(int (*function)(void*), void* arg)
{
    group_start_static(casync_current_group, function, arg);
}

/* -------------------------------------------------------------------------- */
void casync_start(int (*function)(void*), void* arg)
{
    group_start_new_coro(casync_current_group, function, arg);
}

/* -------------------------------------------------------------------------- */
static int run_group(struct casync_group* group)
{
    group->result = 0;

    while (1)
    {
        /* This allows nesting gather() calls */
        struct casync_group* parent_group = casync_current_group;
        casync_current_group = group;
        {
            /* This will hand over execution to each co-routine, until it
             * returns back to us here, because the active list is circular. */
            assert(group->active == &group->control);
            casync_yield();
        }
        casync_current_group = parent_group;

        /* There are no more co-routines in the list? */
        if (&group->control == group->control.next)
            break;

        /* Context switch to parent casync_gather(), if one exists. The parent
         * group will eventually return execution back to us here. This allows
         * multiple groups to run at the same time. The parent group can not
         * exit before we exit, because it is waiting for its gather() call to
         * finish. */
        if (casync_current_group)
            casync_yield();
    }

    return group->result;
}

/* -------------------------------------------------------------------------- */
static void* default_alloc_stack(int* out_size)
{
    *out_size = 1024 * 1024;
    return malloc(*out_size);
}
int casync_vgather(int (*function)(void*), void* arg, va_list ap)
{
    struct casync_group group;
    struct casync_coro* t;
    struct casync_coro* next;
    int                 rc;

    group_init(&group);
    group.alloc_stack = default_alloc_stack;

    group_start_new_coro(&group, function, arg);
    while (1)
    {
        function = va_arg(ap, int (*)(void*));
        if (function == NULL)
            break;
        arg = va_arg(ap, void*);
        group_start_new_coro(&group, function, arg);
    }

    rc = run_group(&group);

    /* One difference compared to static version: We have to free the stack
     * memory again */
    for (t = group.finished; t; t = next)
    {
        next = t->next;
        free(t);
    }

    return rc;
}
int casync_gather(int (*function)(void*), void* arg, ...)
{
    int     rc;
    va_list ap;
    va_start(ap, arg);
    rc = casync_vgather(function, arg, ap);
    va_end(ap);
    return rc;
}

/* -------------------------------------------------------------------------- */
int casync_vgather_with_allocator(
    void* (*alloc_stack)(int* size),
    void (*free_stack)(void* stack, int size),
    int (*function)(void*),
    void*   arg,
    va_list ap)
{
    struct casync_group group;
    struct casync_coro* t;
    struct casync_coro* next;
    int                 rc;

    group_init(&group);
    group.alloc_stack = alloc_stack;

    group_start_new_coro(&group, function, arg);
    while (1)
    {
        function = va_arg(ap, int (*)(void*));
        if (function == NULL)
            break;
        arg = va_arg(ap, void*);
        group_start_new_coro(&group, function, arg);
    }

    rc = run_group(&group);

    /* One difference compared to static version: We have to free the stack
     * memory again */
    for (t = group.finished; t; t = next)
    {
        next = t->next;
        free_stack(t, t->stack_size);
    }

    return rc;
}
int casync_gather_with_allocator(
    void* (*alloc_stack)(int* size),
    void (*free_stack)(void* stack, int size),
    int (*function)(void*),
    void* arg,
    ...)
{
    int     rc;
    va_list ap;
    va_start(ap, arg);
    rc = casync_vgather_with_allocator(
        alloc_stack, free_stack, function, arg, ap);
    va_end(ap);
    return rc;
}

/* -------------------------------------------------------------------------- */
int casync_vgather_static(
    struct casync_coro* freelist, int (*function)(void*), void* arg, va_list ap)
{
    struct casync_group group;

    group_init(&group);
    group.finished = freelist;

    group_start_static(&group, function, arg);
    while (1)
    {
        function = va_arg(ap, int (*)(void*));
        if (function == NULL)
            break;
        arg = va_arg(ap, void*);
        group_start_static(&group, function, arg);
    }

    return run_group(&group);
}
int casync_gather_static(
    struct casync_coro* freelist, int (*function)(void*), void* arg, ...)
{
    int     rc;
    va_list ap;
    va_start(ap, arg);
    rc = casync_vgather_static(freelist, function, arg, ap);
    va_end(ap);
    return rc;
}

/* -------------------------------------------------------------------------- */
struct casync_coro* casync_stack_pool_init_linear(
    void* stacks_memory, int stack_size, int stack_count)
{
    int                 i;
    struct casync_coro* freelist = NULL;
    for (i = 0; i != stack_count; ++i)
    {
        uint8_t*            offset = (uint8_t*)stacks_memory + stack_size * i;
        struct casync_coro* t = (struct casync_coro*)offset;
        t->stack_size = stack_size;
        t->next = freelist;
        freelist = t;
    }

    return freelist;
}
