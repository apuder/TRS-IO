
#include "sdkconfig.h"
#include "io.h"
#include "led.h"
#include "button.h"
#include "wifi.h"
#include "http.h"
#include "ota.h"
#include "settings.h"
#include "event.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_flash.h"
#include "esp_psram.h"
#include "esp_ota_ops.h"
#include "esp_efuse.h"
#include "esp_efuse_table.h"
#include "trs-io.h"
#include "trs-fs.h"
#include "spi.h"
#include "keyb.h"
#include "ptrs.h"
#include "xflash.h"
#include "spiffs.h"
#include "logbuf.h"
#include "esp_partition.h"

#include "esp_idf_version.h"

#if ESP_IDF_VERSION < ESP_IDF_VERSION_VAL(6, 0, 0)
#error Please use ESP-IDF version 6.0 or later (the master branch of TRS-IO is for 4.4.7)
#endif

#define TAG "TRS-IO"

#ifdef CONFIG_TRS_IO_MODEL_1
#define CONFIG "TRS-IO (Model 1)"
#endif
#ifdef CONFIG_TRS_IO_MODEL_3
#define CONFIG "TRS-IO (Model III)"
#endif
#ifdef CONFIG_TRS_IO_PP
#ifdef CONFIG_MINI_TRS
#define CONFIG "MiniTRS"
#else
#define CONFIG "TRS-IO++"
#endif
#endif

extern const char* GIT_REV;
extern const char* GIT_BRANCH;


static void check()
{
#ifdef CONFIG_TRS_IO_PP  
  bool force = esp_efuse_read_field_bit(ESP_EFUSE_SDIO_FORCE);
  bool reg   = esp_efuse_read_field_bit(ESP_EFUSE_XPD_SDIO_REG);
  bool tieh  = esp_efuse_read_field_bit(ESP_EFUSE_SDIO_TIEH);

  ESP_LOGI(TAG, "Checking hardware configuration...");

  if (force && reg && tieh) {
    ESP_LOGI(TAG, "Flash regulator forced to 3.3V");
  } else {
    ESP_LOGE(TAG, "Flash regulator NOT forced to 3.3V");
  }

  uint32_t flash_bytes = 0;
  esp_flash_get_size(NULL, &flash_bytes);
  size_t flash_size = flash_bytes / (1024 * 1024);
  size_t psram_size = esp_psram_get_size() / (1024 * 1024);

  if (flash_size == 16) {
    ESP_LOGI(TAG, "Found 16MB flash size");
  } else {
    ESP_LOGE(TAG, "Flash size needs to be configured to 16MB. Found %dMB", flash_size);
  }
  if (psram_size == 8) {
    ESP_LOGI(TAG, "Found 8MB of PSRAM");
  } else {
    ESP_LOGE(TAG, "Need 8MB of PSRAM. Found %dMB", psram_size);
  }

  const esp_partition_t* running = esp_ota_get_running_partition();
  esp_ota_img_states_t ota_state;
  if (esp_ota_get_state_partition(running, &ota_state) == ESP_OK) {
      if (ota_state == ESP_OTA_IMG_PENDING_VERIFY) {
#ifdef CONFIG_TRS_IO_TRIAL_BOOT
        ESP_LOGW(TAG, "Trial boot: NOT marking this OTA image valid; the next reset of any kind returns to the previous firmware");
#else
        // Assume everything is peachy just because we made it here
        ESP_LOGI(TAG, "Marking OTA update as valid");
        esp_ota_mark_app_valid_cancel_rollback();
#endif
      }
  }
  ESP_LOGI(TAG, "Running partition: %s", running->label);
#endif

  // Dump the partition table actually on the device; it may differ from the
  // CSV in the repo if the device was last flashed from another branch.
  esp_partition_iterator_t it = esp_partition_find(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, NULL);
  for (; it != NULL; it = esp_partition_next(it)) {
    const esp_partition_t* p = esp_partition_get(it);
    ESP_LOGI(TAG, "Partition %-8s type %d subtype 0x%02x offset 0x%06lx size 0x%06lx",
             p->label, p->type, p->subtype, (unsigned long) p->address, (unsigned long) p->size);
  }
  esp_partition_iterator_release(it);
}

extern "C" {

void app_main(void)
{
  // First, so that everything below ends up in the web-accessible log.
  init_logbuf();

  ESP_LOGI(TAG, "TRS-IO branch=%s, rev=%s", GIT_BRANCH, GIT_REV);
  ESP_LOGI(TAG, "Configured for %s", CONFIG);

  // Silence "spi_master: device5 locked the bus" debug messages when
  // accessing the SD card.
  esp_log_level_set("spi_master", ESP_LOG_INFO);
  // Same for the debug messages of every select(), which ESP-IDF 6 prints
  // despite CONFIG_VFS_SUPPRESS_SELECT_DEBUG_OUTPUT. libsmb2 polls for each
  // SMB request, and printing them makes SMB access slow.
  esp_log_level_set("vfs_calls", ESP_LOG_INFO);
  // ESP-IDF logs every event dispatch at DEBUG, including each Bluetooth
  // keyboard input report. Keep event-loop info, warnings and errors.
  esp_log_level_set("event", ESP_LOG_INFO);

  check();

  init_events();
  init_trs_io();
  init_button();
  init_settings();
  init_spi();
  init_led();
  init_trs_fs_posix();
  init_spiffs();
#ifdef CONFIG_TRS_IO_PP
#ifdef CONFIG_MINI_TRS
  // For MiniTRS, wait 6 seconds to keep the splash screen
  vTaskDelay(6000 / portTICK_PERIOD_MS);
#else
  init_keyb();
#endif
#endif
  init_fpga();
  init_wifi();
  init_io();
  init_bt();
  init_http();

  vTaskDelete(NULL);
}

} // extern "C"
