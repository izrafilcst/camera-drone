#include "unity.h"
#include "metrics.h"
#include <string.h>

void setUp(void) { metrics_init(); }
void tearDown(void) {}

void test_initial_counters_are_zero(void) {
    for (int i = 0; i < METRIC__COUNT; i++) {
        TEST_ASSERT_EQUAL_UINT32(0, metrics_get((metric_id_t)i));
    }
}

void test_inc_increments_one(void) {
    metrics_inc(METRIC_FRAMES_TX_OK);
    metrics_inc(METRIC_FRAMES_TX_OK);
    TEST_ASSERT_EQUAL_UINT32(2, metrics_get(METRIC_FRAMES_TX_OK));
}

void test_add_delta(void) {
    metrics_add(METRIC_FRAGMENTS_SENT, 42);
    metrics_add(METRIC_FRAGMENTS_SENT, 8);
    TEST_ASSERT_EQUAL_UINT32(50, metrics_get(METRIC_FRAGMENTS_SENT));
}

void test_counters_are_independent(void) {
    metrics_inc(METRIC_CAPTURES_TOTAL);
    metrics_inc(METRIC_CAPTURES_DROPPED);
    metrics_inc(METRIC_CAPTURES_DROPPED);
    TEST_ASSERT_EQUAL_UINT32(1, metrics_get(METRIC_CAPTURES_TOTAL));
    TEST_ASSERT_EQUAL_UINT32(2, metrics_get(METRIC_CAPTURES_DROPPED));
}

void test_reset_clears_all(void) {
    metrics_inc(METRIC_FRAMES_TX_OK);
    metrics_reset();
    TEST_ASSERT_EQUAL_UINT32(0, metrics_get(METRIC_FRAMES_TX_OK));
}

void test_render_includes_all_fields(void) {
    metrics_add(METRIC_FRAMES_TX_OK, 240);
    metrics_add(METRIC_CAPTURES_TOTAL, 240);
    metrics_add(METRIC_CAPTURES_DROPPED, 0);
    metrics_add(METRIC_FRAMES_TX_FAIL, 0);
    metrics_add(METRIC_FRAGMENTS_SENT, 10080);
    metrics_add(METRIC_FRAGMENTS_ACKED, 10080);   // enlace perfeito
    metrics_add(METRIC_FRAGMENTS_LOST, 0);

    char buf[256];
    int n = metrics_render(buf, sizeof(buf), 10.0f);

    TEST_ASSERT_TRUE(n > 0);
    TEST_ASSERT_NOT_NULL(strstr(buf, "fps_enq=24.0"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "fps_air=24.0"));   // 100% de ACK
    TEST_ASSERT_NOT_NULL(strstr(buf, "captures=240"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "tx_ok=240"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "frags=10080"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "acked=10080"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "loss=0.0%"));
}

// O ponto central da instrumentação nova: quando o TX produz 24 fps mas o rádio
// só confirma metade dos fragmentos, fps_enq continua 24 e fps_air cai para 12.
// Antes desta separação existia só um número, e ele mostrava 24.
void test_render_separates_enqueue_from_delivery(void) {
    metrics_add(METRIC_FRAMES_TX_OK, 240);
    metrics_add(METRIC_FRAGMENTS_SENT, 10080);
    metrics_add(METRIC_FRAGMENTS_ACKED, 5040);
    metrics_add(METRIC_FRAGMENTS_LOST, 5040);

    char buf[256];
    int n = metrics_render(buf, sizeof(buf), 10.0f);

    TEST_ASSERT_TRUE(n > 0);
    TEST_ASSERT_NOT_NULL(strstr(buf, "fps_enq=24.0"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "fps_air=12.0"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "loss=50.0%"));
}

// Sem nenhum callback de volta ainda, fps_air não pode inventar um número:
// o denominador (acked + lost) é zero e a entrega é desconhecida, não 100%.
void test_render_no_callbacks_yet_reports_zero_air(void) {
    metrics_add(METRIC_FRAMES_TX_OK, 240);
    metrics_add(METRIC_FRAGMENTS_SENT, 10080);

    char buf[256];
    metrics_render(buf, sizeof(buf), 10.0f);

    TEST_ASSERT_NOT_NULL(strstr(buf, "fps_enq=24.0"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "fps_air=0.0"));
}

void test_render_handles_zero_elapsed(void) {
    char buf[256];
    int n = metrics_render(buf, sizeof(buf), 0.0f);
    TEST_ASSERT_TRUE(n > 0);
    TEST_ASSERT_NOT_NULL(strstr(buf, "fps_enq=0.0"));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_initial_counters_are_zero);
    RUN_TEST(test_inc_increments_one);
    RUN_TEST(test_add_delta);
    RUN_TEST(test_counters_are_independent);
    RUN_TEST(test_reset_clears_all);
    RUN_TEST(test_render_includes_all_fields);
    RUN_TEST(test_render_separates_enqueue_from_delivery);
    RUN_TEST(test_render_no_callbacks_yet_reports_zero_air);
    RUN_TEST(test_render_handles_zero_elapsed);
    return UNITY_END();
}
