/* example1 demonstrates:
 *   1) Basic usage
 */

#include "casync/casync.h"

#include <stdio.h>

static int task(void* arg)
{
    fprintf(stderr, "task %d\n", (int)(intptr_t)arg);
    casync_yield();
    fprintf(stderr, "task %d\n", (int)(intptr_t)arg);
    return 0;
}

int main(void)
{
    fprintf(stderr, "Executing tasks as normal functions...\n");
    task((void*)1);
    task((void*)2);

    fprintf(stderr, "Executing tasks as co-routines...\n");
    return casync_gather(
        task, (void*)1,
        task, (void*)2,
        NULL);
}
