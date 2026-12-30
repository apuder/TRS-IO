// Exercise the real configuration keyboard callback, menu, screen renderer
// and FPGA screen writes. Only the hardware and event arrival are faked.
#include "fabgl.h"
#include "keyb.h"
#include "ptrs.h"
#include "trs-lib.h"
#include "freertos/task.h"
#include <array>
#include <assert.h>
#include <functional>
#include <initializer_list>
#include <stdio.h>

void bt_report(uint8_t modifiers, std::initializer_list<uint8_t> usages);

namespace {
std::array<uint8_t, 80 * 24> video;
uint16_t video_address = 0;
unsigned video_writes = 0;
bool paused = false;
std::function<void()> next_input;
}

void test_delay(uint32_t ticks)
{
  assert(next_input && ticks > 0);
  fake_ticks += ticks;
  next_input();
}

void spi_z80_pause() { assert(!paused); paused = true; }
void spi_z80_resume() { assert(paused); paused = false; }
void spi_z80_dsp_set_addr(uint16_t address)
{
  assert(address < video.size());
  video_address = address;
}
uint8_t spi_z80_dsp_peek()
{
  assert(paused && video_address < video.size());
  return video[video_address++];
}
void spi_z80_dsp_poke(uint8_t value)
{
  assert(paused && video_address < video.size());
  video[video_address++] = value;
  ++video_writes;
}

void spi_z80_dsp_write_range(uint16_t address, const uint8_t *data, size_t count)
{
  spi_z80_dsp_set_addr(address);
  for (size_t i = 0; i < count; ++i) spi_z80_dsp_poke(data[i]);
}

void testConfigurationHeldKey()
{
  for (bool bluetooth : {false, true}) {
    for (bool wide : {false, true}) {
      fake_keyboard.available = !bluetooth;
      assert(fake_keyboard.events.empty() && fake_keyboard.raw_events.empty());
      video.fill(' ');
      init_trs_lib(wide);
      menu_item_t items[] = {{0, "FIRST"}, {1, "SECOND"}, {-1, nullptr}};
      menu_t test_menu = {};
      test_menu.title = "TIMING";
      test_menu.items = items;
      unsigned stage = 0, writes_before = 0;
      uint32_t pressed_at = 0;
      auto initial_video = video;
      next_input = [&] {
        if (stage++ == 0) {
          initial_video = video;
          writes_before = video_writes;
          pressed_at = fake_ticks;
          if (bluetooth) bt_report(0, {0x51}); // Hold Down.
          else fake_keyboard.events.emplace_back(fabgl::VK_DOWN, true);
        } else {
          // The real UI must navigate and send video updates before any
          // key-up event or the 500 ms held-key repeat deadline.
          assert(stage == 2);
          assert(test_menu.list.sel == 1);
          assert(video != initial_video && video_writes > writes_before);
          assert(fake_ticks - pressed_at < 500);
          if (bluetooth) bt_report(0, {0x51, 0x29}); // Escape while Down stays held.
          else fake_keyboard.events.emplace_back(fabgl::VK_ESCAPE, true);
        }
      };
      assert(menu(&test_menu, false, true) == MENU_ABORT);
      assert(stage == 2);
      next_input = {};
      // Release only after the UI has updated and returned.
      if (bluetooth) bt_report(0, {});
      else {
        fake_keyboard.events.emplace_back(fabgl::VK_DOWN, false);
        fake_keyboard.events.emplace_back(fabgl::VK_ESCAPE, false);
      }
      exit_trs_lib();
      assert(!paused);
      fake_keyboard.available = false;
      check_keyb();
    }
  }
  puts("PASS: real 64/80-column configuration menu redraws on BT/PS2 key-down before key-up");
}
