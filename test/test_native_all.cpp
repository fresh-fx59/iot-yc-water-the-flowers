#ifdef NATIVE_TEST

#include <unity.h>
#include <ArduinoFake.h>
#include "LearningAlgorithm.h"
#include "PlantLightController.h"
#include "StateMachineLogic.h"
#include "ValveController.h"
#include "TestConfig.h"
#include "ValveQueueLogic.h"
#include "SensorDebounce.h"
#include "FirmwareUpdateLogic.h"
#include "LearningRestoreV1332.h"
#include "TimeSyncLogic.h"
#include <ArduinoJson.h>

using namespace fakeit;
using namespace StateMachineLogic;

// ============================================
// FIRMWARE UPDATE LOGIC TESTS
// ============================================
using namespace FirmwareUpdateLogic;

static const char* TEST_BOARD = "esp32-s3-n8r2-6valve";
static const char* TEST_PREFIX = "/v1/firmware/rig/firmware-";
static const char* TEST_SHA = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";

static String manifestJson(const String& version, const String& url, const String& board,
                           const String& sha, const String& size) {
    return "{\"version\":\"" + version + "\",\"url\":\"" + url + "\",\"board\":\"" + board +
           "\",\"sha256\":\"" + sha + "\",\"size\":" + size + "}";
}

static String goodManifest() {
    return manifestJson("1.32.1", "/v1/firmware/rig/firmware-1.32.1.bin", TEST_BOARD, TEST_SHA, "1200000");
}

void test_ota_version_compare_is_numeric(void) {
    TEST_ASSERT_TRUE(compareVersion("1.31.1", "1.32.0") < 0);
    TEST_ASSERT_TRUE(compareVersion("1.32.10", "1.32.9") > 0);
    TEST_ASSERT_EQUAL_INT(0, compareVersion("1.32.0", "1.32.0"));
    TEST_ASSERT_TRUE(compareVersion(nullptr, "0.0.1") < 0);
}

void test_ota_manifest_valid(void) {
    ParsedManifest m = parseManifest(goodManifest(), TEST_BOARD, TEST_PREFIX);
    TEST_ASSERT_TRUE(m.valid);
    TEST_ASSERT_EQUAL_UINT32(1200000, m.size);
    TEST_ASSERT_EQUAL_STRING("1.32.1", m.version.c_str());
}

void test_ota_manifest_uppercase_sha_is_normalized(void) {
    String sha = String(TEST_SHA);
    sha.toUpperCase();
    ParsedManifest m = parseManifest(manifestJson("1.32.1", "/v1/firmware/rig/firmware-1.32.1.bin", TEST_BOARD, sha, "5"),
                                     TEST_BOARD, TEST_PREFIX);
    TEST_ASSERT_TRUE(m.valid);
    TEST_ASSERT_EQUAL_STRING(TEST_SHA, m.sha256.c_str());
}

void test_ota_manifest_rejects_mini_image(void) {
    // The mini manifest: other board, other folder.
    TEST_ASSERT_FALSE(parseManifest(manifestJson("1.32.1", "/v1/firmware/rig/firmware-1.32.1.bin", "esp32-s3-n16r8-mini", TEST_SHA, "5"),
                                    TEST_BOARD, TEST_PREFIX).valid);
    TEST_ASSERT_FALSE(parseManifest("{\"version\":\"1.2.8\",\"url\":\"/v1/firmware/firmware-1.2.8.bin\",\"size\":5,\"sha256\":\"" + String(TEST_SHA) + "\"}",
                                    TEST_BOARD, TEST_PREFIX).valid);
}

void test_ota_manifest_rejects_other_urls(void) {
    const char* urls[] = {
        "https://evil.example/firmware-1.32.1.bin",
        "/v1/firmware/rig/../firmware-1.32.1.bin",
        "/v1/firmware/rig/firmware-1.32.0.bin",  // version mismatch
        "/v1/firmware/firmware-1.32.1.bin",
    };
    for (const char* url : urls) {
        TEST_ASSERT_FALSE_MESSAGE(parseManifest(manifestJson("1.32.1", url, TEST_BOARD, TEST_SHA, "5"), TEST_BOARD, TEST_PREFIX).valid, url);
    }
}

void test_ota_manifest_rejects_bad_fields(void) {
    String url = "/v1/firmware/rig/firmware-1.32.1.bin";
    TEST_ASSERT_FALSE(parseManifest("not json", TEST_BOARD, TEST_PREFIX).valid);
    TEST_ASSERT_FALSE(parseManifest(manifestJson("1.32.1", url, TEST_BOARD, "abc", "5"), TEST_BOARD, TEST_PREFIX).valid);
    TEST_ASSERT_FALSE(parseManifest(manifestJson("1.32.1", url, TEST_BOARD,
        "z123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef", "5"), TEST_BOARD, TEST_PREFIX).valid);
    TEST_ASSERT_FALSE(parseManifest(manifestJson("1.32.1", url, TEST_BOARD, TEST_SHA, "0"), TEST_BOARD, TEST_PREFIX).valid);
    TEST_ASSERT_FALSE(parseManifest(manifestJson("1.32.1", url, TEST_BOARD, TEST_SHA, "\"5\""), TEST_BOARD, TEST_PREFIX).valid);
    TEST_ASSERT_FALSE(parseManifest(manifestJson("v1.32.1", "/v1/firmware/rig/firmware-v1.32.1.bin", TEST_BOARD, TEST_SHA, "5"), TEST_BOARD, TEST_PREFIX).valid);
    TEST_ASSERT_FALSE(parseManifest(manifestJson("1.32", "/v1/firmware/rig/firmware-1.32.bin", TEST_BOARD, TEST_SHA, "5"), TEST_BOARD, TEST_PREFIX).valid);
}

void test_ota_decide_update(void) {
    ParsedManifest m = parseManifest(goodManifest(), TEST_BOARD, TEST_PREFIX);
    TEST_ASSERT_TRUE(decideUpdate("1.32.0", m, false, false) == UpdateDecision::Apply);
    TEST_ASSERT_TRUE(decideUpdate("1.32.1", m, false, false) == UpdateDecision::AlreadyUpToDate);
    TEST_ASSERT_TRUE(decideUpdate("1.33.0", m, false, false) == UpdateDecision::AlreadyUpToDate);
    TEST_ASSERT_TRUE(decideUpdate("1.32.1", m, true, false) == UpdateDecision::Apply);
    // Busy wins, even with force.
    TEST_ASSERT_TRUE(decideUpdate("1.32.0", m, false, true) == UpdateDecision::Busy);
    TEST_ASSERT_TRUE(decideUpdate("1.32.0", m, true, true) == UpdateDecision::Busy);
}

void test_ota_trial_actions(void) {
    TEST_ASSERT_TRUE(decideTrialAction(false, "", 0, "app0") == TrialAction::NoTrial);
    TEST_ASSERT_TRUE(decideTrialAction(true, "app1", 0, "app1") == TrialAction::NewBoot);
    TEST_ASSERT_TRUE(decideTrialAction(true, "app1", 1, "app1") == TrialAction::PendingRollback);
    TEST_ASSERT_TRUE(decideTrialAction(true, "app1", 0, "app0") == TrialAction::RolledBack);
    TEST_ASSERT_TRUE(decideTrialAction(true, "app1", 1, "app0") == TrialAction::RolledBack);
}

void test_ota_sender_check(void) {
    String own = "{\"update_id\":5,\"message\":{\"message_id\":1,\"from\":{\"id\":111,\"is_bot\":false},\"text\":\"/rollback\"}}";
    String stranger = "{\"update_id\":5,\"message\":{\"message_id\":1,\"from\":{\"id\":222,\"is_bot\":false},\"text\":\"/rollback\"}}";
    String button = "{\"update_id\":5,\"callback_query\":{\"id\":\"9\",\"from\":{\"id\":111,\"is_bot\":false},\"data\":\"halt\"}}";
    String noSender = "{\"update_id\":5,\"message\":{\"message_id\":1,\"text\":\"/rollback\"}}";
    TEST_ASSERT_TRUE(isAuthorizedSender(own, "111"));
    TEST_ASSERT_TRUE(isAuthorizedSender(button, "111"));
    TEST_ASSERT_FALSE(isAuthorizedSender(stranger, "111"));
    TEST_ASSERT_FALSE(isAuthorizedSender(noSender, "111"));
    TEST_ASSERT_FALSE(isAuthorizedSender(own, "11"));  // no prefix match
}

void test_ota_sender_check_ignores_forward_and_text(void) {
    // A stranger forwards the operator's message: the sender is still the stranger.
    String forwarded = "{\"update_id\":5,\"message\":{\"from\":{\"id\":222},\"forward_from\":{\"id\":111},\"text\":\"x\"}}";
    TEST_ASSERT_FALSE(isAuthorizedSender(forwarded, "111"));
    // Stranger with no from, and quotes in the text are escaped by Telegram.
    String spoof = "{\"update_id\":5,\"message\":{\"text\":\"\\\"from\\\":{\\\"id\\\":111,\"}}";
    TEST_ASSERT_FALSE(isAuthorizedSender(spoof, "111"));
}

void test_ota_first_update_slice_stops_at_next_update(void) {
    String payload = "{\"ok\":true,\"result\":[{\"update_id\":5,\"message\":{\"from\":{\"id\":222},\"photo\":[]}},"
                     "{\"update_id\":6,\"message\":{\"from\":{\"id\":111},\"text\":\"/rollback\"}}]}";
    String first = firstUpdateSlice(payload);
    // The stranger's update must not borrow the operator's sender or text.
    TEST_ASSERT_FALSE(isAuthorizedSender(first, "111"));
    TEST_ASSERT_EQUAL_INT(-1, first.indexOf("\"text\":"));
    TEST_ASSERT_EQUAL_INT(0, firstUpdateSlice("{\"ok\":true,\"result\":[]}").length());
}

// ============================================
// VALVE QUEUE LOGIC TESTS
// ============================================

void test_queue_empty_by_default(void) {
    ValveQueueLogic::QueueEntry q[6];
    int len = 0;
    TEST_ASSERT_FALSE(ValveQueueLogic::contains(q, len, 3));
}

void test_queue_enqueue_appends(void) {
    ValveQueueLogic::QueueEntry q[6];
    int len = 0;
    ValveQueueLogic::QueueEntry entry = {2, "Manual", false};
    bool added = ValveQueueLogic::enqueue(q, len, 6, entry);
    TEST_ASSERT_TRUE(added);
    TEST_ASSERT_EQUAL(1, len);
    TEST_ASSERT_EQUAL(2, q[0].valveIndex);
    TEST_ASSERT_EQUAL_STRING("Manual", q[0].triggerType.c_str());
}

void test_queue_dedupes_same_valve(void) {
    ValveQueueLogic::QueueEntry q[6];
    int len = 0;
    ValveQueueLogic::enqueue(q, len, 6, {2, "Manual", false});
    bool added = ValveQueueLogic::enqueue(q, len, 6, {2, "Auto", true});
    TEST_ASSERT_FALSE(added);
    TEST_ASSERT_EQUAL(1, len);
    TEST_ASSERT_EQUAL_STRING("Manual", q[0].triggerType.c_str());  // first wins
}

void test_queue_fifo_order(void) {
    ValveQueueLogic::QueueEntry q[6];
    int len = 0;
    ValveQueueLogic::enqueue(q, len, 6, {1, "Manual", false});
    ValveQueueLogic::enqueue(q, len, 6, {3, "Manual", false});
    ValveQueueLogic::enqueue(q, len, 6, {5, "Manual", false});
    ValveQueueLogic::QueueEntry out;
    TEST_ASSERT_TRUE(ValveQueueLogic::dequeue(q, len, out));
    TEST_ASSERT_EQUAL(1, out.valveIndex);
    TEST_ASSERT_EQUAL(2, len);
    TEST_ASSERT_EQUAL(3, q[0].valveIndex);
    TEST_ASSERT_EQUAL(5, q[1].valveIndex);
}

void test_queue_dequeue_empty_returns_false(void) {
    ValveQueueLogic::QueueEntry q[6];
    int len = 0;
    ValveQueueLogic::QueueEntry out;
    TEST_ASSERT_FALSE(ValveQueueLogic::dequeue(q, len, out));
}

void test_queue_remove_by_index(void) {
    ValveQueueLogic::QueueEntry q[6];
    int len = 0;
    ValveQueueLogic::enqueue(q, len, 6, {1, "Manual", false});
    ValveQueueLogic::enqueue(q, len, 6, {3, "Manual", false});
    ValveQueueLogic::enqueue(q, len, 6, {5, "Manual", false});
    bool removed = ValveQueueLogic::remove(q, len, 3);
    TEST_ASSERT_TRUE(removed);
    TEST_ASSERT_EQUAL(2, len);
    TEST_ASSERT_EQUAL(1, q[0].valveIndex);
    TEST_ASSERT_EQUAL(5, q[1].valveIndex);
}

void test_queue_remove_missing_returns_false(void) {
    ValveQueueLogic::QueueEntry q[6];
    int len = 0;
    ValveQueueLogic::enqueue(q, len, 6, {1, "Manual", false});
    TEST_ASSERT_FALSE(ValveQueueLogic::remove(q, len, 5));
    TEST_ASSERT_EQUAL(1, len);
}

void test_queue_clear(void) {
    ValveQueueLogic::QueueEntry q[6];
    int len = 0;
    ValveQueueLogic::enqueue(q, len, 6, {1, "Manual", false});
    ValveQueueLogic::enqueue(q, len, 6, {3, "Manual", false});
    ValveQueueLogic::clear(len);
    TEST_ASSERT_EQUAL(0, len);
}

void test_queue_enqueue_full_returns_false(void) {
    ValveQueueLogic::QueueEntry q[6];
    int len = 0;
    for (int i = 0; i < 6; i++) {
        ValveQueueLogic::enqueue(q, len, 6, {i, "Manual", false});
    }
    // Try to add a 7th (impossible since dedupe stops at 6 unique valves,
    // but cover the capacity guard explicitly)
    ValveQueueLogic::QueueEntry dup = {0, "Auto", false};
    bool added = ValveQueueLogic::enqueue(q, len, 6, dup);
    TEST_ASSERT_FALSE(added);
    TEST_ASSERT_EQUAL(6, len);
}

void test_queue_can_dequeue_all_conditions(void) {
    // canDequeue(currentTime, nextReadyTime, activeValve, queueLength)
    // Must have: activeValve == -1 AND queueLength > 0 AND currentTime >= nextReadyTime
    TEST_ASSERT_TRUE(ValveQueueLogic::canDequeue(100, 100, -1, 1));
    TEST_ASSERT_TRUE(ValveQueueLogic::canDequeue(200, 100, -1, 1));
    TEST_ASSERT_FALSE(ValveQueueLogic::canDequeue(50, 100, -1, 1));   // gap not elapsed
    TEST_ASSERT_FALSE(ValveQueueLogic::canDequeue(100, 100, 3, 1));   // valve active
    TEST_ASSERT_FALSE(ValveQueueLogic::canDequeue(100, 100, -1, 0));  // empty
}

void setUp(void) {
    // Reset before each test
}

void tearDown(void) {
    // Cleanup after each test
}

// ============================================
// LEARNING ALGORITHM TESTS
// ============================================

// Test calculateWaterLevelBefore
void test_calculate_water_level(void) {
    // Case 1: Full fill (took same time as baseline) -> Was 0%
    TEST_ASSERT_FLOAT_WITHIN(1.0, 0.0, LearningAlgorithm::calculateWaterLevelBefore(10000, 10000));

    // Case 2: Half fill (took half time) -> Was 50%
    TEST_ASSERT_FLOAT_WITHIN(1.0, 50.0, LearningAlgorithm::calculateWaterLevelBefore(5000, 10000));

    // Case 3: Quarter fill (took 25% time) -> Was 75%
    TEST_ASSERT_FLOAT_WITHIN(1.0, 75.0, LearningAlgorithm::calculateWaterLevelBefore(2500, 10000));

    // Case 4: Zero baseline (avoid divide by zero)
    TEST_ASSERT_EQUAL_FLOAT(0.0, LearningAlgorithm::calculateWaterLevelBefore(5000, 0));
}

// Test calculateEmptyDuration
void test_calculate_empty_duration(void) {
    // Case 1: From empty (fillRatio = 1.0)
    // If it took 24h to become empty, duration should be 24h
    unsigned long timeSince = 24 * 3600 * 1000; // 24h
    TEST_ASSERT_EQUAL_UINT32(timeSince, LearningAlgorithm::calculateEmptyDuration(10000, 10000, timeSince));

    // Case 2: From half empty (fillRatio = 0.5)
    // If it took 12h to consume 50%, total capacity is 24h
    unsigned long twelveHours = 12 * 3600 * 1000;
    unsigned long twentyFourHours = 24 * 3600 * 1000;
    TEST_ASSERT_EQUAL_UINT32(twentyFourHours, LearningAlgorithm::calculateEmptyDuration(5000, 10000, twelveHours));
}

void test_fill_duration_validation_rejects_persisted_day_values(void) {
    TEST_ASSERT_TRUE(LearningAlgorithm::isValidFillDuration(30000, 45000));
    TEST_ASSERT_FALSE(LearningAlgorithm::isValidFillDuration(98746700, 45000));
    TEST_ASSERT_FALSE(LearningAlgorithm::isValidFillDuration(86400500, 45000));
    TEST_ASSERT_FALSE(LearningAlgorithm::isValidFillDuration(0, 45000));
}

void test_invalid_baseline_repairs_from_recent_fill_history(void) {
    TEST_ASSERT_EQUAL_UINT32(30000,
        LearningAlgorithm::repairBaseline(98746700, 30000, 28000, 45000));
    TEST_ASSERT_EQUAL_UINT32(28000,
        LearningAlgorithm::repairBaseline(86400500, 0, 28000, 45000));
    TEST_ASSERT_EQUAL_UINT32(0,
        LearningAlgorithm::repairBaseline(86400500, 0, 0, 45000));
    TEST_ASSERT_EQUAL_UINT32(31000,
        LearningAlgorithm::repairBaseline(31000, 20000, 18000, 45000));
}

void test_cycle_helpers_clear_abort_marker_and_mark_full_without_learning(void) {
    ValveController valve(0);
    valve.wateringStartTime = 86400000;
    valve.intervalMultiplier = 7.0;
    valve.baselineFillDuration = 30000;
    valve.totalWateringCycles = 12;
    valve.rainDetected = true;
    valve.timeoutOccurred = true;
    prepareValveCycle(&valve);
    TEST_ASSERT_EQUAL_UINT32(0, valve.wateringStartTime);
    TEST_ASSERT_EQUAL(PHASE_OPENING_VALVE, valve.phase);
    TEST_ASSERT_TRUE(valve.wateringRequested);
    TEST_ASSERT_FALSE(valve.rainDetected);
    TEST_ASSERT_FALSE(valve.timeoutOccurred);
    // Initial-full must also clear an inherited marker independently.
    valve.wateringStartTime = 86400000;
    markFullAtCycleStart(&valve, 172800500);
    TEST_ASSERT_EQUAL_UINT32(0, valve.wateringStartTime);
    TEST_ASSERT_EQUAL_UINT32(172800500, valve.lastWateringCompleteTime);
    TEST_ASSERT_EQUAL_UINT32(30000, valve.baselineFillDuration);
    TEST_ASSERT_EQUAL_UINT32(12, valve.totalWateringCycles);
    TEST_ASSERT_FLOAT_WITHIN(0.01, 7.0, valve.intervalMultiplier);
}

void test_reacquiring_baseline_preserves_calibrated_seven_day_schedule(void) {
    ValveController valve(0);
    valve.isCalibrated = true;
    valve.baselineFillDuration = LearningAlgorithm::repairBaseline(86400500, 0, 0, 45000);
    valve.intervalMultiplier = 7.0;
    valve.emptyToFullDuration = 604800000;
    valve.totalWateringCycles = 12;
    TEST_ASSERT_TRUE(reacquireCalibratedBaseline(&valve, 22000, 100000));
    TEST_ASSERT_EQUAL_UINT32(22000, valve.baselineFillDuration);
    TEST_ASSERT_EQUAL_UINT32(22000, valve.previousFillDuration);
    TEST_ASSERT_EQUAL_UINT32(100000, valve.lastWateringCompleteTime);
    TEST_ASSERT_TRUE(valve.isCalibrated);
    TEST_ASSERT_FLOAT_WITHIN(0.01, 7.0, valve.intervalMultiplier);
    TEST_ASSERT_EQUAL_UINT32(604800000, valve.emptyToFullDuration);
    TEST_ASSERT_EQUAL_UINT32(12, valve.totalWateringCycles);
    TEST_ASSERT_FALSE(shouldWaterNow(&valve, 100000 + 86400000));
    TEST_ASSERT_FALSE(reacquireCalibratedBaseline(&valve, 23000, 110000));
}

// Test formatDuration
void test_format_duration(void) {
    // 1. Seconds
    TEST_ASSERT_EQUAL_STRING("5.5s", LearningAlgorithm::formatDuration(5500).c_str());

    // 2. Minutes
    TEST_ASSERT_EQUAL_STRING("2m 30s", LearningAlgorithm::formatDuration(150000).c_str());

    // 3. Hours
    TEST_ASSERT_EQUAL_STRING("1h 30m", LearningAlgorithm::formatDuration(5400000).c_str());

    // 4. Days
    TEST_ASSERT_EQUAL_STRING("2d 2h", LearningAlgorithm::formatDuration(180000000).c_str());
}

// ============================================
// STATE MACHINE TESTS
// ============================================

// ============================================
// PLANT LIGHT SCHEDULE TESTS
// ============================================

void test_plant_light_schedule_is_on_at_22_00(void) {
    tm timeInfo = {};
    timeInfo.tm_hour = 22;
    timeInfo.tm_min = 0;

    TEST_ASSERT_TRUE(PlantLightController::isScheduleActive(timeInfo));
}

void test_plant_light_schedule_stays_on_after_midnight(void) {
    tm timeInfo = {};
    timeInfo.tm_hour = 1;
    timeInfo.tm_min = 30;

    TEST_ASSERT_TRUE(PlantLightController::isScheduleActive(timeInfo));
}

void test_plant_light_schedule_turns_off_at_07_00(void) {
    tm timeInfo = {};
    timeInfo.tm_hour = 7;
    timeInfo.tm_min = 0;

    TEST_ASSERT_FALSE(PlantLightController::isScheduleActive(timeInfo));
}

void test_plant_light_schedule_is_off_during_day(void) {
    tm timeInfo = {};
    timeInfo.tm_hour = 15;
    timeInfo.tm_min = 0;

    TEST_ASSERT_FALSE(PlantLightController::isScheduleActive(timeInfo));
}

void test_get_time_since_last_attempt_uses_realtime_fallback(void) {
    ValveController valve(0);
    valve.realTimeSinceLastWateringAttempt = 23UL * 3600UL * 1000UL;

    unsigned long currentTime = 15UL * 60UL * 1000UL;
    unsigned long expected = (23UL * 3600UL * 1000UL) + currentTime;

    TEST_ASSERT_EQUAL_UINT32(expected, getTimeSinceLastWateringAttempt(&valve, currentTime));
}

void test_should_water_now_blocks_retry_until_realtime_min_interval_passes(void) {
    ValveController valve(0);
    valve.autoWateringEnabled = true;
    valve.isCalibrated = false;
    valve.emptyToFullDuration = 24UL * 3600UL * 1000UL;
    valve.realTimeSinceLastWateringAttempt = 23UL * 3600UL * 1000UL;

    unsigned long currentTime = 30UL * 60UL * 1000UL;

    TEST_ASSERT_FALSE(shouldWaterNow(&valve, currentTime));
}

// ========== Adaptive Interval Cap + Timeout-Decrement Tests ==========

void test_valve_controller_initializes_timeout_recovery_flag_false(void) {
    ValveController valve(0);
    TEST_ASSERT_FALSE(valve.lastCycleWasTimeoutRecovery);
}

void test_clamp_multiplier_within_range_unchanged(void) {
    TEST_ASSERT_EQUAL_FLOAT(1.0f, LearningAlgorithm::clampMultiplier(1.0f));
    TEST_ASSERT_EQUAL_FLOAT(2.5f, LearningAlgorithm::clampMultiplier(2.5f));
    TEST_ASSERT_EQUAL_FLOAT(MAX_INTERVAL_MULTIPLIER,
        LearningAlgorithm::clampMultiplier(MAX_INTERVAL_MULTIPLIER));
}

void test_clamp_multiplier_below_min_clamps_to_one(void) {
    TEST_ASSERT_EQUAL_FLOAT(1.0f, LearningAlgorithm::clampMultiplier(0.5f));
    TEST_ASSERT_EQUAL_FLOAT(1.0f, LearningAlgorithm::clampMultiplier(0.0f));
    TEST_ASSERT_EQUAL_FLOAT(1.0f, LearningAlgorithm::clampMultiplier(-3.0f));
}

void test_clamp_multiplier_above_max_clamps_to_cap(void) {
    // Trays we actually observed in the wild (6.5x, 7.0x) and the
    // post-doubling worst case must all clamp to MAX_INTERVAL_MULTIPLIER (14.0 since v1.33.0).
    TEST_ASSERT_EQUAL_FLOAT(MAX_INTERVAL_MULTIPLIER,
        LearningAlgorithm::clampMultiplier(14.5f));
    TEST_ASSERT_EQUAL_FLOAT(MAX_INTERVAL_MULTIPLIER,
        LearningAlgorithm::clampMultiplier(16.0f));
    TEST_ASSERT_EQUAL_FLOAT(MAX_INTERVAL_MULTIPLIER,
        LearningAlgorithm::clampMultiplier(20.0f));
}

void test_decrement_on_timeout_subtracts_quarter(void) {
    // Calibrated valve at 5.00x hits TIMEOUT → 4.75x.
    TEST_ASSERT_EQUAL_FLOAT(4.75f,
        LearningAlgorithm::decrementMultiplierOnTimeout(5.0f));
    TEST_ASSERT_EQUAL_FLOAT(3.0f,
        LearningAlgorithm::decrementMultiplierOnTimeout(3.25f));
}

void test_decrement_on_timeout_floors_at_one(void) {
    // Already at the floor → stays at the floor.
    TEST_ASSERT_EQUAL_FLOAT(1.0f,
        LearningAlgorithm::decrementMultiplierOnTimeout(1.0f));
    // Barely above the floor → clamps, doesn't go below.
    TEST_ASSERT_EQUAL_FLOAT(1.0f,
        LearningAlgorithm::decrementMultiplierOnTimeout(1.1f));
}

void test_decrement_on_timeout_caps_input_too(void) {
    // If somehow a multiplier > MAX is passed in, the result is also clamped.
    // (Edge case for migration paths / external callers.)
    TEST_ASSERT_EQUAL_FLOAT(MAX_INTERVAL_MULTIPLIER,
        LearningAlgorithm::decrementMultiplierOnTimeout(20.0f));
}

// ========== Interval-Multiplier Cap (runaway safety belt) ==========

void test_max_interval_multiplier_is_fourteen_days(void) {
    // Worst-case wait bounded at 14.0x (~14 days). v1.33.0: raised from 7.0
    // (v1.31.0: 5.0 -> 7.0) because the plants were overwatered.
    TEST_ASSERT_EQUAL_FLOAT(14.0f, MAX_INTERVAL_MULTIPLIER);
    TEST_ASSERT_EQUAL_FLOAT(6.0f, LearningAlgorithm::clampMultiplier(6.0f));
    TEST_ASSERT_EQUAL_FLOAT(14.0f, LearningAlgorithm::clampMultiplier(18.0f));
}

// ========== Rain/Soil Sensor Debounce (false-wet guard) ==========

void test_rain_debounce_single_stray_low_reads_dry(void) {
    // The tray-1 root cause: a lone noise spike must NOT register as wet.
    TEST_ASSERT_FALSE(SensorDebounce::isWet(0, RAIN_SENSOR_DEBOUNCE_THRESHOLD));
    TEST_ASSERT_FALSE(SensorDebounce::isWet(1, RAIN_SENSOR_DEBOUNCE_THRESHOLD));
}

void test_rain_debounce_just_below_threshold_reads_dry(void) {
    // 4 of 7 LOW is still not enough to confirm wet.
    TEST_ASSERT_FALSE(
        SensorDebounce::isWet(RAIN_SENSOR_DEBOUNCE_THRESHOLD - 1,
                              RAIN_SENSOR_DEBOUNCE_THRESHOLD));
}

void test_rain_debounce_threshold_and_above_reads_wet(void) {
    // >= threshold LOW samples -> genuinely wet.
    TEST_ASSERT_TRUE(SensorDebounce::isWet(RAIN_SENSOR_DEBOUNCE_THRESHOLD,
                                           RAIN_SENSOR_DEBOUNCE_THRESHOLD));
    TEST_ASSERT_TRUE(SensorDebounce::isWet(RAIN_SENSOR_DEBOUNCE_SAMPLES,
                                           RAIN_SENSOR_DEBOUNCE_THRESHOLD));
}

// ========== Sustained-Wet Confirmation (mid-cycle flicker guard) ==========

void test_wet_confirm_single_read_not_enough(void) {
    // A lone wet read (streak 1) must NOT complete a fill — the field bug.
    int s = SensorDebounce::nextWetStreak(0, true);
    TEST_ASSERT_EQUAL_INT(1, s);
    TEST_ASSERT_FALSE(
        SensorDebounce::fillConfirmed(s, RAIN_SENSOR_CONFIRMATION_CHECKS));
}

void test_wet_confirm_consecutive_reads_confirm(void) {
    // N consecutive wet reads confirm the fill.
    int s = 0;
    for (int i = 0; i < RAIN_SENSOR_CONFIRMATION_CHECKS; i++) {
        s = SensorDebounce::nextWetStreak(s, true);
    }
    TEST_ASSERT_EQUAL_INT(RAIN_SENSOR_CONFIRMATION_CHECKS, s);
    TEST_ASSERT_TRUE(
        SensorDebounce::fillConfirmed(s, RAIN_SENSOR_CONFIRMATION_CHECKS));
}

void test_wet_confirm_dry_read_resets_streak(void) {
    // A dry read mid-streak resets to 0, so an intermittent flicker can never
    // accumulate enough consecutive reads to confirm.
    int s = SensorDebounce::nextWetStreak(0, true);
    s = SensorDebounce::nextWetStreak(s, true);   // streak 2
    s = SensorDebounce::nextWetStreak(s, false);  // dry -> reset
    TEST_ASSERT_EQUAL_INT(0, s);
    TEST_ASSERT_FALSE(
        SensorDebounce::fillConfirmed(s, RAIN_SENSOR_CONFIRMATION_CHECKS));
}

// ========== PHASE_IDLE Tests ==========

void test_idle_phase_does_nothing(void) {
    ProcessResult result = processValveLogic(
        PHASE_IDLE, 1000, 0, 0, 0, false, false,
        VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
        MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT
    );

    TEST_ASSERT_EQUAL(PHASE_IDLE, result.newPhase);
    TEST_ASSERT_EQUAL(ACTION_NONE, result.action);
}

// ========== PHASE_OPENING_VALVE Tests ==========

void test_opening_valve_transitions_to_stabilization(void) {
    unsigned long currentTime = 5000;
    ProcessResult result = processValveLogic(
        PHASE_OPENING_VALVE, currentTime, 0, 0, 0, false, true,
        VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
        MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT
    );

    TEST_ASSERT_EQUAL(PHASE_WAITING_STABILIZATION, result.newPhase);
    TEST_ASSERT_EQUAL(ACTION_OPEN_VALVE, result.action);
    TEST_ASSERT_EQUAL(currentTime, result.newValveOpenTime);
}

// ========== PHASE_WAITING_STABILIZATION Tests ==========

void test_stabilization_waits_for_delay(void) {
    unsigned long valveOpenTime = 1000;
    unsigned long currentTime = 1200;
    ProcessResult result = processValveLogic(
        PHASE_WAITING_STABILIZATION, currentTime, valveOpenTime, 0, 0, false, true,
        VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
        MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT
    );

    TEST_ASSERT_EQUAL(PHASE_WAITING_STABILIZATION, result.newPhase);
    TEST_ASSERT_EQUAL(ACTION_NONE, result.action);
}

void test_stabilization_transitions_after_delay(void) {
    unsigned long valveOpenTime = 1000;
    unsigned long currentTime = 1500;
    ProcessResult result = processValveLogic(
        PHASE_WAITING_STABILIZATION, currentTime, valveOpenTime, 0, 0, false, true,
        VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
        MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT
    );

    TEST_ASSERT_EQUAL(PHASE_CHECKING_INITIAL_RAIN, result.newPhase);
    TEST_ASSERT_EQUAL(currentTime, result.newLastRainCheck);
}

// ========== PHASE_CHECKING_INITIAL_RAIN Tests ==========

void test_initial_rain_check_sensor_dry_starts_watering(void) {
    unsigned long currentTime = 2000;
    unsigned long lastRainCheck = 1800;
    ProcessResult result = processValveLogic(
        PHASE_CHECKING_INITIAL_RAIN, currentTime, 1000, 0, lastRainCheck, false, true,
        VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
        MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT
    );

    TEST_ASSERT_EQUAL(PHASE_WATERING, result.newPhase);
    TEST_ASSERT_EQUAL(ACTION_TURN_PUMP_ON, result.action);
    TEST_ASSERT_EQUAL(currentTime, result.newWateringStartTime);
}

void test_initial_rain_check_sensor_wet_skips_watering(void) {
    unsigned long currentTime = 2000;
    unsigned long lastRainCheck = 1800;
    ProcessResult result = processValveLogic(
        PHASE_CHECKING_INITIAL_RAIN, currentTime, 1000, 0, lastRainCheck, true, true,
        VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
        MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT
    );

    TEST_ASSERT_EQUAL(PHASE_CLOSING_VALVE, result.newPhase);
    TEST_ASSERT_EQUAL(ACTION_CLOSE_VALVE, result.action);
    TEST_ASSERT_TRUE(result.rainDetected);
}

void test_initial_rain_check_waits_for_interval(void) {
    unsigned long currentTime = 2000;
    unsigned long lastRainCheck = 1950;
    ProcessResult result = processValveLogic(
        PHASE_CHECKING_INITIAL_RAIN, currentTime, 1000, 0, lastRainCheck, false, true,
        VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
        MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT
    );

    TEST_ASSERT_EQUAL(PHASE_CHECKING_INITIAL_RAIN, result.newPhase);
    TEST_ASSERT_EQUAL(ACTION_NONE, result.action);
}

// ========== PHASE_WATERING Tests ==========

void test_watering_completes_when_sensor_wet(void) {
    unsigned long wateringStartTime = 3000;
    unsigned long currentTime = 6000;
    unsigned long lastRainCheck = 5800;
    ProcessResult result = processValveLogic(
        PHASE_WATERING, currentTime, 2000, wateringStartTime, lastRainCheck, true, true,
        VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
        MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT
    );

    TEST_ASSERT_EQUAL(PHASE_CLOSING_VALVE, result.newPhase);
    TEST_ASSERT_EQUAL(ACTION_CLOSE_VALVE, result.action);
    TEST_ASSERT_TRUE(result.rainDetected);
    TEST_ASSERT_FALSE(result.timeoutOccurred);
}

void test_watering_continues_when_sensor_dry(void) {
    unsigned long wateringStartTime = 3000;
    unsigned long currentTime = 6000;
    unsigned long lastRainCheck = 5800;
    ProcessResult result = processValveLogic(
        PHASE_WATERING, currentTime, 2000, wateringStartTime, lastRainCheck, false, true,
        VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
        MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT
    );

    TEST_ASSERT_EQUAL(PHASE_WATERING, result.newPhase);
    TEST_ASSERT_EQUAL(ACTION_READ_SENSOR, result.action);
}

void test_watering_timeout_normal(void) {
    unsigned long wateringStartTime = 1000;
    unsigned long currentTime = 26000;
    ProcessResult result = processValveLogic(
        PHASE_WATERING, currentTime, 500, wateringStartTime, 25900, false, true,
        VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
        MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT
    );

    TEST_ASSERT_EQUAL(PHASE_CLOSING_VALVE, result.newPhase);
    TEST_ASSERT_EQUAL(ACTION_CLOSE_VALVE, result.action);
    TEST_ASSERT_TRUE(result.timeoutOccurred);
}

void test_watering_timeout_emergency(void) {
    unsigned long wateringStartTime = 1000;
    unsigned long currentTime = 31000;
    ProcessResult result = processValveLogic(
        PHASE_WATERING, currentTime, 500, wateringStartTime, 30900, false, true,
        VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
        MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT
    );

    TEST_ASSERT_EQUAL(PHASE_CLOSING_VALVE, result.newPhase);
    TEST_ASSERT_EQUAL(ACTION_EMERGENCY_STOP, result.action);
    TEST_ASSERT_TRUE(result.timeoutOccurred);
}

void test_watering_manual_stop(void) {
    unsigned long wateringStartTime = 3000;
    unsigned long currentTime = 5000;
    unsigned long lastRainCheck = 4800;
    ProcessResult result = processValveLogic(
        PHASE_WATERING, currentTime, 2000, wateringStartTime, lastRainCheck, false, false,
        VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
        MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT
    );

    TEST_ASSERT_EQUAL(PHASE_IDLE, result.newPhase);
    TEST_ASSERT_EQUAL(ACTION_CLOSE_VALVE, result.action);
    TEST_ASSERT_EQUAL(0, result.newWateringStartTime);
}

void test_watering_waits_for_sensor_check_interval(void) {
    unsigned long wateringStartTime = 3000;
    unsigned long currentTime = 5000;
    unsigned long lastRainCheck = 4950;
    ProcessResult result = processValveLogic(
        PHASE_WATERING, currentTime, 2000, wateringStartTime, lastRainCheck, false, true,
        VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
        MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT
    );

    TEST_ASSERT_EQUAL(PHASE_WATERING, result.newPhase);
    TEST_ASSERT_EQUAL(ACTION_NONE, result.action);
}

// ========== PHASE_CLOSING_VALVE Tests ==========

void test_closing_valve_returns_to_idle(void) {
    ProcessResult result = processValveLogic(
        PHASE_CLOSING_VALVE, 10000, 5000, 6000, 9800, true, true,
        VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
        MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT
    );

    TEST_ASSERT_EQUAL(PHASE_IDLE, result.newPhase);
    TEST_ASSERT_EQUAL(ACTION_CLOSE_VALVE, result.action);
    TEST_ASSERT_EQUAL(0, result.newWateringStartTime);
}

// ========== PHASE_ERROR Tests ==========

void test_error_phase_recovers_to_idle(void) {
    ProcessResult result = processValveLogic(
        PHASE_ERROR, 10000, 5000, 6000, 9800, false, false,
        VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
        MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT
    );

    TEST_ASSERT_EQUAL(PHASE_IDLE, result.newPhase);
    TEST_ASSERT_EQUAL(ACTION_CLOSE_VALVE, result.action);
    TEST_ASSERT_EQUAL(0, result.newWateringStartTime);
}

// ========== Full Cycle Tests ==========

void test_full_successful_watering_cycle(void) {
    unsigned long time = 1000;

    // 1. PHASE_OPENING_VALVE
    ProcessResult r1 = processValveLogic(PHASE_OPENING_VALVE, time, 0, 0, 0, false, true,
                                         VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
                                         MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT);
    TEST_ASSERT_EQUAL(PHASE_WAITING_STABILIZATION, r1.newPhase);

    // 2. PHASE_WAITING_STABILIZATION
    time = 1500;
    ProcessResult r2 = processValveLogic(PHASE_WAITING_STABILIZATION, time, r1.newValveOpenTime,
                                         0, 0, false, true, VALVE_STABILIZATION_DELAY,
                                         RAIN_CHECK_INTERVAL, MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT);
    TEST_ASSERT_EQUAL(PHASE_CHECKING_INITIAL_RAIN, r2.newPhase);

    // 3. PHASE_CHECKING_INITIAL_RAIN (dry)
    time = 1600;
    ProcessResult r3 = processValveLogic(PHASE_CHECKING_INITIAL_RAIN, time, r1.newValveOpenTime,
                                         0, r2.newLastRainCheck, false, true,
                                         VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
                                         MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT);
    TEST_ASSERT_EQUAL(PHASE_WATERING, r3.newPhase);
    TEST_ASSERT_EQUAL(ACTION_TURN_PUMP_ON, r3.action);

    // 4. PHASE_WATERING (sensor becomes wet)
    time = 4600;
    ProcessResult r4 = processValveLogic(PHASE_WATERING, time, r1.newValveOpenTime,
                                         r3.newWateringStartTime, r3.newLastRainCheck, true, true,
                                         VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
                                         MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT);
    TEST_ASSERT_EQUAL(PHASE_CLOSING_VALVE, r4.newPhase);
    TEST_ASSERT_FALSE(r4.timeoutOccurred);

    // 5. PHASE_CLOSING_VALVE
    ProcessResult r5 = processValveLogic(PHASE_CLOSING_VALVE, time, r1.newValveOpenTime,
                                         r3.newWateringStartTime, r4.newLastRainCheck, true, true,
                                         VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
                                         MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT);
    TEST_ASSERT_EQUAL(PHASE_IDLE, r5.newPhase);
}

void test_full_already_wet_cycle(void) {
    unsigned long time = 1000;

    // 1. PHASE_OPENING_VALVE
    ProcessResult r1 = processValveLogic(PHASE_OPENING_VALVE, time, 0, 0, 0, false, true,
                                         VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
                                         MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT);
    TEST_ASSERT_EQUAL(PHASE_WAITING_STABILIZATION, r1.newPhase);

    // 2. PHASE_WAITING_STABILIZATION
    time = 1500;
    ProcessResult r2 = processValveLogic(PHASE_WAITING_STABILIZATION, time, r1.newValveOpenTime,
                                         0, 0, false, true, VALVE_STABILIZATION_DELAY,
                                         RAIN_CHECK_INTERVAL, MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT);
    TEST_ASSERT_EQUAL(PHASE_CHECKING_INITIAL_RAIN, r2.newPhase);

    // 3. PHASE_CHECKING_INITIAL_RAIN (WET - tray already full)
    time = 1600;
    ProcessResult r3 = processValveLogic(PHASE_CHECKING_INITIAL_RAIN, time, r1.newValveOpenTime,
                                         0, r2.newLastRainCheck, true, true,
                                         VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
                                         MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT);
    TEST_ASSERT_EQUAL(PHASE_CLOSING_VALVE, r3.newPhase);
    TEST_ASSERT_TRUE(r3.rainDetected);

    // 4. PHASE_CLOSING_VALVE (pump never turned on)
    ProcessResult r4 = processValveLogic(PHASE_CLOSING_VALVE, time, r1.newValveOpenTime,
                                         0, r3.newLastRainCheck, true, true,
                                         VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
                                         MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT);
    TEST_ASSERT_EQUAL(PHASE_IDLE, r4.newPhase);
}

// ============================================
// OVERWATERING SCENARIO TESTS
// ============================================

// Helper: Simulate a full watering cycle
unsigned long simulateFullCycle(bool sensorStuckDry, unsigned long maxTime) {
    unsigned long time = 0;
    unsigned long startTime = time;
    bool isRaining = false;

    // Start watering
    ProcessResult r1 = processValveLogic(
        PHASE_OPENING_VALVE, time, 0, 0, 0, false, true,
        VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
        MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT
    );

    // Stabilization
    time += VALVE_STABILIZATION_DELAY;
    ProcessResult r2 = processValveLogic(
        PHASE_WAITING_STABILIZATION, time, r1.newValveOpenTime, 0, 0, false, true,
        VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
        MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT
    );

    // Initial rain check (sensor DRY)
    time += RAIN_CHECK_INTERVAL;
    ProcessResult r3 = processValveLogic(
        PHASE_CHECKING_INITIAL_RAIN, time, r1.newValveOpenTime,
        0, r2.newLastRainCheck, false, true,
        VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
        MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT
    );

    // Now in PHASE_WATERING - loop until timeout or sensor wet
    ProcessResult result = r3;
    while (result.newPhase == PHASE_WATERING && time - startTime < maxTime) {
        time += RAIN_CHECK_INTERVAL;

        // If sensor stuck dry, never becomes wet
        // Otherwise, simulate sensor becoming wet at 3 seconds
        if (!sensorStuckDry && (time - r3.newWateringStartTime) >= 3000) {
            isRaining = true;
        }

        result = processValveLogic(
            PHASE_WATERING, time, r1.newValveOpenTime,
            r3.newWateringStartTime, result.newLastRainCheck, isRaining, true,
            VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
            MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT
        );

        if (result.newPhase != PHASE_WATERING) {
            break;
        }
    }

    return time - startTime;
}

// Test 1: Sensor stuck dry triggers timeout
void test_overwatering_sensor_stuck_dry(void) {
    unsigned long duration = simulateFullCycle(true, 40000);
    TEST_ASSERT_GREATER_OR_EQUAL(MAX_WATERING_TIME, duration);
    TEST_ASSERT_LESS_THAN(MAX_WATERING_TIME + 2000, duration);
}

// Test 2: Emergency timeout triggers after absolute limit
void test_overwatering_emergency_timeout(void) {
    unsigned long wateringStartTime = 1000;
    unsigned long currentTime = wateringStartTime + ABSOLUTE_SAFETY_TIMEOUT;

    ProcessResult result = processValveLogic(
        PHASE_WATERING, currentTime, 500, wateringStartTime, currentTime - 100,
        false, true,
        VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
        MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT
    );

    TEST_ASSERT_EQUAL(PHASE_CLOSING_VALVE, result.newPhase);
    TEST_ASSERT_TRUE(result.timeoutOccurred);
    TEST_ASSERT_EQUAL(ACTION_EMERGENCY_STOP, result.action);
}

// Test 3: millis() overflow handling
void test_overwatering_millis_overflow(void) {
    // Start watering 10 seconds before overflow
    unsigned long wateringStartTime = ULONG_MAX - 10000;

    // Current time is 5 seconds after overflow
    unsigned long currentTime = 5000;

    // BUG DETECTION: The state machine uses unsigned arithmetic
    // currentTime - wateringStartTime = 5000 - (ULONG_MAX - 10000)
    // This wraps to ~15000ms (not the expected ~49 days overflow)

    ProcessResult result = processValveLogic(
        PHASE_WATERING, currentTime, 500, wateringStartTime, currentTime - 100,
        false, true,
        VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
        MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT
    );

    // ACTUAL BEHAVIOR: System calculates elapsed as ~15000ms (< MAX_WATERING_TIME)
    // So it continues watering (DOES NOT trigger timeout)
    TEST_ASSERT_EQUAL(PHASE_WATERING, result.newPhase);
    TEST_ASSERT_FALSE(result.timeoutOccurred);

    // However, system will eventually timeout when the calculated time exceeds limit
    // Let's test: advance to point where wraparound elapsed > MAX_WATERING_TIME
    currentTime = MAX_WATERING_TIME + 1000; // 26 seconds after overflow

    result = processValveLogic(
        PHASE_WATERING, currentTime, 500, wateringStartTime, currentTime - 100,
        false, true,
        VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
        MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT
    );

    // Now it should timeout
    TEST_ASSERT_EQUAL(PHASE_CLOSING_VALVE, result.newPhase);
    TEST_ASSERT_TRUE(result.timeoutOccurred);
}

// Test 4: Multiple sensor failures
void test_overwatering_multiple_sensors_fail(void) {
    int failedValves = 6;
    unsigned long totalDuration = 0;

    for (int i = 0; i < failedValves; i++) {
        unsigned long valveDuration = simulateFullCycle(true, 40000);
        totalDuration += valveDuration;
    }

    // Total: ~6 * 25s = 150s (2.5 minutes)
    TEST_ASSERT_GREATER_OR_EQUAL(6 * MAX_WATERING_TIME, totalDuration);
    TEST_ASSERT_LESS_THAN(6 * (MAX_WATERING_TIME + 2000), totalDuration);
}

// Test 5: Manual stop works during overwatering
void test_overwatering_manual_stop_works(void) {
    unsigned long wateringStartTime = 1000;
    unsigned long currentTime = 15000; // 14 seconds in
    unsigned long lastRainCheck = 14800;

    ProcessResult result = processValveLogic(
        PHASE_WATERING, currentTime, 500, wateringStartTime, lastRainCheck,
        false, // Sensor dry (stuck)
        false, // Manual stop
        VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
        MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT
    );

    // Should immediately stop
    TEST_ASSERT_EQUAL(PHASE_IDLE, result.newPhase);
    TEST_ASSERT_EQUAL(ACTION_CLOSE_VALVE, result.action);
}

// Test 6: Timeout takes priority over sensor check interval
void test_overwatering_timeout_priority(void) {
    unsigned long wateringStartTime = 1000;
    unsigned long currentTime = wateringStartTime + MAX_WATERING_TIME;
    unsigned long lastRainCheck = currentTime - 50; // Only 50ms ago

    ProcessResult result = processValveLogic(
        PHASE_WATERING, currentTime, 500, wateringStartTime, lastRainCheck,
        false, true,
        VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
        MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT
    );

    // Timeout check runs BEFORE sensor check
    TEST_ASSERT_EQUAL(PHASE_CLOSING_VALVE, result.newPhase);
    TEST_ASSERT_TRUE(result.timeoutOccurred);
}

// Test 7: Sensor becomes wet immediately stops
void test_overwatering_sensor_recovery(void) {
    unsigned long wateringStartTime = 1000;
    unsigned long currentTime = 15000; // 14 seconds in
    unsigned long lastRainCheck = 14800;

    ProcessResult result = processValveLogic(
        PHASE_WATERING, currentTime, 500, wateringStartTime, lastRainCheck,
        true, // Sensor becomes wet (recovered)
        true,
        VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
        MAX_WATERING_TIME, ABSOLUTE_SAFETY_TIMEOUT
    );

    // Should immediately close
    TEST_ASSERT_EQUAL(PHASE_CLOSING_VALVE, result.newPhase);
    TEST_ASSERT_EQUAL(ACTION_CLOSE_VALVE, result.action);
    TEST_ASSERT_FALSE(result.timeoutOccurred); // Not a timeout - sensor detected
}

// Test 8: Realistic scenario - partial sensor failure
void test_overwatering_realistic_partial_failure(void) {
    unsigned long failedValveTime = 0;
    unsigned long normalValveTime = 0;

    // 3 failed sensors (timeout)
    for (int i = 0; i < 3; i++) {
        failedValveTime += simulateFullCycle(true, 40000);
    }

    // 3 normal sensors (complete quickly)
    for (int i = 3; i < 6; i++) {
        normalValveTime += simulateFullCycle(false, 40000);
    }

    // Failed valves: ~25s each
    TEST_ASSERT_GREATER_OR_EQUAL(75000, failedValveTime);

    // Normal valves: ~3s each
    TEST_ASSERT_LESS_THAN(20000, normalValveTime);
}

// ============================================
// PER-VALVE TIMEOUT CONFIGURATION TESTS
// ============================================

// Test per-valve timeout configuration
void test_per_valve_timeout_configuration(void) {
    // Test valve with longer timeout (valve 0 = 40s)
    unsigned long wateringStartTime = 1000;
    unsigned long currentTime = wateringStartTime + 39000; // 39s elapsed

    ProcessResult result = processValveLogic(
        PHASE_WATERING, currentTime, 0, wateringStartTime,
        currentTime - 100, false, true,
        VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
        getValveNormalTimeout(0), getValveEmergencyTimeout(0)
    );

    // Should NOT timeout yet (39s < 40s)
    TEST_ASSERT_FALSE(result.timeoutOccurred);
    TEST_ASSERT_EQUAL(PHASE_WATERING, result.newPhase);

    // Now test at 40s boundary
    currentTime = wateringStartTime + 40000;
    result = processValveLogic(
        PHASE_WATERING, currentTime, 0, wateringStartTime,
        currentTime - 100, false, true,
        VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
        getValveNormalTimeout(0), getValveEmergencyTimeout(0)
    );

    // Should timeout now (40s >= 40s)
    TEST_ASSERT_TRUE(result.timeoutOccurred);
    TEST_ASSERT_EQUAL(PHASE_CLOSING_VALVE, result.newPhase);
}

// Test emergency timeout for different valves
void test_per_valve_emergency_timeout(void) {
    // Test valve 0 (emergency = 45s)
    unsigned long wateringStartTime = 1000;
    unsigned long currentTime = wateringStartTime + 45000;

    ProcessResult result = processValveLogic(
        PHASE_WATERING, currentTime, 0, wateringStartTime,
        currentTime - 100, false, true,
        VALVE_STABILIZATION_DELAY, RAIN_CHECK_INTERVAL,
        getValveNormalTimeout(0), getValveEmergencyTimeout(0)
    );

    TEST_ASSERT_TRUE(result.timeoutOccurred);
    TEST_ASSERT_EQUAL(ACTION_EMERGENCY_STOP, result.action);
}

// ========== Main Test Runner ==========

// ============================================
// v1.33.0 TESTS: cap 14, migration, partial fill, early wet
// ============================================
void test_v133_clamp_multiplier_cap_is_14(void) {
    TEST_ASSERT_EQUAL_FLOAT(14.0f, MAX_INTERVAL_MULTIPLIER);
    TEST_ASSERT_EQUAL_FLOAT(14.0f, LearningAlgorithm::clampMultiplier(20.0f));
    TEST_ASSERT_EQUAL_FLOAT(13.5f, LearningAlgorithm::clampMultiplier(13.5f));
    TEST_ASSERT_EQUAL_FLOAT(1.0f, LearningAlgorithm::clampMultiplier(0.2f));
}

void test_v133_migration_math(void) {
    using LearningAlgorithm::migratedMultiplierV133;
    TEST_ASSERT_EQUAL_FLOAT(5.0f, migratedMultiplierV133(5, 1.0f));
    TEST_ASSERT_EQUAL_FLOAT(5.0f, migratedMultiplierV133(5, 7.0f));
    TEST_ASSERT_EQUAL_FLOAT(5.0f, migratedMultiplierV133(5, 14.0f));
    TEST_ASSERT_EQUAL_FLOAT(9.0f, migratedMultiplierV133(0, 6.0f));
    TEST_ASSERT_EQUAL_FLOAT(9.75f, migratedMultiplierV133(1, 6.5f));
    TEST_ASSERT_EQUAL_FLOAT(10.5f, migratedMultiplierV133(4, 7.0f));
    TEST_ASSERT_EQUAL_FLOAT(14.0f, migratedMultiplierV133(2, 10.0f));
}

// v1.33.2: the learning file the firmware writes must parse back.
// Same shape as WateringSystem::saveLearningData(), worst-case values.
static String buildLearningJson(size_t cap) {
    DynamicJsonDocument doc(cap);
    JsonArray arr = doc.createNestedArray("valves");
    for (int i = 0; i < 6; i++) {
        JsonObject o = arr.createNestedObject();
        o["index"] = i;
        o["lastWateringCompleteTime"] = 4294967295UL;
        o["lastWateringAttemptTime"] = 4294967295UL;
        o["lastWateringCompleteAgeMs"] = 4294967295UL;
        o["lastWateringAttemptAgeMs"] = 4294967295UL;
        o["emptyToFullDuration"] = 4294967295UL;
        o["baselineFillDuration"] = 4294967295UL;
        o["lastFillDuration"] = 4294967295UL;
        o["previousFillDuration"] = 4294967295UL;
        o["lastWaterLevelPercent"] = 99.99f;
        o["isCalibrated"] = true;
        o["totalWateringCycles"] = 99999;
        o["consecutiveTimeouts"] = 99;
        o["autoWateringEnabled"] = true;
        o["intervalMultiplier"] = 13.875f;
        o["lastCycleWasTimeoutRecovery"] = true;
    }
    doc["savedAtMillis"] = 4294967295UL;
    doc["scheduleMigrationV133"] = true;
    doc["scheduleMigrationV1331"] = true;
    doc["restoreV1332"] = true;
    doc["savedAtRealTime"] = 4294967295UL;
    TEST_ASSERT_FALSE(doc.overflowed());
    String out;
    serializeJson(doc, out);
    return out;
}

void test_v1332_learning_json_roundtrip(void) {
    String json = buildLearningJson(LEARNING_JSON_CAPACITY);
    // Parsing from a stream copies every key: needs more than building did.
    DynamicJsonDocument big(LEARNING_JSON_CAPACITY);
    DeserializationError ok = deserializeJson(big, json.c_str());
    TEST_ASSERT_TRUE_MESSAGE(ok == DeserializationError::Ok, ok.c_str());
    TEST_ASSERT_EQUAL(6, big["valves"].size());
    TEST_ASSERT_TRUE(big["restoreV1332"].as<bool>());
    // Headroom: real use must stay well under capacity.
    TEST_ASSERT_TRUE(big.memoryUsage() * 2 < LEARNING_JSON_CAPACITY);
    // Regression proof: the old 2048 buffer cannot read this file.
    DynamicJsonDocument small(2048);
    TEST_ASSERT_TRUE(deserializeJson(small, json.c_str()) == DeserializationError::NoMemory);
    printf("learning json: %u bytes text, %u bytes parsed\n", (unsigned)json.length(), (unsigned)big.memoryUsage());
}

void test_v1332_restore_math(void) {
    using namespace LearningRestoreV1332;
    // Clock not set -> 0 (caller falls back)
    TEST_ASSERT_EQUAL_UINT32(0, restoredAgeMs(0, 1000));
    // 1 hour after tray 1's last watering
    TEST_ASSERT_EQUAL_UINT32(3600000UL, restoredAgeMs(0, LAST_WATER_EPOCH[0] + 3600));
    TEST_ASSERT_EQUAL_UINT32(0, restoredAgeMs(6, LAST_WATER_EPOCH[0] + 3600));
    // pick the more recent watering
    TEST_ASSERT_EQUAL_UINT32(100, pickAgeMs(true, 100, 5000));
    TEST_ASSERT_EQUAL_UINT32(5000, pickAgeMs(false, 0, 5000));
    TEST_ASSERT_EQUAL_UINT32(5000, pickAgeMs(true, 9000, 5000));
    TEST_ASSERT_EQUAL_UINT32(0, pickAgeMs(false, 0, 0));
    TEST_ASSERT_EQUAL_FLOAT(5.0f, MULTIPLIER[5]);
    for (int i = 0; i < 6; i++) {
        TEST_ASSERT_TRUE(BASELINE_MS[i] > 10000 && BASELINE_MS[i] < 31000);
        TEST_ASSERT_TRUE(MULTIPLIER[i] >= 1.0f && MULTIPLIER[i] <= MAX_INTERVAL_MULTIPLIER);
    }
}

void test_v1331_tray6_five_days(void) {
    using LearningAlgorithm::migratedMultiplierV1331;
    TEST_ASSERT_EQUAL_FLOAT(5.0f, migratedMultiplierV1331(5, 2.5f));
    TEST_ASSERT_EQUAL_FLOAT(5.0f, migratedMultiplierV1331(5, 9.0f));
    TEST_ASSERT_EQUAL_FLOAT(9.75f, migratedMultiplierV1331(0, 9.75f));
    TEST_ASSERT_EQUAL_FLOAT(7.87f, migratedMultiplierV1331(2, 7.87f));
}

void test_v133_partial_fill_decision(void) {
    using namespace SensorDebounce;
    const float f = PARTIAL_FILL_FRACTION;
    TEST_ASSERT_EQUAL_UINT32(8820, partialFillTargetMs(14700, f));
    TEST_ASSERT_FALSE(shouldStopPartialFill(true, 14700, 8819, false, f));
    TEST_ASSERT_TRUE(shouldStopPartialFill(true, 14700, 8820, false, f));
    TEST_ASSERT_TRUE(shouldStopPartialFill(true, 14700, 12000, false, f));
    TEST_ASSERT_FALSE(shouldStopPartialFill(true, 14700, 9000, true, f));
    TEST_ASSERT_FALSE(shouldStopPartialFill(false, 14700, 20000, false, f));
    TEST_ASSERT_FALSE(shouldStopPartialFill(true, 0, 20000, false, f));
}

void test_v133_early_wet_decision(void) {
    using namespace SensorDebounce;
    const int minLow = EARLY_WET_MIN_LOW_SAMPLES, need = EARLY_WET_CONSECUTIVE_POLLS;
    int st = 0;
    st = nextEarlyWetStreak(st, 1, minLow); TEST_ASSERT_FALSE(earlyWetConfirmed(st, need));
    st = nextEarlyWetStreak(st, 1, minLow); TEST_ASSERT_FALSE(earlyWetConfirmed(st, need));
    st = nextEarlyWetStreak(0, 2, minLow); TEST_ASSERT_FALSE(earlyWetConfirmed(st, need));
    st = nextEarlyWetStreak(st, 2, minLow); TEST_ASSERT_TRUE(earlyWetConfirmed(st, need));
    st = nextEarlyWetStreak(nextEarlyWetStreak(0, 3, minLow), 7, minLow);
    TEST_ASSERT_TRUE(earlyWetConfirmed(st, need));
    st = nextEarlyWetStreak(nextEarlyWetStreak(0, 2, minLow), 0, minLow);
    TEST_ASSERT_EQUAL_INT(0, st);
    st = nextEarlyWetStreak(st, 2, minLow);
    TEST_ASSERT_FALSE(earlyWetConfirmed(st, need));
    TEST_ASSERT_FALSE(isWet(4, RAIN_SENSOR_DEBOUNCE_THRESHOLD));
    TEST_ASSERT_TRUE(isWet(5, RAIN_SENSOR_DEBOUNCE_THRESHOLD));
}

void test_v133_new_valve_fields_reset_by_prepare(void) {
    ValveController v(0);
    v.earlyWetStreak = 3; v.partialFillDone = true; v.partialPumpMs = 5000;
    prepareValveCycle(&v);
    TEST_ASSERT_EQUAL_INT(0, v.earlyWetStreak);
    TEST_ASSERT_FALSE(v.partialFillDone);
    TEST_ASSERT_EQUAL_UINT32(0, v.partialPumpMs);
}

// ============================================
// NTP SYNC TESTS (system epoch = Moscow local time)
// ============================================
static const long MSK = 3 * 3600;
static const unsigned long UTC_2203_MSK = 1798484580UL;  // 2026-12-28 19:03:00 UTC

// trueUtc runs with waitMs(); the answer arrives answerAfterMs after startNtp().
struct FakeNtpIo {
    unsigned long trueUtc = UTC_2203_MSK;
    unsigned long systemEpoch = UTC_2203_MSK + MSK - 600;  // stale by 10 minutes
    unsigned long rtcEpoch = UTC_2203_MSK + MSK - 600;
    long answerAfterMs = 1000;  // < 0 = never
    long elapsedMs = 0;
    int rtcWrites = 0;
    bool running = false;

    void startNtp() { running = true; elapsedMs = 0; }
    unsigned long ntpUtc() {
        return (running && answerAfterMs >= 0 && elapsedMs >= answerAfterMs) ? trueUtc : 0;
    }
    void stopNtp() { running = false; }
    void waitMs(unsigned long ms) {
        elapsedMs += ms;
        if (elapsedMs % 1000 == 0) { trueUtc++; systemEpoch++; rtcEpoch++; }
    }
    void setClock(time_t local) { rtcEpoch = systemEpoch = local; rtcWrites++; }
    unsigned long lokiStamp() { return TimeSyncLogic::localEpochToUtc(systemEpoch, MSK); }
};

static bool runSync(FakeNtpIo &io) {
    time_t local = 0;
    return TimeSyncLogic::syncFromNtp(io, MSK, 10000, 100, local);
}

void test_ntp_sync_with_stale_clock_waits_for_the_answer(void) {
    FakeNtpIo io;
    TEST_ASSERT_TRUE(runSync(io));
    TEST_ASSERT_EQUAL_INT(1000, io.elapsedMs);
    TEST_ASSERT_EQUAL_INT(1, io.rtcWrites);
    TEST_ASSERT_EQUAL_UINT32(io.trueUtc + MSK, io.systemEpoch);
    TEST_ASSERT_EQUAL_UINT32(io.trueUtc + MSK, io.rtcEpoch);
    TEST_ASSERT_FALSE(io.running);
}

void test_ntp_sync_timeout_changes_nothing(void) {
    FakeNtpIo io;
    io.answerAfterMs = -1;
    TEST_ASSERT_FALSE(runSync(io));
    TEST_ASSERT_EQUAL_INT(10000, io.elapsedMs);
    TEST_ASSERT_EQUAL_INT(0, io.rtcWrites);
    TEST_ASSERT_EQUAL_UINT32(io.trueUtc + MSK - 600, io.systemEpoch);
    TEST_ASSERT_FALSE(io.running);
}

void test_ntp_sync_twice_does_not_add_the_offset_twice(void) {
    FakeNtpIo io;
    TEST_ASSERT_TRUE(runSync(io));
    TEST_ASSERT_TRUE(runSync(io));
    TEST_ASSERT_EQUAL_INT(2, io.rtcWrites);
    TEST_ASSERT_EQUAL_UINT32(io.trueUtc + MSK, io.systemEpoch);
}

void test_loki_stamps_are_utc_before_and_after_sync(void) {
    FakeNtpIo io;
    io.systemEpoch = io.rtcEpoch = io.trueUtc + MSK;  // correct chip
    TEST_ASSERT_EQUAL_UINT32(io.trueUtc, io.lokiStamp());
    TEST_ASSERT_TRUE(runSync(io));
    TEST_ASSERT_EQUAL_UINT32(io.trueUtc, io.lokiStamp());
}

void test_ntp_sync_near_midnight_moves_to_next_moscow_day(void) {
    FakeNtpIo io;
    io.trueUtc = 1798491599UL;  // 2026-12-28 20:59:59 UTC = 23:59:59 MSK
    TEST_ASSERT_TRUE(runSync(io));  // the answer comes 1 s later
    time_t local = io.systemEpoch;
    struct tm t;
    gmtime_r(&local, &t);
    TEST_ASSERT_EQUAL_INT(29, t.tm_mday);
    TEST_ASSERT_EQUAL_INT(0, t.tm_hour);
    TEST_ASSERT_EQUAL_INT(0, t.tm_min);
}

void test_ntp_sync_rejects_an_implausible_answer(void) {
    FakeNtpIo io;
    io.trueUtc = 1000;
    TEST_ASSERT_FALSE(runSync(io));
    TEST_ASSERT_EQUAL_INT(0, io.rtcWrites);
}

int main(int argc, char **argv) {
    UNITY_BEGIN();
    RUN_TEST(test_v133_clamp_multiplier_cap_is_14);
    RUN_TEST(test_v133_migration_math);
    RUN_TEST(test_v1331_tray6_five_days);
    RUN_TEST(test_v1332_learning_json_roundtrip);
    RUN_TEST(test_v1332_restore_math);
    RUN_TEST(test_v133_partial_fill_decision);
    RUN_TEST(test_v133_early_wet_decision);
    RUN_TEST(test_v133_new_valve_fields_reset_by_prepare);

    // ValveQueueLogic tests
    RUN_TEST(test_queue_empty_by_default);
    RUN_TEST(test_queue_enqueue_appends);
    RUN_TEST(test_queue_dedupes_same_valve);
    RUN_TEST(test_queue_fifo_order);
    RUN_TEST(test_queue_dequeue_empty_returns_false);
    RUN_TEST(test_queue_remove_by_index);
    RUN_TEST(test_queue_remove_missing_returns_false);
    RUN_TEST(test_queue_clear);
    RUN_TEST(test_queue_enqueue_full_returns_false);
    RUN_TEST(test_queue_can_dequeue_all_conditions);

    // Learning Algorithm Tests
    RUN_TEST(test_calculate_water_level);
    RUN_TEST(test_calculate_empty_duration);
    RUN_TEST(test_fill_duration_validation_rejects_persisted_day_values);
    RUN_TEST(test_invalid_baseline_repairs_from_recent_fill_history);
    RUN_TEST(test_cycle_helpers_clear_abort_marker_and_mark_full_without_learning);
    RUN_TEST(test_reacquiring_baseline_preserves_calibrated_seven_day_schedule);
    RUN_TEST(test_format_duration);

    // Plant Light Schedule Tests
    RUN_TEST(test_plant_light_schedule_is_on_at_22_00);
    RUN_TEST(test_plant_light_schedule_stays_on_after_midnight);
    RUN_TEST(test_plant_light_schedule_turns_off_at_07_00);
    RUN_TEST(test_plant_light_schedule_is_off_during_day);
    RUN_TEST(test_get_time_since_last_attempt_uses_realtime_fallback);
    RUN_TEST(test_should_water_now_blocks_retry_until_realtime_min_interval_passes);

    // State Machine Tests - PHASE_IDLE
    RUN_TEST(test_idle_phase_does_nothing);

    // State Machine Tests - PHASE_OPENING_VALVE
    RUN_TEST(test_opening_valve_transitions_to_stabilization);

    // State Machine Tests - PHASE_WAITING_STABILIZATION
    RUN_TEST(test_stabilization_waits_for_delay);
    RUN_TEST(test_stabilization_transitions_after_delay);

    // State Machine Tests - PHASE_CHECKING_INITIAL_RAIN
    RUN_TEST(test_initial_rain_check_sensor_dry_starts_watering);
    RUN_TEST(test_initial_rain_check_sensor_wet_skips_watering);
    RUN_TEST(test_initial_rain_check_waits_for_interval);

    // State Machine Tests - PHASE_WATERING
    RUN_TEST(test_watering_completes_when_sensor_wet);
    RUN_TEST(test_watering_continues_when_sensor_dry);
    RUN_TEST(test_watering_timeout_normal);
    RUN_TEST(test_watering_timeout_emergency);
    RUN_TEST(test_watering_manual_stop);
    RUN_TEST(test_watering_waits_for_sensor_check_interval);

    // State Machine Tests - PHASE_CLOSING_VALVE
    RUN_TEST(test_closing_valve_returns_to_idle);

    // State Machine Tests - PHASE_ERROR
    RUN_TEST(test_error_phase_recovers_to_idle);

    // State Machine Tests - Full Cycles
    RUN_TEST(test_full_successful_watering_cycle);
    RUN_TEST(test_full_already_wet_cycle);

    // Overwatering Scenario Tests
    RUN_TEST(test_overwatering_sensor_stuck_dry);
    RUN_TEST(test_overwatering_emergency_timeout);
    RUN_TEST(test_overwatering_millis_overflow);
    RUN_TEST(test_overwatering_multiple_sensors_fail);
    RUN_TEST(test_overwatering_manual_stop_works);
    RUN_TEST(test_overwatering_timeout_priority);
    RUN_TEST(test_overwatering_sensor_recovery);
    RUN_TEST(test_overwatering_realistic_partial_failure);

    // Per-Valve Timeout Configuration Tests
    RUN_TEST(test_per_valve_timeout_configuration);
    RUN_TEST(test_per_valve_emergency_timeout);

    // Adaptive Interval Cap + Timeout-Decrement Tests (v1.27.0)
    RUN_TEST(test_valve_controller_initializes_timeout_recovery_flag_false);
    RUN_TEST(test_clamp_multiplier_within_range_unchanged);
    RUN_TEST(test_clamp_multiplier_below_min_clamps_to_one);
    RUN_TEST(test_clamp_multiplier_above_max_clamps_to_cap);
    RUN_TEST(test_decrement_on_timeout_subtracts_quarter);
    RUN_TEST(test_decrement_on_timeout_floors_at_one);
    RUN_TEST(test_decrement_on_timeout_caps_input_too);
    RUN_TEST(test_max_interval_multiplier_is_fourteen_days);
    RUN_TEST(test_rain_debounce_single_stray_low_reads_dry);
    RUN_TEST(test_rain_debounce_just_below_threshold_reads_dry);
    RUN_TEST(test_rain_debounce_threshold_and_above_reads_wet);
    RUN_TEST(test_wet_confirm_single_read_not_enough);
    RUN_TEST(test_wet_confirm_consecutive_reads_confirm);
    RUN_TEST(test_wet_confirm_dry_read_resets_streak);

    // Firmware update logic
    RUN_TEST(test_ota_version_compare_is_numeric);
    RUN_TEST(test_ota_manifest_valid);
    RUN_TEST(test_ota_manifest_uppercase_sha_is_normalized);
    RUN_TEST(test_ota_manifest_rejects_mini_image);
    RUN_TEST(test_ota_manifest_rejects_other_urls);
    RUN_TEST(test_ota_manifest_rejects_bad_fields);
    RUN_TEST(test_ota_decide_update);
    RUN_TEST(test_ota_trial_actions);
    RUN_TEST(test_ota_sender_check);
    RUN_TEST(test_ota_sender_check_ignores_forward_and_text);
    RUN_TEST(test_ota_first_update_slice_stops_at_next_update);

    RUN_TEST(test_ntp_sync_with_stale_clock_waits_for_the_answer);
    RUN_TEST(test_ntp_sync_timeout_changes_nothing);
    RUN_TEST(test_ntp_sync_twice_does_not_add_the_offset_twice);
    RUN_TEST(test_loki_stamps_are_utc_before_and_after_sync);
    RUN_TEST(test_ntp_sync_near_midnight_moves_to_next_moscow_day);
    RUN_TEST(test_ntp_sync_rejects_an_implausible_answer);

    return UNITY_END();
}

#endif // NATIVE_TEST
