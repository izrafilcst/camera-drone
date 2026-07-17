#include "unity.h"
#include "control_bus.h"

void setUp(void) { control_bus_init(); }
void tearDown(void) {}

static control_command_t mk(control_source_id_t src, int16_t thr, int16_t str) {
    control_command_t c = { .src = src, .src_instance = 0,
                            .axis = { thr, str, 0, 0 }, .buttons = 0 };
    return c;
}

void test_no_publish_reads_stale(void) {
    control_command_t out;
    TEST_ASSERT_FALSE(control_bus_read_active(&out, 1000, 300));
    TEST_ASSERT_EQUAL_INT(CTRL_SRC_NONE, control_bus_active_source());
}

void test_last_value_wins(void) {
    control_command_t a = mk(CTRL_SRC_BENCH, 100, 0);
    control_command_t b = mk(CTRL_SRC_BENCH, 200, -50);
    control_bus_publish(&a, 1000);
    control_bus_publish(&b, 1010);
    control_command_t out;
    TEST_ASSERT_TRUE(control_bus_read_active(&out, 1010, 300));
    TEST_ASSERT_EQUAL_INT16(200, out.axis[0]);
    TEST_ASSERT_EQUAL_INT16(-50, out.axis[1]);
}

void test_active_source_reported(void) {
    control_command_t a = mk(CTRL_SRC_BENCH, 10, 0);
    control_bus_publish(&a, 500);
    TEST_ASSERT_EQUAL_INT(CTRL_SRC_BENCH, control_bus_active_source());
    control_command_t out;
    TEST_ASSERT_TRUE(control_bus_read_active(&out, 500, 300));
    TEST_ASSERT_EQUAL_INT(CTRL_SRC_BENCH, out.src);
}

void test_fresh_at_timeout_boundary(void) {
    control_command_t a = mk(CTRL_SRC_BENCH, 10, 0);
    control_bus_publish(&a, 1000);
    control_command_t out;
    // exatamente no limite (now-last == timeout) ainda é fresco
    TEST_ASSERT_TRUE(control_bus_read_active(&out, 1300, 300));
}

void test_stale_past_timeout(void) {
    control_command_t a = mk(CTRL_SRC_BENCH, 10, 0);
    control_bus_publish(&a, 1000);
    control_command_t out;
    // 1 ms além do limite → stale
    TEST_ASSERT_FALSE(control_bus_read_active(&out, 1301, 300));
    // fonte ainda reportada p/ observabilidade
    TEST_ASSERT_EQUAL_INT(CTRL_SRC_BENCH, control_bus_active_source());
}

void test_publish_null_is_ignored(void) {
    control_bus_publish(NULL, 1000);   // guard: não deve travar nem publicar
    control_command_t out;
    TEST_ASSERT_FALSE(control_bus_read_active(&out, 1000, 300));
    TEST_ASSERT_EQUAL_INT(CTRL_SRC_NONE, control_bus_active_source());
}

void test_publish_out_of_range_src_is_ignored(void) {
    // src fora de (NONE, __COUNT) é rejeitado — não vira fonte ativa nem valor legível.
    control_command_t none_src = mk(CTRL_SRC_NONE, 100, 0);                       // == NONE
    control_command_t over_src = mk((control_source_id_t)CTRL_SRC__COUNT, 100, 0); // >= __COUNT
    control_bus_publish(&none_src, 1000);
    control_bus_publish(&over_src, 1000);
    control_command_t out;
    TEST_ASSERT_FALSE(control_bus_read_active(&out, 1000, 300));
    TEST_ASSERT_EQUAL_INT(CTRL_SRC_NONE, control_bus_active_source());
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_no_publish_reads_stale);
    RUN_TEST(test_last_value_wins);
    RUN_TEST(test_active_source_reported);
    RUN_TEST(test_fresh_at_timeout_boundary);
    RUN_TEST(test_stale_past_timeout);
    RUN_TEST(test_publish_null_is_ignored);
    RUN_TEST(test_publish_out_of_range_src_is_ignored);
    return UNITY_END();
}
