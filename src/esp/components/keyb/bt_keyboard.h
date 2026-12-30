#pragma once

#include "keyboard.h"
#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace keyb {

enum class BluetoothActivity { Idle = 0, Scanning = 1, Pairing = 2 };
enum class BluetoothCommand { Scan, Pair, Unpair };

struct BluetoothDevice {
  std::string address;
  std::string name;
  int rssi = 0;
};

struct BluetoothStatus {
  bool available = false, paired = false, connected = false;
  std::string name;
  BluetoothActivity activity = BluetoothActivity::Idle;
  uint32_t passkey = 0;
  std::string message;
  std::vector<BluetoothDevice> found;
};

class BluetoothKeyboard final : public Keyboard {
public:
  explicit BluetoothKeyboard(KeyboardController &controller);
  ~BluetoothKeyboard() override;
  bool begin() override;
  void setLayout(LayoutId layout) override;
  BluetoothStatus status() const;
  void request(BluetoothCommand command, const std::string &address = {});

private:
  // Bluetooth stack types, tasks, callbacks and locks stay out of users of
  // this header. Allocated by begin(), after NVS/PSRAM initialization.
  struct Impl;
  std::unique_ptr<Impl> impl_;
  std::atomic<LayoutId> layout_{3};
};

BluetoothKeyboard &bluetoothKeyboard(); // Application-owned instance.

} // namespace keyb
