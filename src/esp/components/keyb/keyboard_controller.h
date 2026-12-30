#pragma once

#include "keyboard.h"
#include "trs_keyboard_matrix.h"
#include <mutex>

namespace keyb {

enum class KeyboardAction { None, Reset, Configure };

class KeyboardController {
public:
  using Clock = uint32_t (*)(); // Monotonic milliseconds; wraparound is supported.
  KeyboardController(TrsKeyboardMatrix::Writer writer, Clock clock)
      : matrix_(writer), clock_(clock) {}

  void registerDevice(KeyboardId source, RepeatMode repeat);
  void update(KeyboardId source, const KeyUpdate &update);
  KeyboardAction takeAction();
  void beginConfiguration();
  void endConfiguration();
  int readConfigurationKey(); // Nonblocking: a TRS-LIB character, or -1.

private:
  enum class Mode { Emulation, Configuration };
  struct DeviceState {
    KeyState held;
    LogicalKeys logical;
    std::bitset<PhysicalKeyCount> blocked;
    RepeatMode repeat = RepeatMode::Native;
  };
  struct Repeat {
    bool active = false;
    KeyboardId source = KeyboardId::Ps2;
    PhysicalKeyId key = NoPhysicalKey;
    uint32_t at = 0;
  };

  // Helpers are called under mutex_. No device or application callbacks are
  // made here; the matrix writer must not call back into the controller.
  bool isDown(fabgl::VirtualKey key) const;
  int configurationChar(const DeviceState &source, PhysicalKeyId key) const;
  void render(KeyboardId source);
  void clearConfigurationInput();
  static bool isModifier(uint16_t key);

  std::mutex mutex_;
  std::array<DeviceState, KeyboardCount> devices_;
  TrsKeyboardMatrix matrix_;
  Clock clock_;
  Mode mode_ = Mode::Emulation;
  KeyboardAction pending_ = KeyboardAction::None;
  bool reset_chord_ = false;
  std::array<uint8_t, 64> characters_ = {};
  size_t head_ = 0, count_ = 0;
  Repeat repeat_;
};

} // namespace keyb
