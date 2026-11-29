#pragma once

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

struct casync_coro;

/*!
 * @brief Transfers control to another co-routine. This is typically called
 * when waiting on an I/O operation. For example:
 *
 *   ```c
 *   while ((rc = recv(...)) == -1 && (errno == EAGAIN || errno == EWOULDBLOCK))
 *       casync_yield();
 *   ```
 *
 * @note Calling this outside of a gather() will be a no-op. This allows you to
 * create multi-purpose functions that can be called normally as well.
 */
extern void casync_yield(void);

/*!
 * @brief Immediately kills the co-routine.
 * @warning I don't think I need to warn you about what this means regarding
 * cleaning up resources. Hint: You won't have any way to clean up resources.
 */
void casync_exit(int result);

/*! Gets the value of the most recent co-routine to have returned non-zero (or
 * to have called casync_exit() with a non-zero value) in the currently active
 * group. Otherwise, returns 0.
 *
 * Co-routines can use this for error handling, for example:
 *
 *   ```c
 *   static int my_coro(void* arg) {
 *       while (wait_for_some_flag) {
 *           if (casync_yield(), casync_result())
 *               return -1;
 *       }
 *
 *       return 0;
 *   }
 */
int casync_result(void);

/*!
 * @brief Starts a new co-routine that will run in parallel with the rest of
 * the currently active co-routines within the current async_gather() context.
 *
 * In the _static version, the new co-routine allocates its stack from the pool
 * of static memory that was passed to casync_gather_static(). In the normal
 * version, the memory is allocated using malloc() and freed before the
 * function returns.
 *
 * @note If casync_gather_with_allocator() was used, then casync_start() will
 * also allocate and free its stack memory from those same allocators.
 */
void casync_start(int (*function)(void*), void* arg);
void casync_start_static(int (*function)(void*), void* arg);

/*!
 * @brief Manages execution of a set of co-routines. The function will only
 * return after all co-routines have completed.
 *
 * By default, stack memory is allocated and freed using malloc()/free() and
 * defaults to 1MiB.
 *
 * In the _static version, each co-routine allocates its stack from a pool of
 * memory. You can create a freelist from a pool of memory with @see
 * casync_stack_pool_init_linear(). In the normal version, the memory is
 * allocated using malloc() and freed before the function returns.
 *
 * In the _with_allocator version, each co-routine allocates and frees its
 * stack by calling the supplied functions. You might want to instead use
 * mmap() with guard pages to detect stack overflows. See example4.c for a
 * complete example on how to do this.
 *
 * Each co-routine expects a function pointer followed by a user-pointer, which
 * is passed to the co-routine function as an argument. Examples:
 *
 *   ```c
 *   struct arg arg1 = {...};
 *   struct arg arg2 = {...};
 *
 *   casync_gather(
 *     my_coroutine_1, &arg1,
 *     my_coroutine_2, &arg2,
 *     NULL);
 *
 *   casync_gather_static(freelist,
 *     my_coroutine_1, &arg1,
 *     my_coroutine_2, &arg2,
 *     NULL);
 *  ```
 *
 * When  nesting  multiple  ```casync_gather()``` calls, co-routines  in outer
 * gathers are still executed. This is by design.
 */
int casync_gather(int (*function)(void*), void* arg, ...);
int casync_vgather(int (*function)(void*), void* arg, va_list ap);
int casync_gather_static(
    struct casync_coro* freelist, int (*function)(void*), void* arg, ...);
int casync_vgather_static(
    struct casync_coro* freelist,
    int (*function)(void*),
    void*   arg,
    va_list ap);
int casync_gather_with_allocator(
    void* (*alloc_stack)(int* size),
    void (*free_stack)(void* stack, int size),
    int (*function)(void*),
    void* arg,
    ...);
int casync_vgather_with_allocator(
    void* (*alloc_stack)(int* size),
    void (*free_stack)(void* stack, int size),
    int (*function)(void*),
    void*   arg,
    va_list ap);

/*!
 * @brief Initialize stack memory to be used with casync_gather_static(). For
 * example, if you want to create a pool of 5 stacks, each with 1024*64 words of
 * memory:
 *
 *   ```c
 *   static uint8_t stacks[1024 * 1024][5];
 *   freelist = casync_stack_pool_init_linear(stacks,
 *     sizeof(stacks) / sizeof(*stacks),
 *     sizeof(*stacks) / sizeof(**stacks));
 *   ```
 * @note The stack memory has no alignment requirements, because casync takes
 * care of aligning the stack pointer correctly internally when initializing
 * the stack.
 * @note Due to internals, you need to call this function every time before
 * calling casync_gather_static(), as there is no guarantee the co-routines
 * will finish in the same order the freelist is initialized in. Or in other
 * words: The freelist pointer is not guaranteed to point to the first piece of
 * memory after casync_gather_static() returns.
 */
struct casync_coro* casync_stack_pool_init_linear(
    void* stacks_memory, int stack_size, int stack_count);

/*!
 * @brief Yields until the specified amount of time has passed.
 * @note Contrary to the name, no sleeping is actually performed in the current
 * implementation. The function polls sleep() and yields until the specified
 * amount of time has passed.
 */
void casync_sleep_ns(uint64_t ns);
#define casync_sleep_ms(ms) casync_sleep_ns((ms) * 1000000)
