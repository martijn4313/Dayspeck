#include <unity.h>
#include "wifi_policy.h"

void setUp() {}
void tearDown() {}

void test_automatic_retry_requires_credentials_and_no_client() {
    TEST_ASSERT_FALSE(wifiStartAutomatic(false, false, 30000, 0, 30000));
    TEST_ASSERT_FALSE(wifiStartAutomatic(true, true, 30000, 0, 30000));
    TEST_ASSERT_FALSE(wifiStartAutomatic(true, false, 29999, 0, 30000));
    TEST_ASSERT_TRUE(wifiStartAutomatic(true, false, 30000, 0, 30000));
}

void test_user_attempt_is_not_cancelled_by_setup_client() {
    TEST_ASSERT_TRUE(wifiStopAttempt(WifiAttempt::Automatic, true, 100, 0, 15000));
    TEST_ASSERT_FALSE(wifiStopAttempt(WifiAttempt::User, true, 29999, 0, 30000));
    TEST_ASSERT_TRUE(wifiStopAttempt(WifiAttempt::User, true, 30000, 0, 30000));
    TEST_ASSERT_FALSE(wifiStopAttempt(WifiAttempt::Idle, true, 30000, 0, 30000));
}

void test_retry_timers_cross_millis_rollover() {
    TEST_ASSERT_FALSE(wifiElapsed(9, UINT32_MAX - 10, 21));
    TEST_ASSERT_TRUE(wifiElapsed(10, UINT32_MAX - 10, 21));
    TEST_ASSERT_TRUE(wifiStopAttempt(WifiAttempt::User, false, 10, UINT32_MAX - 10, 21));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_automatic_retry_requires_credentials_and_no_client);
    RUN_TEST(test_user_attempt_is_not_cancelled_by_setup_client);
    RUN_TEST(test_retry_timers_cross_millis_rollover);
    return UNITY_END();
}
