#include "keyboard.h"
#include "keyboard_controller.h"

namespace keyb {

Keyboard::Keyboard(KeyboardController &controller, KeyboardId id, RepeatMode repeat)
    : controller_(controller), id_(id)
{
  controller_.registerDevice(id_, repeat);
}

void Keyboard::submit(const KeyUpdate &update)
{
  controller_.update(id_, update);
}

void Keyboard::releaseAll()
{
  static const KeyState released;
  submit({released});
}

} // namespace keyb
