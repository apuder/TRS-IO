// Host tests replace only the radio/control endpoint. Descriptor decoding,
// layout translation, keyboard adapters, routing, HTTP and matrix code are
// the production translation units.
#include "bluetooth_stub.h"
#include "keyboard_controller.h"
#include "bt_layout.h"
#include <algorithm>
#include <assert.h>
#include <initializer_list>

namespace keyb::test {
BluetoothStatus bluetooth_status;
BluetoothCommand last_command = BluetoothCommand::Scan;
std::string last_address;
unsigned requests = 0;
}

namespace keyb {
struct BluetoothKeyboard::Impl {};
static KeyboardController *test_controller;
BluetoothKeyboard::BluetoothKeyboard(KeyboardController &controller)
    : Keyboard(controller, KeyboardId::Bluetooth, RepeatMode::Synthesized)
{
  test_controller = &controller;
}
BluetoothKeyboard::~BluetoothKeyboard() = default;
bool BluetoothKeyboard::begin() { return test::bluetooth_status.available; }
void BluetoothKeyboard::setLayout(LayoutId layout) { layout_.store(layout); }
BluetoothStatus BluetoothKeyboard::status() const { return test::bluetooth_status; }
void BluetoothKeyboard::request(BluetoothCommand command, const std::string &address)
{
  ++test::requests;
  test::last_command = command;
  test::last_address = address;
}

class HidSource final : public Keyboard {
public:
  explicit HidSource(KeyboardController &controller)
      : Keyboard(controller, KeyboardId::Bluetooth, RepeatMode::Synthesized)
  {
    const uint8_t descriptor[] = {
      0x05,1,0x09,6,0xa1,1,0x85,1,0x05,7,0x19,0xe0,0x29,0xe7,
      0x75,1,0x95,8,0x81,2,0x75,8,0x95,1,0x81,1,
      0x19,0,0x29,0x65,0x75,8,0x95,6,0x81,0,0xc0
    };
    assert(reports_.add_map(0, descriptor, sizeof(descriptor)));
  }
  bool begin() override { return true; }
  void setLayout(LayoutId layout) override { mapper_.setLayout(layout); }
  void report(uint8_t modifiers, std::initializer_list<uint8_t> usages) {
    uint8_t data[8] = {modifiers};
    assert(usages.size() <= 6);
    std::copy(usages.begin(), usages.end(), data + 2);
    bt_hid::Keys keys;
    assert(reports_.decode(0, 1, data, sizeof(data), keys));
    submit({mapper_.map(keys)});
  }
private:
  bt_hid::KeyboardReports reports_;
  HidKeyMapper mapper_;
};
} // namespace keyb

void bt_report(uint8_t modifiers, std::initializer_list<uint8_t> usages)
{
  static keyb::HidSource source(*keyb::test_controller);
  source.report(modifiers, usages);
}
