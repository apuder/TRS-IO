

#include <trs-lib.h>
#include "spi.h"
#include "ptrs.h"
#include "fabgl.h"
#include "keyb.h"
#include <esp_log.h>
#include "freertos/task.h"


bool is_m3()
{
  static bool init = false;
  static bool is_m1;

  if (!init) {
    int conf = spi_get_config() & PTRS_CONFIG_MODEL_MASK;
    is_m1 = conf == PTRS_CONFIG_MODEL_1;
    init = true;
  }
  return !is_m1;
}

void panic(uint8_t err)
{
  ESP_LOGE("TRS-LIB", "err: %d", err);
}

static char get_next_key()
{
  while (true) {
    int key = keyb_read_configuration_key();
    if (key >= 0) return key;
    vTaskDelay(1);
  }
}

void fpga_screen_update_range(uint8_t* from, uint8_t* to)
{
  size_t bytes = to - from;
  int ofs = from - screen.current;
  spi_z80_dsp_write_range(ofs, from, bytes);
}


static uint8_t* screen_original_content;
static uint8_t* foreground_buffer;
static uint8_t* background_buffer;

static uint8_t screen_width;
static uint8_t screen_height;

void init_trs_lib(bool is_80_cols)
{
  keyb_begin_configuration();

  screen_width = is_80_cols ? 80 : 64;
  screen_height = is_80_cols ? 24 : 16;

  screen_original_content = (uint8_t*) malloc(screen_width * screen_height);
  foreground_buffer = (uint8_t*) malloc(screen_width * screen_height);
  background_buffer = (uint8_t*) malloc(screen_width * screen_height);

  spi_z80_pause();
  spi_z80_dsp_set_addr(0);
  for (int i = 0; i < screen_width * screen_height; i++) {
    screen_original_content[i] = foreground_buffer[i] = spi_z80_dsp_peek();
  }

  set_screen(foreground_buffer, background_buffer,
             screen_width, screen_height,
             fpga_screen_update_range);
  set_keyboard_callback(get_next_key);
}

void exit_trs_lib()
{
  set_screen_to_background();
  memmove(screen.current, screen_original_content, screen_width * screen_height);
  screen_show(true);
  spi_z80_resume();
  keyb_end_configuration();
  free(screen_original_content);
  free(foreground_buffer);
  free(background_buffer);
}
