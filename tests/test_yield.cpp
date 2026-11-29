#include "helpers.hpp"
#include "jomock/jomock.h"

#include "gmock/gmock.h"
#include <fenv.h>
#include <xmmintrin.h>

#define NAME test_yield

extern "C" {
#include "casync/casync.h"

void*        casync_next(void* sp);
void         casync_restore(void* sp);
extern void* casync_init_stack(
    int (*function)(void*), void* arg, void* stack_buffer, int stack_size);
}

static uint8_t stack[1024 * 32];

static int coro_stub(void*)
{
    return 0;
}

struct NAME : public testing::Test
{
    decltype(JOMOCK(casync_next)) next_mock = JOMOCK(casync_next);
    decltype(JOMOCK(casync_exit)) exit_mock = JOMOCK(casync_exit);

    void TearDown() override { CLEAR_JOMOCK(); }
};

using namespace testing;

TEST_F(NAME, stack_alignment)
{
    void* main_sp = nullptr;
    void* coro_sp = casync_init_stack(coro_stub, nullptr, stack, sizeof(stack));
    bool  coro_stack_was_aligned = false;
    auto  check_align = [&coro_stack_was_aligned](void*) -> int
    {
        coro_stack_was_aligned = is_stack_aligned_16();
        return 0;
    };
    bool scheduler_call_was_aligned = false;
    auto switch_to_coro =
        [&main_sp, coro_sp, &scheduler_call_was_aligned](void* old_sp) -> void*
    {
        main_sp = old_sp;
        scheduler_call_was_aligned = is_stack_aligned_16();
        return coro_sp;
    };
    bool exit_call_was_aligned = false;
    auto switch_to_main = [&main_sp, &exit_call_was_aligned](int)
    {
        assert(main_sp != nullptr);
        exit_call_was_aligned = is_stack_aligned_16();
        casync_restore(main_sp);
    };
    InSequence seq;
    EXPECT_CALL(next_mock, JOMOCK_FUNC(_)).WillOnce(Invoke(switch_to_coro));
    EXPECT_CALL(JOMOCK(coro_stub), JOMOCK_FUNC(_))
        .WillOnce(Invoke(check_align));
    EXPECT_CALL(exit_mock, JOMOCK_FUNC(_)).WillOnce(Invoke(switch_to_main));

    casync_yield();

    EXPECT_TRUE(coro_stack_was_aligned);
    EXPECT_TRUE(scheduler_call_was_aligned);
    EXPECT_TRUE(exit_call_was_aligned);
}

TEST_F(NAME, coro_argument_is_correct)
{
    void* main_sp = nullptr;
    void* coro_sp =
        casync_init_stack(coro_stub, (void*)0x1234, stack, sizeof(stack));
    void* received_arg = nullptr;
    auto  coro = [&received_arg](void* arg) -> int
    {
        received_arg = arg;
        return 0;
    };
    auto switch_to_coro = [&main_sp, coro_sp](void* old_sp) -> void*
    {
        main_sp = old_sp;
        return coro_sp;
    };
    auto switch_to_main = [&main_sp](int)
    {
        assert(main_sp != nullptr);
        casync_restore(main_sp);
    };
    InSequence seq;
    EXPECT_CALL(next_mock, JOMOCK_FUNC(_)).WillOnce(Invoke(switch_to_coro));
    EXPECT_CALL(JOMOCK(coro_stub), JOMOCK_FUNC(_)).WillOnce(Invoke(coro));
    EXPECT_CALL(exit_mock, JOMOCK_FUNC(_)).WillOnce(Invoke(switch_to_main));

    casync_yield();

    EXPECT_EQ(received_arg, (void*)0x1234);
}

TEST_F(NAME, coro_return_value_is_correct)
{
    void* main_sp = nullptr;
    void* coro_sp = casync_init_stack(coro_stub, nullptr, stack, sizeof stack);
    auto  coro = [](void* arg) -> int
    {
        return 0x5678;
    };
    auto switch_to_coro = [&main_sp, coro_sp](void* old_sp) -> void*
    {
        main_sp = old_sp;
        return coro_sp;
    };
    int  returned_value = 0;
    auto switch_to_main = [&main_sp, &returned_value](int retval)
    {
        returned_value = retval;
        assert(main_sp != nullptr);
        casync_restore(main_sp);
    };
    InSequence seq;
    EXPECT_CALL(next_mock, JOMOCK_FUNC(_)).WillOnce(Invoke(switch_to_coro));
    EXPECT_CALL(JOMOCK(coro_stub), JOMOCK_FUNC(_)).WillOnce(Invoke(coro));
    EXPECT_CALL(exit_mock, JOMOCK_FUNC(_)).WillOnce(Invoke(switch_to_main));

    casync_yield();

    EXPECT_EQ(returned_value, 0x5678);
}

TEST_F(NAME, x87_control_word_is_inherited_and_preserved)
{
    void* main_sp = nullptr;
    fesetround(FE_UPWARD);
    void* coro_sp = casync_init_stack(coro_stub, nullptr, stack, sizeof(stack));
    fesetround(FE_TONEAREST);
    int  coro_mode_on_entry = 0;
    int  coro_mode_after_yield = 0;
    auto change_mode = [&coro_mode_on_entry,
                        &coro_mode_after_yield](void*) -> int
    {
        coro_mode_on_entry = fegetround();
        fesetround(FE_DOWNWARD);
        casync_yield();
        coro_mode_after_yield = fegetround();
        return 0;
    };
    auto switch_to_coro = [&main_sp, coro_sp](void* old_sp) -> void*
    {
        main_sp = old_sp;
        return coro_sp;
    };
    auto dont_switch = [](void* sp) -> void*
    {
        return sp;
    };
    auto switch_to_main = [&main_sp](int)
    {
        assert(main_sp != nullptr);
        casync_restore(main_sp);
    };
    InSequence seq;
    EXPECT_CALL(next_mock, JOMOCK_FUNC(_)).WillOnce(Invoke(switch_to_coro));
    EXPECT_CALL(JOMOCK(coro_stub), JOMOCK_FUNC(_))
        .WillOnce(Invoke(change_mode));
    EXPECT_CALL(next_mock, JOMOCK_FUNC(_)).WillOnce(Invoke(dont_switch));
    EXPECT_CALL(exit_mock, JOMOCK_FUNC(_)).WillOnce(Invoke(switch_to_main));

    casync_yield();

    ASSERT_EQ(coro_mode_on_entry, FE_UPWARD);
    ASSERT_EQ(coro_mode_after_yield, FE_DOWNWARD);
    ASSERT_EQ(fegetround(), FE_TONEAREST);
}

TEST_F(NAME, xmm_control_and_status_register_is_inherited_and_preserved)
{
    void* main_sp = nullptr;
    int   csr = _mm_getcsr();
    _mm_setcsr(csr | (1 << 15));
    void* coro_sp = casync_init_stack(coro_stub, nullptr, stack, sizeof(stack));
    _mm_setcsr(csr);
    int  coro_csr_on_entry = 0;
    int  coro_csr_after_yield = 0;
    auto change_mode = [&coro_csr_on_entry, &coro_csr_after_yield](void*) -> int
    {
        coro_csr_on_entry = _mm_getcsr();
        _mm_setcsr(coro_csr_on_entry | (1 << 6));
        casync_yield();
        coro_csr_after_yield = _mm_getcsr();
        return 0;
    };
    auto switch_to_coro = [&main_sp, coro_sp](void* old_sp) -> void*
    {
        main_sp = old_sp;
        return coro_sp;
    };
    auto dont_switch = [](void* sp) -> void*
    {
        return sp;
    };
    auto switch_to_main = [&main_sp](int)
    {
        assert(main_sp != nullptr);
        casync_restore(main_sp);
    };
    InSequence seq;
    EXPECT_CALL(next_mock, JOMOCK_FUNC(_)).WillOnce(Invoke(switch_to_coro));
    EXPECT_CALL(JOMOCK(coro_stub), JOMOCK_FUNC(_))
        .WillOnce(Invoke(change_mode));
    EXPECT_CALL(next_mock, JOMOCK_FUNC(_)).WillOnce(Invoke(dont_switch));
    EXPECT_CALL(exit_mock, JOMOCK_FUNC(_)).WillOnce(Invoke(switch_to_main));

    casync_yield();

    ASSERT_EQ(coro_csr_on_entry, csr | (1 << 15));
    ASSERT_EQ(coro_csr_after_yield, csr | (1 << 15) | (1 << 6));
    ASSERT_EQ(_mm_getcsr(), csr);
}
