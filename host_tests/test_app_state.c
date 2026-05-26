#include "unity.h"
#include "app_state.h"

void setUp(void) { app_state_init(); }
void tearDown(void) {}

void test_default_link_is_init(void) {
    TEST_ASSERT_EQUAL_INT(LINK_INIT, app_state_get_link());
}

void test_set_get_link(void) {
    app_state_set_link(LINK_RUNNING);
    TEST_ASSERT_EQUAL_INT(LINK_RUNNING, app_state_get_link());
}

void test_default_level_is_L1(void) {
    TEST_ASSERT_EQUAL_INT(L1, app_state_get_level());
}

void test_set_get_level_updates_quality_and_fps(void) {
    app_state_set_level(L3);
    TEST_ASSERT_EQUAL_INT(L3, app_state_get_level());
    TEST_ASSERT_EQUAL_UINT8(32, app_state_get_jpeg_quality());
    TEST_ASSERT_EQUAL_UINT8(12, app_state_get_fps_target());
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_default_link_is_init);
    RUN_TEST(test_set_get_link);
    RUN_TEST(test_default_level_is_L1);
    RUN_TEST(test_set_get_level_updates_quality_and_fps);
    return UNITY_END();
}
