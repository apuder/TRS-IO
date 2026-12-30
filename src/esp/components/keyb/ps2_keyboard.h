#pragma once

#include "keyboard.h"
#include "fabgl.h"

namespace keyb {

class Ps2Keyboard final : public Keyboard {
public:
  explicit Ps2Keyboard(KeyboardController &controller)
      : Keyboard(controller, KeyboardId::Ps2, RepeatMode::Native) {}
  bool begin() override;
  void poll() override;
  void setLayout(LayoutId layout) override;
  void drain();
  void shutdown();

private:
  static PhysicalKeyId physicalKey(const fabgl::VirtualKeyItem &item);
  fabgl::PS2Controller controller_;
  KeyState held_;
  LayoutId layout_ = 3; // FabGL US layout.
  bool available_ = false;
};

} // namespace keyb
