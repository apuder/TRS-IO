#pragma once

#include "keyboard.h"
#include "bt_hid.h"

namespace keyb {

class HidKeyMapper {
public:
  void setLayout(LayoutId layout) { layout_ = layout; }
  const KeyState &map(const bt_hid::Keys &keys);
  void resetHeldKeys();

private:
  LayoutId layout_ = 3;
  bool num_lock_ = true, caps_lock_ = false;
  bt_hid::Keys previous_;
  KeyState held_;
};

} // namespace keyb
