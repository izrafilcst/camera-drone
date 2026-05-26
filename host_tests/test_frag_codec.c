#include "unity.h"
#include "frag_codec.h"
#include <string.h>

void setUp(void) {}
void tearDown(void) {}

void test_count_empty(void) {
    TEST_ASSERT_EQUAL_UINT8(0, frag_codec_count(0));
}

void test_count_fits_in_first_frag(void) {
    TEST_ASSERT_EQUAL_UINT8(1, frag_codec_count(100));
    TEST_ASSERT_EQUAL_UINT8(1, frag_codec_count(FRAG_DATA_MAX_0));   // exatamente 236
}

void test_count_overflows_to_second_frag(void) {
    TEST_ASSERT_EQUAL_UINT8(2, frag_codec_count(FRAG_DATA_MAX_0 + 1));
    TEST_ASSERT_EQUAL_UINT8(2, frag_codec_count(FRAG_DATA_MAX_0 + FRAG_DATA_MAX_N));   // 236+240=476
}

void test_count_typical_l1_frame(void) {
    // 10 KB típico → 1 + ceil((10240-236)/240) = 1 + 42 = 43 fragments
    TEST_ASSERT_EQUAL_UINT8(43, frag_codec_count(10240));
}

void test_count_max_payload(void) {
    // 64 fragments suporta 236 + 63*240 = 15356 bytes
    TEST_ASSERT_EQUAL_UINT8(64, frag_codec_count(15356));
    TEST_ASSERT_TRUE(frag_codec_count(15357) > 64);   // pede rejeição
}

void test_build_frag0_layout(void) {
    uint8_t jpeg[500];
    for (int i = 0; i < 500; i++) jpeg[i] = (uint8_t)i;

    uint8_t out[ESPNOW_PAYLOAD_MAX];
    size_t n = frag_codec_build(out, sizeof(out),
        /*frame_id*/ 0x1234,
        /*frag_idx*/ 0,
        /*frag_total*/ 3,
        /*jpeg_size*/ 500,
        /*tx_emission_ms*/ 0xDEADBEEF,
        jpeg,
        /*seq*/ 7
    );

    // 2 (esnow) + 8 (frag hdr) + 4 (ts) + 236 (data) = 250
    TEST_ASSERT_EQUAL_size_t(250, n);
    TEST_ASSERT_EQUAL_HEX8(MSG_VIDEO_FRAG, out[0]);   // type
    TEST_ASSERT_EQUAL_UINT8(7, out[1]);                // seq

    // frame_id LE
    TEST_ASSERT_EQUAL_UINT8(0x34, out[2]);
    TEST_ASSERT_EQUAL_UINT8(0x12, out[3]);
    TEST_ASSERT_EQUAL_UINT8(0, out[4]);                // frag_idx
    TEST_ASSERT_EQUAL_UINT8(3, out[5]);                // frag_total

    // jpeg_size LE
    TEST_ASSERT_EQUAL_UINT8(500 & 0xFF, out[6]);
    TEST_ASSERT_EQUAL_UINT8((500 >> 8) & 0xFF, out[7]);

    // payload_len LE
    TEST_ASSERT_EQUAL_UINT8(236, out[8]);
    TEST_ASSERT_EQUAL_UINT8(0, out[9]);

    // tx_emission_ms LE em out[10..13]
    TEST_ASSERT_EQUAL_UINT8(0xEF, out[10]);
    TEST_ASSERT_EQUAL_UINT8(0xBE, out[11]);
    TEST_ASSERT_EQUAL_UINT8(0xAD, out[12]);
    TEST_ASSERT_EQUAL_UINT8(0xDE, out[13]);

    // data começa em out[14] com jpeg[0..235]
    for (int i = 0; i < 236; i++) {
        TEST_ASSERT_EQUAL_UINT8(jpeg[i], out[14 + i]);
    }
}

void test_build_frag_n_layout(void) {
    uint8_t jpeg[500];
    for (int i = 0; i < 500; i++) jpeg[i] = (uint8_t)i;

    uint8_t out[ESPNOW_PAYLOAD_MAX];
    size_t n = frag_codec_build(out, sizeof(out),
        /*frame_id*/ 0x1234,
        /*frag_idx*/ 1,
        /*frag_total*/ 3,
        /*jpeg_size*/ 500,
        /*tx_emission_ms*/ 0,
        jpeg,
        /*seq*/ 7
    );

    // 2 (esnow) + 8 (frag hdr) + 240 (data) = 250
    TEST_ASSERT_EQUAL_size_t(250, n);
    TEST_ASSERT_EQUAL_UINT8(1, out[4]);                // frag_idx
    TEST_ASSERT_EQUAL_UINT8(240, out[8]);              // payload_len (LE)
    TEST_ASSERT_EQUAL_UINT8(0, out[9]);

    // data começa em out[10] com jpeg[236..475]
    for (int i = 0; i < 240; i++) {
        TEST_ASSERT_EQUAL_UINT8(jpeg[236 + i], out[10 + i]);
    }
}

void test_build_last_partial_frag(void) {
    uint8_t jpeg[500];
    for (int i = 0; i < 500; i++) jpeg[i] = (uint8_t)i;

    // 500 - 236 - 240 = 24 bytes restantes no último frag
    uint8_t out[ESPNOW_PAYLOAD_MAX];
    size_t n = frag_codec_build(out, sizeof(out),
        0x1234, /*frag_idx*/ 2, /*frag_total*/ 3, 500, 0, jpeg, 7
    );

    TEST_ASSERT_EQUAL_size_t(2 + 8 + 24, n);           // = 34
    TEST_ASSERT_EQUAL_UINT8(2, out[4]);                // frag_idx
    TEST_ASSERT_EQUAL_UINT8(24, out[8]);               // payload_len
    TEST_ASSERT_EQUAL_UINT8(jpeg[476], out[10]);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_count_empty);
    RUN_TEST(test_count_fits_in_first_frag);
    RUN_TEST(test_count_overflows_to_second_frag);
    RUN_TEST(test_count_typical_l1_frame);
    RUN_TEST(test_count_max_payload);
    RUN_TEST(test_build_frag0_layout);
    RUN_TEST(test_build_frag_n_layout);
    RUN_TEST(test_build_last_partial_frag);
    return UNITY_END();
}
