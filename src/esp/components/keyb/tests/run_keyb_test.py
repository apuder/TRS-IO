#!/usr/bin/env python3
"""Run the real keyboard router and FabGL ASCII conversion with fake hardware."""
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

root = Path(__file__).resolve().parents[3]
fabgl = root / "components/FabGL/src"
types = (fabgl / "fabutils.h").read_text()


def declaration(marker):
    start = types.index(marker)
    return types[start:types.index("\n};", start) + 3]


with tempfile.TemporaryDirectory(prefix="trs-keyb-test-") as directory:
    temp = Path(directory)

    def write(name, text):
        target = temp / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(text)

    # Use production enum values, layouts and ASCII conversion. Compile the
    # production keyboard classes directly; replace only hardware endpoints.
    constants = "\n".join(re.findall(r"^#define ASCII_.*$", types, re.M))
    write("fabutils.h", "#pragma once\n#include <stdint.h>\nnamespace fabgl {\n" +
          declaration("enum VirtualKey {") + "\n" +
          declaration("struct VirtualKeyItem {") + "\n}\n" + constants)
    for name in ("codepages.cpp", "codepages.h"):
        shutil.copyfile(fabgl / name, temp / name)
    for name in ("kbdlayouts.cpp", "kbdlayouts.h"):
        shutil.copyfile(fabgl / "devdrivers" / name, temp / name)
    write("fabgl.h", r'''
#pragma once
#include "codepages.h"
#include "kbdlayouts.h"
#include <deque>
#include <utility>
namespace fabgl {
struct Keyboard {
  bool available = false;
  std::deque<std::pair<VirtualKey, bool>> events;
  std::deque<VirtualKeyItem> raw_events;
  bool isKeyboardAvailable() { return available; }
  int virtualKeyAvailable() { return events.size() + raw_events.size(); }
  VirtualKey getNextVirtualKey(bool *down, int = -1) {
    auto item = events.front(); events.pop_front(); *down = item.second; return item.first;
  }
  bool getNextVirtualKey(VirtualKeyItem *item, int = -1) {
    if (!raw_events.empty()) {
      *item = raw_events.front(); raw_events.pop_front(); return true;
    }
    if (events.empty()) return false;
    auto event = events.front(); events.pop_front();
    *item = {}; item->vk = event.first; item->down = event.second;
    return true;
  }
  void setLayout(const void *) {}
};
extern Keyboard fake_keyboard;
enum class PS2Preset { KeyboardPort0 };
enum class KbdMode { CreateVirtualKeysQueue };
struct PS2Controller {
  Keyboard *keyboard() { return &fake_keyboard; }
  void begin(PS2Preset, KbdMode) { fake_keyboard.available = true; }
  void end() {}
};
}
using namespace fabgl;
''')
    write("spi.h", "#pragma once\n#include <stdint.h>\n"
          "void spi_send_keyb(uint8_t, uint8_t);\n"
          "void spi_ptrs_rst();\nuint8_t spi_get_config();\n")
    with (temp / "spi.h").open("a") as header:
        header.write("void spi_z80_pause();\nvoid spi_z80_resume();\n"
                     "void spi_z80_dsp_set_addr(uint16_t);\n"
                     "void spi_z80_dsp_write_range(uint16_t, const uint8_t *, size_t);\n"
                     "void spi_z80_dsp_poke(uint8_t);\nuint8_t spi_z80_dsp_peek();\n")
    write("settings.h", "#pragma once\n#include <stdint.h>\nuint8_t settings_get_keyb_layout();\n")
    write("esp_log.h", "#pragma once\ninline void test_log(const char *, const char *, ...) {}\n"
          "#define ESP_LOGI(tag, ...) test_log(tag, __VA_ARGS__)\n"
          "#define ESP_LOGE(tag, ...) test_log(tag, __VA_ARGS__)\n"
          "#define ESP_LOGW(tag, ...) test_log(tag, __VA_ARGS__)\n")
    write("freertos/task.h", "#pragma once\n#include <stdint.h>\n"
          "using TickType_t = uint32_t;\nextern TickType_t fake_ticks;\n"
          "inline TickType_t xTaskGetTickCount() { return fake_ticks; }\n"
          "void test_delay(uint32_t);\ninline void vTaskDelay(TickType_t ticks) { test_delay(ticks); }\n"
          "#define pdMS_TO_TICKS(ms) (ms)\n#define portTICK_PERIOD_MS 1\n")
    write("soc/rtc_cntl_struct.h", "#pragma once\ninline int RTCCNTL;\n")
    write("hal/wdt_types.h", "#pragma once\n"
          "enum { WDT_STAGE0, WDT_STAGE1, WDT_STAGE2, WDT_STAGE3, "
          "WDT_STAGE_ACTION_RESET_RTC, WDT_RESET_SIG_LENGTH_3_2us };\n")
    write("hal/rwdt_ll.h", "#pragma once\n" + "\n".join(
        "inline void rwdt_ll_" + name + "(...) {}" for name in (
            "write_protect_disable", "disable", "config_stage", "disable_stage",
            "set_sys_reset_length", "feed", "enable", "write_protect_enable")))
    write("sdkconfig.h", "#pragma once\n#define CONFIG_TRS_IO_PP 1\n"
          "#define CONFIG_BT_HID_HOST_ENABLED 1\n#define CONFIG_BT_BLE_ENABLED 1\n")
    write("mongoose.h", r'''
#pragma once
#include <string>
struct mg_str { const char *buf; size_t len; };
struct mg_str mg_str(const char *);
struct mg_connection { int code = 0; std::string headers, body; };
struct mg_http_message { struct mg_str uri, method, body; };
bool mg_match(struct mg_str, struct mg_str, void *);
int mg_strcasecmp(struct mg_str, struct mg_str);
void mg_http_reply(mg_connection *, int, const char *, const char *, ...);
''')
    executable = temp / "keyb_test"
    sources = ["keyb.cpp", "keyboard.cpp", "keyboard_controller.cpp", "trs_keyboard_matrix.cpp",
               "ps2_keyboard.cpp", "bt_hid.cpp", "bt_layout.cpp", "bt_http.cpp"]
    tests = ["keyb_test.cpp", "bluetooth_stub.cpp", "bt_http_test.cpp", "ui_timing_test.cpp"]
    ui_objects = []
    for name in ("font", "header", "key", "list", "menu", "screen", "window"):
        target = temp / (name + ".o")
        subprocess.run(["gcc", "-std=gnu11", "-DESP_PLATFORM", "-g", "-fsanitize=address,undefined",
                        "-Wno-discarded-qualifiers",
                        "-I" + str(root / "components/TRS-LIB/lib/include"),
                        "-c", str(root / "components/TRS-LIB/lib" / (name + ".c")),
                        "-o", str(target)], check=True)
        ui_objects.append(str(target))
    command = ["g++", "-std=gnu++17", "-DESP_PLATFORM", "-Wall", "-Wextra", "-Werror", "-pthread",
               "-Wno-sign-compare", "-fsanitize=address,undefined", "-g",
               "-I" + str(temp), "-I" + str(root / "components/keyb/include"),
               "-I" + str(root / "components/ptrs/include"),
               "-I" + str(root / "components/TRS-LIB/lib/include"),
               "-I" + str(root / "components/trs-io/include"),
               "-I" + str(root / "components/keyb"),
               *[str(root / "components/keyb" / name) for name in sources],
               *[str(Path(__file__).with_name(name)) for name in tests],
               str(root / "components/ptrs/init.cpp"), *ui_objects,
               str(root / "components/trs-io/cJSON.cpp"),
               str(temp / "codepages.cpp"), str(temp / "kbdlayouts.cpp"),
               "-o", str(executable)]
    subprocess.run(command, check=True)
    subprocess.run([str(executable)], check=True,
                   env=os.environ | {"ASAN_OPTIONS": "detect_leaks=0"})
