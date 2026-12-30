#include "ps2_keyboard.h"
#include "esp_log.h"

namespace keyb {

bool Ps2Keyboard::begin()
{
  controller_.begin(fabgl::PS2Preset::KeyboardPort0, fabgl::KbdMode::CreateVirtualKeysQueue);
  setLayout(layout_);
  auto *keyboard = controller_.keyboard();
  return keyboard && keyboard->isKeyboardAvailable();
}

void Ps2Keyboard::setLayout(LayoutId layout)
{
  layout_ = layout < fabgl::SupportedLayouts::count() ? layout : 3;
  auto *keyboard = controller_.keyboard();
  if (keyboard && keyboard->isKeyboardAvailable()) {
    keyboard->setLayout(fabgl::SupportedLayouts::layouts()[layout_]);
    ESP_LOGI("KEYB", "Keyboard layout %s", fabgl::SupportedLayouts::names()[layout_]);
  }
}

PhysicalKeyId Ps2Keyboard::physicalKey(const fabgl::VirtualKeyItem &item)
{
  if (!item.scancode[0]) return static_cast<PhysicalKeyId>(item.vk); // Injected events.
  if (item.scancode[0] == 0xe1) return PhysicalKeyCount - 1; // Pause sequence.
  bool extended = item.scancode[0] == 0xe0;
  for (uint8_t byte : item.scancode) {
    if (!byte) break;
    if (byte != 0xe0 && byte != 0xf0) return byte | (extended ? 0x100 : 0);
  }
  return NoPhysicalKey;
}

void Ps2Keyboard::poll()
{
  auto *keyboard = controller_.keyboard();
  if (!keyboard || !keyboard->isKeyboardAvailable()) {
    if (available_) {
      held_ = KeyState{};
      releaseAll();
    }
    available_ = false;
    return;
  }
  available_ = true;
  if (!keyboard->virtualKeyAvailable()) return;
  fabgl::VirtualKeyItem item = {};
  if (!keyboard->getNextVirtualKey(&item, 0) || item.vk <= fabgl::VK_NONE || item.vk >= fabgl::VK_LAST) return;
  auto id = physicalKey(item);
  if (id == NoPhysicalKey) return;
  bool repeat = item.down && held_.keys[id];
  held_.keys[id] = item.down ? item.vk : fabgl::VK_NONE;
  submit({held_, repeat ? id : NoPhysicalKey});
}

void Ps2Keyboard::drain()
{
  auto *keyboard = controller_.keyboard();
  while (keyboard && keyboard->isKeyboardAvailable() && keyboard->virtualKeyAvailable()) poll();
}

void Ps2Keyboard::shutdown()
{
  controller_.end();
  held_ = KeyState{};
  releaseAll();
}

} // namespace keyb
