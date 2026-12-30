#include "keyb.h"
#include "fabgl.h"
#include "ptrs.h"
#include "freertos/task.h"
#include "key.h"
#include "bluetooth_stub.h"
#include <assert.h>
#include <functional>
#include <initializer_list>
#include <stdio.h>
#include <vector>

fabgl::Keyboard fabgl::fake_keyboard;
TickType_t fake_ticks = 0;
static uint8_t fpga[8] = {};
static int resets = 0, configurations = 0;
static uint8_t mode = 0;
static std::function<void()> configuration;
static bool expected_80_columns = false;
void bt_report(uint8_t modifiers, std::initializer_list<uint8_t> usages);
void testConfigurationHeldKey();

uint8_t settings_get_keyb_layout() { return 3; }
void spi_send_keyb(uint8_t index, uint8_t value) { fpga[index] = value; }
void spi_ptrs_rst() { ++resets; }
uint8_t spi_get_config() { return mode; }

void configure_pocket_trs(bool columns)
{
  assert(columns == expected_80_columns);
  ++configurations;
  keyb_begin_configuration();
  if (configuration) configuration();
  keyb_end_configuration();
}

static void bluetooth(std::initializer_list<fabgl::VirtualKey> keys)
{
  std::vector<uint16_t> values(keys.begin(), keys.end());
  keyb_bt_keys(values.data(), values.size());
}

static void ps2(fabgl::VirtualKey key, bool down)
{
  fake_keyboard.events.emplace_back(key, down);
  check_keyb();
}

static void ps2_raw(fabgl::VirtualKey key, bool down, std::initializer_list<uint8_t> scan)
{
  fabgl::VirtualKeyItem item = {};
  item.vk = key;
  item.down = down;
  size_t index = 0;
  for (auto byte : scan) item.scancode[index++] = byte;
  fake_keyboard.raw_events.push_back(item);
  check_keyb();
}

static void empty_matrix()
{
  for (auto row : fpga) assert(row == 0);
}

int main()
{
  // Bluetooth shortcuts must work without an available PS/2 keyboard.
  assert(!fake_keyboard.available);
  bluetooth({VK_LCTRL, VK_LALT, VK_DELETE});
  assert(resets == 0); // HID callback queues the action, it never runs the UI/reset.
  check_keyb();
  assert(resets == 1);
  bluetooth({VK_LCTRL, VK_LALT, VK_DELETE});
  check_keyb(); check_keyb();
  assert(resets == 1); // one reset per chord, not a reset loop
  bluetooth({});
  bluetooth({VK_RCTRL, VK_RALT, VK_KP_DELETE});
  check_keyb();
  assert(resets == 2);
  // Releasing one of two held Ctrl keys must not re-arm the chord.
  bluetooth({VK_LCTRL, VK_RCTRL, VK_RALT, VK_DELETE}); check_keyb();
  bluetooth({VK_RCTRL, VK_RALT, VK_DELETE}); check_keyb();
  assert(resets == 2);
  bluetooth({});
  empty_matrix();

  // F5 opens the configuration callback on the action task. Its entire UI
  // can be used over Bluetooth without a PS/2 device.
  configuration = [] {
    empty_matrix();
    assert(keyb_read_configuration_key() == -1); // opening F5 is not UI text
    bluetooth({VK_a});
    assert(keyb_read_configuration_key() == 'a');
    empty_matrix();
    assert(keyb_read_configuration_key() == -1);
    fake_ticks += 499;
    assert(keyb_read_configuration_key() == -1);
    ++fake_ticks;
    assert(keyb_read_configuration_key() == 'a');
    fake_ticks += 100;
    assert(keyb_read_configuration_key() == 'a');
    bluetooth({});
    fake_ticks += 1000;
    assert(keyb_read_configuration_key() == -1); // key release stops repeats
    for (auto key : {VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT, VK_RETURN, VK_BACKSPACE, VK_ESCAPE}) {
      bluetooth({key});
      int expected = key == VK_UP ? KEY_UP : key == VK_DOWN ? KEY_DOWN :
                     key == VK_LEFT ? KEY_LEFT : key == VK_RIGHT ? KEY_RIGHT :
                     key == VK_RETURN ? KEY_ENTER : key == VK_BACKSPACE ? KEY_LEFT : KEY_BREAK;
      assert(keyb_read_configuration_key() == expected);
      bluetooth({});
    }
    bluetooth({VK_LSHIFT, VK_A});
    assert(keyb_read_configuration_key() == 'A');
    bluetooth({});
    bluetooth({VK_LSHIFT, VK_EXCLAIM});
    assert(keyb_read_configuration_key() == '!');
    bluetooth({});
    bluetooth({VK_F5});
    assert(keyb_read_configuration_key() == -1); // no nested configuration
    bluetooth({});
    bluetooth({VK_ESCAPE});
    assert(keyb_read_configuration_key() == KEY_BREAK);
    empty_matrix(); // no menu keys reach the FPGA
  };
  bluetooth({VK_F5});
  assert(configurations == 0);
  check_keyb();
  assert(configurations == 1);
  empty_matrix(); // held Escape used to exit must not reach the emulated machine
  bluetooth({VK_ESCAPE}); check_keyb();
  empty_matrix();
  bluetooth({});
  bluetooth({VK_ESCAPE});
  assert(fpga[6] == 4); // released/repressed key works normally again
  bluetooth({});

  // Keep the existing video-mode restriction and 80-column argument.
  mode = PTRS_CONFIG_HIRES;
  bluetooth({VK_F5}); check_keyb(); bluetooth({});
  mode = PTRS_CONFIG_WIDE;
  bluetooth({VK_F5}); check_keyb(); bluetooth({});
  assert(configurations == 1);
  mode = PTRS_CONFIG_80_COLS;
  expected_80_columns = true;
  configuration = [] { bluetooth({}); };
  bluetooth({VK_F5}); check_keyb(); bluetooth({});
  assert(configurations == 2);

  // A held F5 must not re-open the menu after Exit.
  configuration = [] {};
  bluetooth({VK_F5}); check_keyb(); check_keyb();
  bluetooth({VK_F5}); check_keyb();
  assert(configurations == 3);
  bluetooth({});

  // Either keyboard can drive the UI, including native PS/2 typematic.
  fake_keyboard.available = true;
  configuration = [] {
    fake_keyboard.events.emplace_back(VK_UP, true);
    assert(keyb_read_configuration_key() == KEY_UP);
    fake_keyboard.events.emplace_back(VK_UP, true);
    assert(keyb_read_configuration_key() == KEY_UP);
    fake_keyboard.events.emplace_back(VK_UP, false);
    assert(keyb_read_configuration_key() == -1);
    bluetooth({VK_b});
    assert(keyb_read_configuration_key() == 'b');
    bluetooth({});
    empty_matrix();
  };
  ps2(VK_F5, true);
  ps2(VK_F5, true); // repeat after returning from the menu
  assert(configurations == 4);
  ps2(VK_F5, false);

  // Mixed-source modifier state and FPGA matrix ownership are also shared.
  ps2(VK_LCTRL, true);
  bluetooth({VK_LALT, VK_DELETE}); check_keyb();
  assert(resets == 3);
  bluetooth({}); ps2(VK_LCTRL, false);
  ps2(VK_LCTRL, true); ps2(VK_LALT, true); ps2(VK_DELETE, true);
  assert(resets == 4);
  ps2(VK_DELETE, false); ps2(VK_LALT, false); ps2(VK_LCTRL, false);
  ps2(VK_a, true);
  bluetooth({VK_a, VK_b});
  assert(fpga[0] == 6);
  bluetooth({});
  assert(fpga[0] == 2);
  ps2(VK_a, false);
  empty_matrix();

  // Returning to emulation with an unavailable PS/2 device never blocks,
  // and Bluetooth disconnect releases its modifiers/keys while in the UI.
  keyb_begin_configuration();
  bluetooth({VK_LSHIFT, VK_A});
  assert(keyb_read_configuration_key() == 'A');
  bluetooth({});
  fake_ticks += 1000;
  assert(keyb_read_configuration_key() == -1);
  fake_keyboard.available = false;
  fake_keyboard.events.emplace_back(VK_F5, false);
  keyb_end_configuration();
  empty_matrix();

  // Raw HID input traverses the actual descriptor decoder, configured
  // layout translator, shortcut router and configuration character path.
  configuration = [] {
    bt_report(0, {0x39}); // Caps Lock
    assert(keyb_read_configuration_key() == -1);
    bt_report(0, {});
    bt_report(0, {4}); // A position: Caps Lock makes it uppercase
    assert(keyb_read_configuration_key() == 'A');
    bt_report(0, {});
    bt_report(2, {4}); // Caps Lock + Shift makes it lowercase
    assert(keyb_read_configuration_key() == 'a');
    bt_report(0, {});
    bt_report(2, {0x1e}); // Shift-1
    assert(keyb_read_configuration_key() == '!');
    bt_report(0, {});
    bt_report(0, {0x52}); // Up
    assert(keyb_read_configuration_key() == KEY_UP);
    bt_report(0, {});
    bt_report(0, {0x28}); // Enter
    assert(keyb_read_configuration_key() == KEY_ENTER);
    bt_report(0, {});
    bt_report(0, {0x29}); // Escape
    assert(keyb_read_configuration_key() == KEY_BREAK);
    empty_matrix();
  };
  bt_report(0, {0x3e}); // F5
  check_keyb();
  assert(configurations == 5);
  empty_matrix();
  bt_report(0, {});
  bt_report(0x05, {0x4c}); // Ctrl-Alt-Delete
  check_keyb();
  assert(resets == 5);
  bt_report(0, {});
  empty_matrix();
  // A modifier/layout change updates a held physical key without inventing
  // another press. Repeat uses its current translation, and the exit block
  // follows physical identity even if the translated letter changes case.
  keyb_begin_configuration();
  bt_report(0, {0x39}); // Turn Caps Lock back off.
  bt_report(0, {});
  bt_report(0, {4});
  assert(keyb_read_configuration_key() == 'a');
  bt_report(2, {4});
  assert(keyb_read_configuration_key() == -1);
  fake_ticks += 500;
  assert(keyb_read_configuration_key() == 'A');
  keyb_end_configuration();
  assert(fpga[0] == 0 && fpga[7] == 1);
  bt_report(0, {4});
  empty_matrix();
  bt_report(0, {});
  bt_report(0, {4});
  assert(fpga[0] == 2);
  bt_report(0, {});
  empty_matrix();

  fake_ticks = 0xfffffff0u;
  keyb_begin_configuration();
  bluetooth({VK_c});
  assert(keyb_read_configuration_key() == 'c');
  fake_ticks += 499;
  assert(keyb_read_configuration_key() == -1);
  ++fake_ticks;
  assert(keyb_read_configuration_key() == 'c');
  bluetooth({});
  keyb_end_configuration();
  empty_matrix();

  // Physical PS/2 scan codes distinguish extended keys from keypad keys
  // and release the original key even if FabGL changes its translation.
  fake_keyboard.events.clear();
  fake_keyboard.available = true;
  ps2_raw(VK_HOME, true, {0xe0, 0x6c});
  ps2_raw(VK_KP_7, true, {0x6c});
  assert(fpga[6] == 2 && fpga[4] == 128);
  ps2_raw(VK_KP_7, false, {0xf0, 0x6c});
  assert(fpga[6] == 2 && fpga[4] == 0);
  ps2_raw(VK_HOME, false, {0xe0, 0xf0, 0x6c});
  empty_matrix();
  ps2_raw(VK_A, true, {0x1c});
  ps2_raw(VK_a, false, {0xf0, 0x1c});
  empty_matrix();

  keyb_begin_configuration();
  ps2_raw(VK_A, true, {0x1c});
  assert(keyb_read_configuration_key() == 'A');
  keyb_end_configuration();
  ps2_raw(VK_a, true, {0x1c}); // Native repeat still belongs to the blocked key.
  empty_matrix();
  ps2_raw(VK_a, false, {0xf0, 0x1c});
  ps2_raw(VK_a, true, {0x1c});
  assert(fpga[0] == 2);
  ps2_raw(VK_a, false, {0xf0, 0x1c});

  ps2_raw(VK_b, true, {0x32});
  bluetooth({VK_c});
  assert(fpga[0] == 12);
  fake_keyboard.available = false;
  check_keyb();
  assert(fpga[0] == 8); // Losing PS/2 preserves Bluetooth's held keys.
  bluetooth({});
  empty_matrix();
  testBluetoothHttp();
  testConfigurationHeldKey();
  empty_matrix();
  puts("PASS: BT/PS2 shortcuts, configuration input, repeat, video guards, exit cleanup and mixed keyboards");
}
