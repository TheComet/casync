# Coroutines in C

I was inspired by [Coroutines in C by Simon Tatham](https://www.chiark.greenend.org.uk/~sgtatham/coroutines.html).

Unlike  the  article,  though, this library implements a very simple round-robin
scheduler  with  a  proper  context  switching  mechanism  to transfer execution
between  co-routines.

Round-robin  means:  All  co-routines  have  equal  priority  and  execution  is
transferred one after the other in a circle.

# Building / Using as a library

The  simplest  way  to include casync in your own project is probably to add the
source   files  directly.  casync  consists  of  one  header  file,  and  a  few
platform-specific source files.

For example, these are the files required for x86_64-linux:

  + ```include/casync/casync.h```
  + ```src/casync.c```
  + ```src/arch/stack_x86_64_sysv64.c```
  + ```src/arch/yield_gas_x86_64_sysv64.s```

These are the files required for x86_64-windows:

  + ```include/casync/casync.h```
  + ```src/casync.c```
  + ```src/arch/stack_x86_64_win64.c```
  + ```src/arch/yield_masm_x86_64_win64.asm```

There   are  additionally  some  platform-specific  utility  functions  such  as
```casync_sleep_ns()```.  These  are  optional, but if you need these functions,
you must also add one of the following source files:

  + ```src/sleep_posix.c```
  + ```src/sleep_win32.c```

# Usage

The API is kept as simple as possible. The two main functions are:
  +  ```casync_yield()```:  A  co-routine  calls this whenever it wants to "give
     up"/"yield", i.e. transfer execution to another co-routine. Typically, this
     is  done  when  it  needs  to  wait  for  data, or wait for an event. Every
     co-routine  must  call this at some point, otherwise nobody else gets their
     turn to execute.
  + ```casync_gather()```:  "Gathers"  the  results  of  co-routines.  Runs  all
    co-routines until they are done.

For example:

```c
#include "casync/casync.h"
#include <stdio.h>

static int task(void* arg) {
    fprintf(stderr, "task %d\n", (int)(intptr_t)arg);
    casync_yield();
    fprintf(stderr, "task %d\n", (int)(intptr_t)arg);
    return 0;
}

int main(void) {
    fprintf(stderr, "Executing tasks as normal functions...\n");
    task((void*)1);
    task((void*)2);

    fprintf(stderr, "Executing tasks as co-routines...\n");
    return casync_gather(
        task, (void*)1,
        task, (void*)2,
        NULL);
}
```

Prints:

```
Executing tasks as normal functions...
task 1
task 1
task 2
task 2
Executing tasks as co-routines...
task 1
task 2
task 1
task 2
```

As you can see, the the ```task()``` function is executed as a co-routine twice,
and execution jumps between the two via ```casync_yield()```.

Also  notice  how  it's  possible to call a co-routine from a "normal" function,
without  the  need  of  a  scheduler.  When  a  co-routine  is  called directly,
```casync_yield()``` will return immediately and do nothing.

# Stack memory

The  "normal"  API uses ```malloc()``` internally to allocate the stack for each
co-routine. The default stack size is 1M.

## Allocating stack memory ahead of time ("static")

If you want to supply  your  own memory to be used as stack space, then you can
use  the  ```_static()```  functions such as ```casync_gather_static()```.  For
example, if you  know  that  you  will  have  at  most  5  co-routines  running
simulatneously in a call to ```gather```, then you  can  define  the  memory up
front:

```c
 static size_t stacks[1024 * 64][5];
 struct casync_task* freelist = casync_stack_pool_init_linear(stacks,
     sizeof(stacks) / sizeof(*stacks),
     sizeof(*stacks) / sizeof(**stacks));
 ```

The  memory  does  not  have  to  be  aligned  explicitly;  casync  will do this
automatically for you when initializing the memory.

The freelist can then be passed to ```gather```:

```c
casync_gather_static(freelist,
    task1, (void*)1,
    task2, (void*)2,
    NULL);
```

Be   careful   when   re-using   the   freelist   with   subsequent   calls   to
```casync_gather_static()```. Co-routines are not guaranteed to terminate in the
same order they were allocated, so their positions in the freelist might change.
For  this  reason,  it  is  best  to  initialize the freelist every time you use
```gather()```:

```c
casync_gather_static(
    casync_stack_pool_init_linear(stacks,
    sizeof(stacks) / sizeof(*stacks),
    sizeof(*stacks) / sizeof(**stacks)),
        task1, (void*)1,
        task2, (void*)2,
        NULL);
```

## Overriding the stack memory allocator

If    you    want   to   override   the   default   allocator,   you   can   use
```casync_gather_with_allocator()```.  For  example, you might want to add guard
pages   using   ```mprotect()```   to   catch  stack  overflows/underflows.  See
```example4.c``` for a complete demonstration of this idea.

```c
static void* alloc_stack(int* size) {
    int page_size = sysconf(_SC_PAGE_SIZE);
    *size = page_size * 128;
    uint8_t* stack = mmap(
        NULL,
        *size,
        PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANONYMOUS,
        -1, 0);
    return stack;
}

static void free_stack(void* stack, int size) {
    int page_size = sysconf(_SC_PAGE_SIZE);
    munmap(stack, size + page_size);
}

int main() {
    return casync_gather_with_allocator(
        alloc_stack, free_stack,
        task1, (void*)1,
        task2, (void*)2,
        NULL);
}
```

# Starting co-routines dynamically

This  use-case  is  covered  in ```example3.c``` where a server will start a new
co-routine  for  every  client  that  joins.  This  is  accomplished  using  the
```casync_start()``` function. ```casync_start()``` will create a new co-routine
and add it to the active list within the current ```gather()``` context. It will
be  as  if  you  had  called ```gather()``` with the co-routine added there. For
example:

```c
static int dynamic(void* arg) {
    fprintf(stderr, "dynamic\n");
    return 0;
}

static int task(void* arg) {
    casync_start(dynamic, NULL);
    fprintf(stderr, "task %d\n", (int)(intptr_t)arg);
    casync_yield();
    fprintf(stderr, "task %d\n", (int)(intptr_t)arg);

    return 0;
}

int main(void) {
    return casync_gather(
        task, (void*)1,
        task, (void*)2,
        NULL);
}
```

This will print:

```
task 1
task 2
dynamic
task 1
dynamic
task 2
```

As  you can see, ```dynamic``` is printed twice. Why? Well, because ```task()```
is  run  twice,  and  each  instance of ```task()``` adds ```dynamic``` as well.

# Error Handling

Co-routines  can  return  an integer status code to indicate success or failure.
Returning  0  indicates  success.  Returning any other value indicates an error.

If  any co-routine returns an error, then the same error value will be returned
by  ```gather()```.  Note,  though,  that all co-routines must  still  complete
before ```gather()```  can  return. ```gather()``` will return the value of the
last co-routine that returned an error.

If you want multiple co-routines to all exit if an error occurs, you can use the
function  ```casync_result()```  to get the last error (if one exists), like so:

```c
int task1(void* arg) {
    return -1;  /* make other task exit */
}

int task2(void* arg) {
    while (wait_for_data) {
        casync_yield();
        if (casync_result() != 0)
            return -1;  /* An error occurred in another co-routine somewhere */
    }

    return 0;
}
```

If this ends up being a common pattern, you could create a helper function, like
this:

```c
static int yield_or_error(void) {
    casync_yield();
    return casync_result() == 0;
}
```

Then the logic becomes:

```c
int task2(void* arg) {
    while (wait_for_data) {
        if (yield_or_error())
            return -1;
    }

    return 0;
}
```
