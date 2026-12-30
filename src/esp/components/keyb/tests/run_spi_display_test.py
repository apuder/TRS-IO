#!/usr/bin/env python3
"""Compile real FPGA SPI code; verify redraw packets and locking with fake hardware."""
from pathlib import Path
import os
import subprocess
import tempfile

root = Path(__file__).resolve().parents[3]
with tempfile.TemporaryDirectory(prefix="trs-spi-display-") as directory:
    temp = Path(directory)

    def write(name, text):
        path = temp / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)

    write("driver/spi_master.h", r'''
#pragma once
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
using esp_err_t = int;
using spi_device_handle_t = void *;
using SemaphoreHandle_t = int *;
enum { ESP_OK = 0, SPI2_HOST = 1, SPI_DEVICE_HALFDUPLEX = 1,
       SPI_TRANS_USE_RXDATA = 1, SPI_TRANS_VARIABLE_ADDR = 2, SPI_TRANS_VARIABLE_DUMMY = 4,
       GPIO_NUM_19 = 19, GPIO_NUM_25 = 25, GPIO_NUM_26 = 26, GPIO_NUM_22 = 22 };
constexpr unsigned portMAX_DELAY = ~0u;
inline int mutex_state = 0;
inline unsigned takes = 0, gives = 0;
inline SemaphoreHandle_t xSemaphoreCreateMutex() { return &mutex_state; }
inline void xSemaphoreTake(SemaphoreHandle_t mutex, unsigned) { assert(!*mutex); ++*mutex; ++takes; }
inline void xSemaphoreGive(SemaphoreHandle_t mutex) { assert(*mutex == 1); --*mutex; ++gives; }
inline void check_error(esp_err_t error) { if (error) throw error; }
#define ESP_ERROR_CHECK(value) check_error(value)
struct spi_transaction_t {
  unsigned flags; uint16_t cmd; uint64_t addr; size_t length, rxlength; uint8_t rx_data[4];
};
struct spi_transaction_ext_t { spi_transaction_t base; unsigned address_bits, dummy_bits; };
struct spi_bus_config_t { int mosi_io_num, miso_io_num, sclk_io_num, quadwp_io_num, quadhd_io_num, max_transfer_sz; };
struct spi_device_interface_config_t {
  int address_bits, command_bits, dummy_bits, mode, duty_cycle_pos, cs_ena_posttrans, cs_ena_pretrans;
  int clock_speed_hz, spics_io_num, flags, queue_size; void *pre_cb, *post_cb;
};
esp_err_t spi_device_transmit(spi_device_handle_t, spi_transaction_t *);
esp_err_t spi_device_polling_transmit(spi_device_handle_t, spi_transaction_t *);
esp_err_t spi_bus_initialize(int, const spi_bus_config_t *, int);
esp_err_t spi_bus_add_device(int, const spi_device_interface_config_t *, spi_device_handle_t *);
''')
    write("sdkconfig.h", "#pragma once\n#define CONFIG_TRS_IO_PP 1\n")
    for name in ("driver/gpio.h", "esp_system.h", "esp_task.h", "esp_event_loop.h"):
        write(name, "#pragma once\n")
    write("esp_log.h", "#pragma once\ninline void test_log(const char *, const char *, ...) {}\n"
          "#define ESP_LOGE(...) test_log(__VA_ARGS__)\n#define ESP_LOGW(...) test_log(__VA_ARGS__)\n")
    write("test.cpp", r'''
#include "spi.h"
#include <array>
#include <stdio.h>
#include <vector>
struct Packet { unsigned command, bits; uint64_t address; bool polling; };
static std::vector<Packet> packets;
static unsigned fail_at = 0;
esp_err_t spi_bus_initialize(int, const spi_bus_config_t *, int) { return ESP_OK; }
esp_err_t spi_bus_add_device(int, const spi_device_interface_config_t *config, spi_device_handle_t *device)
{
  assert(config->command_bits == 8 && config->flags == SPI_DEVICE_HALFDUPLEX);
  *device = reinterpret_cast<void *>(1);
  return ESP_OK;
}
static esp_err_t transfer(spi_transaction_t *transaction, bool polling)
{
  assert(mutex_state == 1);
  auto *extended = reinterpret_cast<spi_transaction_ext_t *>(transaction);
  assert(transaction->length == 0 && transaction->rxlength == 0);
  packets.push_back({transaction->cmd, extended->address_bits, transaction->addr, polling});
  return fail_at && packets.size() == fail_at ? -1 : ESP_OK;
}
esp_err_t spi_device_transmit(spi_device_handle_t, spi_transaction_t *transaction) { return transfer(transaction, false); }
esp_err_t spi_device_polling_transmit(spi_device_handle_t, spi_transaction_t *transaction) { return transfer(transaction, true); }
int main()
{
  init_spi();
  for (auto test : {std::pair<unsigned, unsigned>{0x312, 770}, {0, 1024}, {0, 1920}}) {
    unsigned start = test.first, count = test.second;
    std::vector<uint8_t> data(count);
    for (unsigned i = 0; i < count; ++i) data[i] = i;
    packets.clear(); takes = gives = 0;
    spi_z80_dsp_write_range(start, data.data(), data.size());
    assert(packets.size() == count + 1 && takes == 1 && gives == 1 && mutex_state == 0);
    assert(packets[0].command == FPGA_CMD_Z80_DSP_SET_ADDR && packets[0].bits == 16);
    // The FPGA receives the address low byte first, then the high byte.
    unsigned address = ((packets[0].address >> 8) & 255) | ((packets[0].address & 255) << 8);
    assert(address == start);
    std::array<uint8_t, 2048> video = {};
    for (unsigned i = 0; i < count; ++i) {
      const auto &packet = packets[i + 1];
      assert(packet.command == FPGA_CMD_Z80_DSP_POKE && packet.bits == 8 && packet.polling);
      assert(packet.address == data[i]);
      video[address++] = packet.address;
    }
    for (unsigned i = 0; i < count; ++i) assert(video[start + i] == data[i]);
    assert(packets[0].polling);
  }
  packets.clear(); takes = gives = 0;
  spi_z80_dsp_write_range(0, nullptr, 0);
  assert(packets.empty() && takes == 0 && gives == 0);
  uint8_t values[] = {1, 2, 3};
  fail_at = 2;
  bool failed = false;
  try { spi_z80_dsp_write_range(0, values, sizeof(values)); } catch (int error) { failed = error == -1; }
  assert(failed && packets.size() == 2 && mutex_state == 0 && gives == 1);
  puts("PASS: real display SPI writes preserve packet order, address bytes, polling, one range lock and error cleanup");
}
''')
    executable = temp / "test"
    subprocess.run(["g++", "-std=gnu++17", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address,undefined", "-g", "-I" + str(temp),
                    "-I" + str(root / "main/include"), str(root / "main/spi.cpp"),
                    str(temp / "test.cpp"), "-o", str(executable)], check=True)
    subprocess.run([str(executable)], check=True, env=os.environ | {"ASAN_OPTIONS": "detect_leaks=0"})
