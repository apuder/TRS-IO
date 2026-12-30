#include "keyb.h"
#include "keyboard_controller.h"
#include "ps2_keyboard.h"
#include "bt_keyboard.h"
#include "bt_http.h"
#include "ptrs.h"
#include "spi.h"
#include "settings.h"
#include "freertos/task.h"

namespace {
uint32_t milliseconds() { return xTaskGetTickCount() * portTICK_PERIOD_MS; }
keyb::KeyboardController controller(spi_send_keyb, milliseconds);
keyb::Ps2Keyboard ps2(controller);
keyb::BluetoothKeyboard bluetooth(controller);
keyb::BluetoothHttpApi bluetooth_http(bluetooth);

void pollKeyboards()
{
  ps2.poll();
  bluetooth.poll();
}
} // namespace

namespace keyb {
BluetoothKeyboard &bluetoothKeyboard() { return bluetooth; }
} // namespace keyb

void init_keyb() { ps2.begin(); set_keyb_layout(); }
extern "C" void init_bt(void) { bluetooth.begin(); }

void set_keyb_layout()
{
  auto layout = settings_get_keyb_layout();
  ps2.setLayout(layout);
  bluetooth.setLayout(layout);
}

void keyb_bt_keys(const uint16_t *keys, size_t count)
{
  // Compatibility for callers already supplying logical virtual-key sets.
  keyb::KeyState state;
  for (size_t i = 0; i < count; ++i) {
    if (keys[i] < fabgl::VK_LAST) state.keys[keys[i]] = keys[i];
  }
  controller.update(keyb::KeyboardId::Bluetooth, {state});
}

void keyb_begin_configuration() { controller.beginConfiguration(); }
void keyb_end_configuration() { ps2.drain(); controller.endConfiguration(); }
int keyb_read_configuration_key()
{
  pollKeyboards();
  return controller.readConfigurationKey();
}

void check_keyb()
{
  pollKeyboards();
  switch (controller.takeAction()) {
  case keyb::KeyboardAction::Reset:
    spi_ptrs_rst();
    break;
  case keyb::KeyboardAction::Configure: {
    auto mode = spi_get_config();
    if (!(mode & (PTRS_CONFIG_HIRES | PTRS_CONFIG_WIDE))) {
      configure_pocket_trs((mode & PTRS_CONFIG_80_COLS) != 0);
    }
    break;
  }
  case keyb::KeyboardAction::None:
    break;
  }
}

bool bt_handle_http(mg_connection *connection, mg_http_message *message)
{
  return bluetooth_http.handle(connection, message);
}

// https://www.esp32.com/viewtopic.php?t=25626
#include "soc/rtc_cntl_struct.h"
#include "hal/wdt_types.h"
#include "hal/rwdt_ll.h"

static void __attribute__((noreturn)) esp_rtc_reset(void)
{
    rwdt_ll_write_protect_disable(&RTCCNTL);
    rwdt_ll_disable(&RTCCNTL);
    rwdt_ll_config_stage(&RTCCNTL, WDT_STAGE0, 0, WDT_STAGE_ACTION_RESET_RTC);
    rwdt_ll_disable_stage(&RTCCNTL, WDT_STAGE1);
    rwdt_ll_disable_stage(&RTCCNTL, WDT_STAGE2);
    rwdt_ll_disable_stage(&RTCCNTL, WDT_STAGE3);
    rwdt_ll_set_sys_reset_length(&RTCCNTL, WDT_RESET_SIG_LENGTH_3_2us);
    rwdt_ll_feed(&RTCCNTL);
    rwdt_ll_enable(&RTCCNTL);
    rwdt_ll_write_protect_enable(&RTCCNTL);
    for(;;);
}

void reset_keyb()
{
  ps2.shutdown();
  esp_rtc_reset();
}
