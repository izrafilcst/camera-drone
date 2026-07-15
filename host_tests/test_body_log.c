#include "unity.h"
#include "body_log_core.h"

void setUp(void) { body_log_core_safe(); }   // reset de estado entre testes
void tearDown(void) {}

static control_command_t mk(int16_t thr, int16_t str) {
    control_command_t c = { .src = CTRL_SRC_BENCH, .src_instance = 0,
                            .axis = { thr, str, 0, 0 }, .buttons = 0 };
    return c;
}

void test_forward_full_both_wheels(void) {
    control_command_t c = mk(1000, 0);
    body_log_core_apply(&c);
    int16_t l, r; body_log_core_get(&l, &r);
    TEST_ASSERT_EQUAL_INT16(1000, l);
    TEST_ASSERT_EQUAL_INT16(1000, r);
}

void test_pure_steer_opposes_wheels(void) {
    control_command_t c = mk(0, 1000);
    body_log_core_apply(&c);
    int16_t l, r; body_log_core_get(&l, &r);
    TEST_ASSERT_EQUAL_INT16(1000, l);
    TEST_ASSERT_EQUAL_INT16(-1000, r);
}

void test_saturation_positive(void) {
    control_command_t c = mk(1000, 1000);   // L=2000→sat 1000, R=0
    body_log_core_apply(&c);
    int16_t l, r; body_log_core_get(&l, &r);
    TEST_ASSERT_EQUAL_INT16(1000, l);
    TEST_ASSERT_EQUAL_INT16(0, r);
}

void test_saturation_negative(void) {
    control_command_t c = mk(-1000, -1000);  // L=-2000→sat -1000, R=0
    body_log_core_apply(&c);
    int16_t l, r; body_log_core_get(&l, &r);
    TEST_ASSERT_EQUAL_INT16(-1000, l);
    TEST_ASSERT_EQUAL_INT16(0, r);
}

void test_safe_is_neutral(void) {
    control_command_t c = mk(1000, -500);
    body_log_core_apply(&c);
    body_log_core_safe();
    int16_t l, r; body_log_core_get(&l, &r);
    TEST_ASSERT_EQUAL_INT16(0, l);
    TEST_ASSERT_EQUAL_INT16(0, r);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_forward_full_both_wheels);
    RUN_TEST(test_pure_steer_opposes_wheels);
    RUN_TEST(test_saturation_positive);
    RUN_TEST(test_saturation_negative);
    RUN_TEST(test_safe_is_neutral);
    return UNITY_END();
}
