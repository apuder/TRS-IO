#pragma once

#include "keyboard.h"

namespace keyb {

class TrsKeyboardMatrix {
public:
  using Writer = void (*)(uint8_t row, uint8_t value);
  explicit TrsKeyboardMatrix(Writer writer) : writer_(writer) {}
  void setKeys(KeyboardId source, const LogicalKeys &keys);
  void setConfigurationMode(bool active);

private:
  void sendChanges();
  Writer writer_;
  std::array<std::array<uint8_t, 8>, KeyboardCount> rows_ = {};
  std::array<uint8_t, 8> sent_ = {};
  bool configuration_mode_ = false;
};

} // namespace keyb
