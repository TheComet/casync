#include "jomock/jomock.h"

#include "gmock/gmock.h"

extern "C" {
#include "casync/casync.h"
}

#define NAME test_result

static int result_1;
static int result_2;

static int coro_return_arg(void* arg)
{
    return (int)(intptr_t)arg;
}
static int coro_save_result_1(void* arg)
{
    result_1 = casync_result();
    return 0;
}
static int coro_save_result_2(void* arg)
{
    result_2 = casync_result();
    return 0;
}

struct NAME : public testing::Test
{
    void TearDown() override { CLEAR_JOMOCK(); }
};

using namespace testing;

TEST_F(NAME, get_result_within_coro_works)
{
    InSequence seq;

    /* clang-format off */
    casync_gather(
        coro_save_result_1, (void*)0,
        coro_return_arg, (void*)69,
        coro_save_result_2, (void*)0,
        nullptr);
    /* clang-format on */

    ASSERT_EQ(result_1, 0);
    ASSERT_EQ(result_2, 69);
}
