#pragma once

#include "fabutils.h"
#include <array>
#include <bitset>
#include <stddef.h>
#include <stdint.h>

namespace keyb {

enum class KeyboardId : uint8_t { Ps2, Bluetooth, Count };
enum class RepeatMode { Native, Synthesized };
using LayoutId = uint8_t;
using PhysicalKeyId = uint16_t;
constexpr size_t KeyboardCount = static_cast<size_t>(KeyboardId::Count);
constexpr size_t PhysicalKeyCount = 512;
constexpr PhysicalKeyId NoPhysicalKey = PhysicalKeyCount;
using LogicalKeys = std::bitset<fabgl::VK_LAST>;

struct KeyState {
  // Zero means released. A held physical key may change its translated
  // virtual key when the layout/modifiers change, without another press.
  std::array<uint16_t, PhysicalKeyCount> keys = {};
};

struct KeyUpdate {
  const KeyState &held;
  PhysicalKeyId repeated = NoPhysicalKey;
};

class KeyboardController;

class Keyboard {
public:
  virtual ~Keyboard() = default;
  virtual bool begin() = 0;
  virtual void poll() {}
  virtual void setLayout(LayoutId layout) = 0;

protected:
  Keyboard(KeyboardController &controller, KeyboardId id, RepeatMode repeat);
  void submit(const KeyUpdate &update);
  void releaseAll();

private:
  KeyboardController &controller_;
  const KeyboardId id_;
};

} // namespace keyb
