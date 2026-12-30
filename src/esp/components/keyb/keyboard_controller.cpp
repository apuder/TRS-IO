#include "keyboard_controller.h"
#include "codepages.h"
#include "key.h"

namespace keyb {

void KeyboardController::registerDevice(KeyboardId source, RepeatMode repeat)
{
  std::lock_guard<std::mutex> lock(mutex_);
  devices_[static_cast<size_t>(source)].repeat = repeat;
}

bool KeyboardController::isModifier(uint16_t key)
{
  return key >= fabgl::VK_LSHIFT && key <= fabgl::VK_RGUI;
}

bool KeyboardController::isDown(fabgl::VirtualKey key) const
{
  for (const auto &device : devices_) {
    if (device.logical[key]) return true;
  }
  return false;
}

void KeyboardController::render(KeyboardId source)
{
  const auto &device = devices_[static_cast<size_t>(source)];
  LogicalKeys keys;
  for (size_t id = 0; id < PhysicalKeyCount; ++id) {
    if (device.held.keys[id] && !device.blocked[id]) keys.set(device.held.keys[id]);
  }
  matrix_.setKeys(source, keys);
}

int KeyboardController::configurationChar(const DeviceState &source, PhysicalKeyId key) const
{
  auto vk = static_cast<fabgl::VirtualKey>(source.held.keys[key]);
  switch (vk) {
  case fabgl::VK_ESCAPE:
  case fabgl::VK_BREAK: return KEY_BREAK;
  case fabgl::VK_UP:
  case fabgl::VK_KP_UP: return KEY_UP;
  case fabgl::VK_DOWN:
  case fabgl::VK_KP_DOWN: return KEY_DOWN;
  case fabgl::VK_LEFT:
  case fabgl::VK_KP_LEFT: return KEY_LEFT;
  case fabgl::VK_RIGHT:
  case fabgl::VK_KP_RIGHT: return KEY_RIGHT;
  default: break;
  }
  fabgl::VirtualKeyItem item = {};
  item.vk = vk;
  item.down = true;
  item.CTRL = source.logical[fabgl::VK_LCTRL] || source.logical[fabgl::VK_RCTRL];
  item.SHIFT = source.logical[fabgl::VK_LSHIFT] || source.logical[fabgl::VK_RSHIFT];
  item.LALT = source.logical[fabgl::VK_LALT];
  item.RALT = source.logical[fabgl::VK_RALT];
  return fabgl::virtualKeyToASCII(item, &fabgl::CodePage437);
}

void KeyboardController::update(KeyboardId source, const KeyUpdate &update)
{
  std::lock_guard<std::mutex> lock(mutex_);
  auto &device = devices_[static_cast<size_t>(source)];
  std::bitset<PhysicalKeyCount> pressed;
  device.logical.reset();
  for (size_t id = 0; id < PhysicalKeyCount; ++id) {
    uint16_t key = update.held.keys[id];
    if (key >= fabgl::VK_LAST) key = fabgl::VK_NONE;
    pressed[id] = key && !device.held.keys[id];
    device.held.keys[id] = key;
    if (key) device.logical.set(key);
    else device.blocked.reset(id);
  }

  bool chord = (isDown(fabgl::VK_LCTRL) || isDown(fabgl::VK_RCTRL)) &&
               (isDown(fabgl::VK_LALT) || isDown(fabgl::VK_RALT)) &&
               (isDown(fabgl::VK_DELETE) || isDown(fabgl::VK_KP_DELETE));
  if (mode_ == Mode::Emulation) {
    if (chord && !reset_chord_) pending_ = KeyboardAction::Reset;
    if (pending_ != KeyboardAction::Reset) {
      for (size_t id = 0; id < PhysicalKeyCount; ++id) {
        if (pressed[id] && !device.blocked[id] && device.held.keys[id] == fabgl::VK_F5) {
          pending_ = KeyboardAction::Configure;
        }
      }
    }
  }
  reset_chord_ = chord;

  if (repeat_.active && !devices_[static_cast<size_t>(repeat_.source)].held.keys[repeat_.key]) {
    repeat_.active = false;
  }
  if (mode_ == Mode::Configuration) {
    for (size_t id = 0; id < PhysicalKeyCount; ++id) {
      if (!device.held.keys[id] || device.blocked[id] || (!pressed[id] && id != update.repeated)) continue;
      int ch = configurationChar(device, id);
      if (ch < 0) continue;
      if (count_ < characters_.size()) characters_[(head_ + count_++) % characters_.size()] = ch;
      repeat_ = {device.repeat == RepeatMode::Synthesized, source, static_cast<PhysicalKeyId>(id), clock_() + 500};
    }
  }
  render(source);
}

KeyboardAction KeyboardController::takeAction()
{
  std::lock_guard<std::mutex> lock(mutex_);
  auto action = pending_;
  pending_ = KeyboardAction::None;
  return action;
}

void KeyboardController::clearConfigurationInput()
{
  pending_ = KeyboardAction::None;
  head_ = count_ = 0;
  repeat_.active = false;
}

void KeyboardController::beginConfiguration()
{
  std::lock_guard<std::mutex> lock(mutex_);
  mode_ = Mode::Configuration;
  clearConfigurationInput();
  matrix_.setConfigurationMode(true);
}

void KeyboardController::endConfiguration()
{
  std::lock_guard<std::mutex> lock(mutex_);
  clearConfigurationInput();
  for (size_t source = 0; source < KeyboardCount; ++source) {
    auto &device = devices_[source];
    for (size_t id = 0; id < PhysicalKeyCount; ++id) {
      uint16_t key = device.held.keys[id];
      device.blocked[id] = key && !isModifier(key);
    }
    render(static_cast<KeyboardId>(source));
  }
  mode_ = Mode::Emulation;
  matrix_.setConfigurationMode(false);
}

int KeyboardController::readConfigurationKey()
{
  std::lock_guard<std::mutex> lock(mutex_);
  if (mode_ != Mode::Configuration) return -1;
  if (count_) {
    int ch = characters_[head_];
    head_ = (head_ + 1) % characters_.size();
    --count_;
    return ch;
  }
  if (repeat_.active && static_cast<int32_t>(clock_() - repeat_.at) >= 0) {
    repeat_.at = clock_() + 100;
    return configurationChar(devices_[static_cast<size_t>(repeat_.source)], repeat_.key);
  }
  return -1;
}

} // namespace keyb
