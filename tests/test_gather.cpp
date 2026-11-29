#include "jomock/jomock.h"

#include "gmock/gmock.h"

extern "C" {
#include "casync/casync.h"
}

#define NAME test_gather

struct TestParam
{
    int (*gather_function)(int (*)(void*), void*, ...);
};

static uint8_t stacks[1024 * 1024][5];

static void* alloc_stack(int* size)
{
    *size = 1024 * 1024;
    return malloc(*size);
}
static void free_stack(void* stack, int size)
{
    (void)size;
    free(stack);
}

static void counter_changed(void*)
{
}
static int coro_decrement_until_0(void* arg)
{
    int* state = (int*)arg;
    while (*state > 0)
    {
        --*state;
        counter_changed(arg);
        casync_yield();
    }
    return 0;
}
static int coro_return_arg(void* arg)
{
    return (int)(intptr_t)arg;
}

static int gather_normal(int (*function)(void*), void* arg, ...)
{
    va_list ap;
    va_start(ap, arg);
    int rc = casync_vgather(function, arg, ap);
    va_end(ap);
    return rc;
}
static int gather_static(int (*function)(void*), void* arg, ...)
{
    va_list ap;
    va_start(ap, arg);
    int rc = casync_vgather_static(
        casync_stack_pool_init_linear(
            stacks,
            sizeof(stacks) / sizeof(*stacks),
            sizeof(*stacks) / sizeof(**stacks)),
        function,
        arg,
        ap);
    va_end(ap);
    return rc;
}
static int gather_allocator(int (*function)(void*), void* arg, ...)
{
    va_list ap;
    va_start(ap, arg);
    int rc = casync_vgather_with_allocator(
        alloc_stack, free_stack, function, arg, ap);
    va_end(ap);
    return rc;
}

struct NAME : public testing::TestWithParam<TestParam>
{
    void TearDown() override { CLEAR_JOMOCK(); }
};

using namespace testing;

TEST_F(NAME, call_coro_directly)
{
    decltype(JOMOCK(counter_changed)) changed = JOMOCK(counter_changed);

    int        state1 = 2;
    int        state2 = 3;
    InSequence seq;
    EXPECT_CALL(changed, JOMOCK_FUNC(&state1));
    EXPECT_CALL(changed, JOMOCK_FUNC(&state1));
    EXPECT_CALL(changed, JOMOCK_FUNC(&state2));
    EXPECT_CALL(changed, JOMOCK_FUNC(&state2));
    EXPECT_CALL(changed, JOMOCK_FUNC(&state2));

    coro_decrement_until_0(&state1);
    coro_decrement_until_0(&state2);

    EXPECT_EQ(state1, 0);
    EXPECT_EQ(state2, 0);
}

TEST_F(NAME, gather_simple)
{
    decltype(JOMOCK(counter_changed)) changed = JOMOCK(counter_changed);

    int        state1 = 2;
    int        state2 = 3;
    InSequence seq;
    EXPECT_CALL(changed, JOMOCK_FUNC(&state1));
    EXPECT_CALL(changed, JOMOCK_FUNC(&state2));
    EXPECT_CALL(changed, JOMOCK_FUNC(&state1));
    EXPECT_CALL(changed, JOMOCK_FUNC(&state2));
    EXPECT_CALL(changed, JOMOCK_FUNC(&state2));

    /* clang-format off */
    casync_gather(
        coro_decrement_until_0, &state1,
        coro_decrement_until_0, &state2,
        nullptr);
    /* clang-format on */

    EXPECT_EQ(state1, 0);
    EXPECT_EQ(state2, 0);
}

TEST_F(NAME, gather_static)
{
    decltype(JOMOCK(counter_changed)) changed = JOMOCK(counter_changed);

    int        state1 = 2;
    int        state2 = 3;
    InSequence seq;
    EXPECT_CALL(changed, JOMOCK_FUNC(&state1));
    EXPECT_CALL(changed, JOMOCK_FUNC(&state2));
    EXPECT_CALL(changed, JOMOCK_FUNC(&state1));
    EXPECT_CALL(changed, JOMOCK_FUNC(&state2));
    EXPECT_CALL(changed, JOMOCK_FUNC(&state2));

    /* clang-format off */
    casync_gather_static(
        casync_stack_pool_init_linear(stacks,
            sizeof(stacks) / sizeof(*stacks),
            sizeof(*stacks) / sizeof(**stacks)),
        coro_decrement_until_0, &state1,
        coro_decrement_until_0, &state2,
        nullptr);
    /* clang-format on */

    EXPECT_EQ(state1, 0);
    EXPECT_EQ(state2, 0);
}

TEST_F(NAME, gather_allocator)
{
    decltype(JOMOCK(counter_changed)) changed = JOMOCK(counter_changed);

    int        state1 = 2;
    int        state2 = 3;
    InSequence seq;
    EXPECT_CALL(changed, JOMOCK_FUNC(&state1));
    EXPECT_CALL(changed, JOMOCK_FUNC(&state2));
    EXPECT_CALL(changed, JOMOCK_FUNC(&state1));
    EXPECT_CALL(changed, JOMOCK_FUNC(&state2));
    EXPECT_CALL(changed, JOMOCK_FUNC(&state2));

    /* clang-format off */
    casync_gather_with_allocator(alloc_stack, free_stack,
        coro_decrement_until_0, &state1,
        coro_decrement_until_0, &state2,
        nullptr);
    /* clang-format on */

    EXPECT_EQ(state1, 0);
    EXPECT_EQ(state2, 0);
}

TEST_P(NAME, gather_returns_0_if_all_coros_return_0)
{
    /* clang-format off */
    int result = GetParam().gather_function(
        coro_return_arg, (void*)0,
        coro_return_arg, (void*)0,
        coro_return_arg, (void*)0,
        nullptr);
    /* clang-format on */

    ASSERT_EQ(result, 0);
}

TEST_P(NAME, gather_returns_negative_if_one_coro_returns_negative)
{
    /* clang-format off */
    int result = GetParam().gather_function(
        coro_return_arg, (void*)0,
        coro_return_arg, (void*)-69,
        coro_return_arg, (void*)0,
        nullptr);
    /* clang-format on */

    ASSERT_EQ(result, -69);
}

TEST_P(NAME, gather_returns_positive_if_one_coro_returns_positive)
{
    /* clang-format off */
    int result = GetParam().gather_function(
        coro_return_arg, (void*)0,
        coro_return_arg, (void*)69,
        coro_return_arg, (void*)0,
        nullptr);
    /* clang-format on */

    ASSERT_EQ(result, 69);
}

TEST_P(NAME, gather_returns_last_nonzero_value)
{
    /* clang-format off */
    int result = GetParam().gather_function(
        coro_return_arg, (void*)23,
        coro_return_arg, (void*)69,
        coro_return_arg, (void*)42,
        nullptr);
    /* clang-format on */

    ASSERT_EQ(result, 42);
}

static TestParam PARAMS[] = {
    {gather_normal},
    {gather_static},
    {gather_allocator},
};
INSTANTIATE_TEST_SUITE_P(Test, NAME, ValuesIn(PARAMS));
