/*
 * C6 SDIO OTA — CrowPanel ESP32-P4
 *
 * Upgrades ESP32-C6 co-processor firmware via SDIO OTA.
 * Host starts no WiFi — isolates SDIO transport from WiFi contention.
 *
 * Strategic logging tags:
 *   [PHASE]  — phase transitions (grep for experiment flow)
 *   [DIAG]   — diagnostic measurements (timing, versions, sizes)
 *   [PASS]   — success indicators
 *   [FAIL]   — failure indicators with error codes
 *   [WARN]   — non-fatal anomalies
 */

#include <stdio.h>
#include <inttypes.h>
#include <string.h>
#include "esp_log.h"
#include "esp_system.h"
#include "nvs_flash.h"
#include "esp_event.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_err.h"
#include "esp_hosted.h"

#if __has_include("esp_hosted_ota.h")
#include "esp_hosted_ota.h"
#endif

#if __has_include("esp_hosted_api_types.h")
#include "esp_hosted_api_types.h"
#endif

#include "esp_timer.h"
#include "esp_app_desc.h"
#include "ota_littlefs.h"

static const char *TAG = "c6-sdio-ota";

/*
 * Target co-processor version for this run. Pass it at build time instead of editing
 * this file, e.g.
 *
 *     pio run -e crowpanel-p4-50 -t upload --upload-port /dev/ttyUSB0   # after
 *     PLATFORMIO_BUILD_FLAGS=-DC6_TARGET_FW=2.12.13
 *
 * The value is only ever used as text and as three numbers, so it needs no quoting:
 * both -DC6_TARGET_FW=2.12.13 and -DC6_TARGET_FW='"2.12.13"' work.
 */
#ifndef C6_TARGET_FW
#define C6_TARGET_FW 2.12.13
#endif

#define C6_STR_(x) #x
#define C6_STR(x) C6_STR_(x)
#define C6_TARGET_FW_VERSION C6_STR(C6_TARGET_FW)

static uint32_t c6_target_major = 0;
static uint32_t c6_target_minor = 0;
static uint32_t c6_target_patch = 0;

static void c6_target_version_init(void)
{
    const char *p = C6_TARGET_FW_VERSION;
    while (*p != '\0' && (*p < '0' || *p > '9')) {
        p++;
    }
    if (sscanf(p, "%" SCNu32 ".%" SCNu32 ".%" SCNu32, &c6_target_major, &c6_target_minor, &c6_target_patch) != 3) {
        ESP_LOGE(TAG, "[FAIL] Unparsable C6_TARGET_FW '%s' - expected MAJOR.MINOR.PATCH", C6_TARGET_FW_VERSION);
        c6_target_major = 0;
        c6_target_minor = 0;
        c6_target_patch = 0;
    }
}

static bool c6_version_matches(const esp_hosted_coprocessor_fwver_t *ver)
{
    return ver->major1 == c6_target_major && ver->minor1 == c6_target_minor && ver->patch1 == c6_target_patch;
}

static void halt(void)
{
    ESP_LOGI(TAG, "HALTED.");
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(10000));
    }
}

static int64_t ms_since_boot(void) {
    return esp_timer_get_time() / 1000;
}

static bool phase_query_version(void) {
    ESP_LOGW(TAG, "[PHASE] 1/5 VERSION-QUERY start t=%" PRId64 "ms", ms_since_boot());

    esp_hosted_coprocessor_fwver_t ver = {0};
    esp_err_t ret = esp_hosted_get_coprocessor_fwversion(&ver);

    if (ret == ESP_OK) {
        ESP_LOGI(TAG, "[DIAG] C6 firmware: %" PRIu32 ".%" PRIu32 ".%" PRIu32,
                 ver.major1, ver.minor1, ver.patch1);
        if (c6_version_matches(&ver)) {
            ESP_LOGI(TAG, "[PASS] C6 already at v%s — OTA not needed", C6_TARGET_FW_VERSION);
            return true;
        }
        ESP_LOGI(TAG, "[DIAG] C6 needs upgrade from %" PRIu32 ".%" PRIu32 ".%" PRIu32 " to %s",
                 ver.major1, ver.minor1, ver.patch1, C6_TARGET_FW_VERSION);
    } else {
        ESP_LOGW(TAG, "[WARN] Version query failed: %s (0x%x) — expected for v2.3.0 (RPC timeout)",
                 esp_err_to_name(ret), ret);
        ESP_LOGI(TAG, "[DIAG] Proceeding with OTA despite version query failure");
    }
    return false;
}

static int phase_ota_transfer(void) {
    ESP_LOGW(TAG, "[PHASE] 2/5 OTA-TRANSFER start t=%" PRId64 "ms", ms_since_boot());

    int64_t ota_start = ms_since_boot();
    uint8_t delete_after = 0;
    int ret = ota_littlefs_perform(delete_after);
    int64_t ota_end_time = ms_since_boot();
    int64_t duration = ota_end_time - ota_start;

    if (ret == ESP_HOSTED_SLAVE_OTA_COMPLETED) {
        ESP_LOGI(TAG, "[PASS] OTA transfer completed in %" PRId64 "ms", duration);
    } else if (ret == ESP_HOSTED_SLAVE_OTA_NOT_REQUIRED) {
        ESP_LOGI(TAG, "[PASS] OTA not required (slave firmware matches)");
    } else {
        ESP_LOGE(TAG, "[FAIL] OTA transfer failed: %s (0x%x) after %" PRId64 "ms",
                 esp_err_to_name(ret), ret, duration);
        ESP_LOGE(TAG, "[FAIL] SDIO transport may have died during transfer");
        ESP_LOGE(TAG, "[DIAG] If duration < 5000ms: transport init or begin failed");
        ESP_LOGE(TAG, "[DIAG] If duration 5000-30000ms: transport died mid-transfer (v2.3.0 bug)");
        ESP_LOGE(TAG, "[DIAG] If duration > 30000ms: timeout waiting for slave response");
    }

    return ret;
}

static void phase_activate(void) {
    ESP_LOGW(TAG, "[PHASE] 3/5 OTA-ACTIVATE start t=%" PRId64 "ms", ms_since_boot());

    esp_err_t ret = esp_hosted_slave_ota_activate();
    if (ret == ESP_OK) {
        ESP_LOGI(TAG, "[PASS] Activate succeeded — C6 will boot new firmware after reset");
    } else {
        ESP_LOGE(TAG, "[FAIL] Activate failed: %s (0x%x)", esp_err_to_name(ret), ret);
        ESP_LOGE(TAG, "[DIAG] Activate failure means OTA image was written but not marked bootable");
        ESP_LOGE(TAG, "[DIAG] C6 will continue booting old firmware on next reset");
    }
}
 
static void phase_verify(void) {
    ESP_LOGW(TAG, "[PHASE] 4/5 VERIFY start t=%" PRId64 "ms", ms_since_boot());
    ESP_LOGI(TAG, "[DIAG] Waiting 3s for C6 reboot...");
    vTaskDelay(pdMS_TO_TICKS(3000));

    esp_hosted_coprocessor_fwver_t ver = {0};
    esp_err_t ret = esp_hosted_get_coprocessor_fwversion(&ver);

    if (ret == ESP_OK) {
        ESP_LOGI(TAG, "[DIAG] C6 version after OTA: %" PRIu32 ".%" PRIu32 ".%" PRIu32,
                 ver.major1, ver.minor1, ver.patch1);
        if (c6_version_matches(&ver)) {
            ESP_LOGI(TAG, "[PASS] *** C6 UPGRADED TO v%s — SUCCESS ***", C6_TARGET_FW_VERSION);
        } else {
            ESP_LOGW(TAG, "[WARN] Version changed but not to %s — unexpected", C6_TARGET_FW_VERSION);
        }
    } else {
        ESP_LOGW(TAG, "[WARN] Post-OTA version query failed: %s (0x%x)", esp_err_to_name(ret), ret);
        ESP_LOGI(TAG, "[DIAG] This may be normal if C6 is still rebooting");
        ESP_LOGI(TAG, "[DIAG] Reflash normal firmware and check WiFi behavior to confirm upgrade");
    }
}

void setup(void)
{
    ESP_LOGW(TAG, "==========================================================");
    ESP_LOGW(TAG, "  C6 SDIO OTA — CrowPanel ESP32-P4");
    ESP_LOGW(TAG, "  Target: ESP32-C6 upgrade via SDIO");
    ESP_LOGW(TAG, "  Target co-processor version: %s", C6_TARGET_FW_VERSION);
    ESP_LOGW(TAG, "  Host WiFi: DISABLED (SDIO transport only)");
    ESP_LOGW(TAG, "==========================================================");

    ESP_LOGW(TAG, "[PHASE] 0/5 INIT start t=%" PRId64 "ms", ms_since_boot());

    esp_err_t ret;

    c6_target_version_init();

    ret = nvs_flash_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "[FAIL] NVS init failed: %s", esp_err_to_name(ret));
        return;
    }
    ESP_LOGI(TAG, "[DIAG] NVS initialized");

    ret = esp_event_loop_create_default();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "[FAIL] Event loop creation failed: %s", esp_err_to_name(ret));
        return;
    }

    ESP_LOGI(TAG, "[DIAG] Initializing esp_hosted SDIO transport (no WiFi)...");
    int64_t hosted_start = ms_since_boot();
    ret = esp_hosted_init();
    int64_t hosted_init_time = ms_since_boot() - hosted_start;
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "[FAIL] esp_hosted_init failed: %s (0x%x) after %" PRId64 "ms",
                 esp_err_to_name(ret), ret, hosted_init_time);
        ESP_LOGE(TAG, "[FAIL] SDIO transport cannot initialize — all OTA paths blocked");
        ESP_LOGE(TAG, "[DIAG] Check: C6 powered? Reset pin GPIO32 toggling? SDIO pins correct?");
        return;
    }
    ESP_LOGI(TAG, "[PASS] esp_hosted_init OK in %" PRId64 "ms", hosted_init_time);

    ESP_LOGI(TAG, "[DIAG] Connecting to C6 slave...");
    int64_t connect_start = ms_since_boot();
    ret = esp_hosted_connect_to_slave();
    int64_t connect_time = ms_since_boot() - connect_start;
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "[FAIL] esp_hosted_connect_to_slave failed: %s (0x%x) after %" PRId64 "ms",
                 esp_err_to_name(ret), ret, connect_time);
        ESP_LOGE(TAG, "[FAIL] SDIO handshake with C6 failed — transport broken");
        return;
    }
    ESP_LOGI(TAG, "[PASS] Connected to C6 slave in %" PRId64 "ms", connect_time);
    ESP_LOGW(TAG, "[PHASE] 0/5 INIT complete t=%" PRId64 "ms", ms_since_boot());

    bool already_upgraded = phase_query_version();
    if (already_upgraded) {
        ESP_LOGW(TAG, "[PHASE] 5/5 SUMMARY t=%" PRId64 "ms", ms_since_boot());
        ESP_LOGW(TAG, "  RESULT: C6 already at v%s — no OTA needed", C6_TARGET_FW_VERSION);
        halt();
    }

    int ota_result = phase_ota_transfer();

    if (ota_result == ESP_HOSTED_SLAVE_OTA_COMPLETED) {
        phase_activate();
        phase_verify();
    } else if (ota_result != ESP_HOSTED_SLAVE_OTA_NOT_REQUIRED) {
        ESP_LOGE(TAG, "[FAIL] Skipping activate/verify due to OTA transfer failure");
    }

    ESP_LOGW(TAG, "[PHASE] 5/5 SUMMARY t=%" PRId64 "ms", ms_since_boot());
    ESP_LOGW(TAG, "==========================================================");
    if (ota_result == ESP_HOSTED_SLAVE_OTA_COMPLETED) {
        ESP_LOGW(TAG, "  RESULT: OTA TRANSFER SUCCEEDED");
        ESP_LOGW(TAG, "  Next: Restore normal firmware and check WiFi stability");
    } else if (ota_result == ESP_HOSTED_SLAVE_OTA_NOT_REQUIRED) {
        ESP_LOGW(TAG, "  RESULT: OTA NOT REQUIRED (already up to date)");
    } else {
        ESP_LOGW(TAG, "  RESULT: OTA FAILED");
        ESP_LOGW(TAG, "  Next: Analyze [FAIL] and [DIAG] lines above");
    }
    ESP_LOGW(TAG, "==========================================================");
    ESP_LOGW(TAG, "  Halting. Reset board to run again.");

    halt();
}

void loop(void)
{
    halt();
}