#include "bt_layout.h"
#include "kbdlayouts.h"

namespace keyb {
namespace {
// USB HID usages map to PS/2 positions so both devices use FabGL layouts.
constexpr uint16_t scancodes[] = {
  0, 0, 0, 0,
  0x1c,0x32,0x21,0x23,0x24,0x2b,0x34,0x33,0x43,0x3b,0x42,0x4b,0x3a,
  0x31,0x44,0x4d,0x15,0x2d,0x1b,0x2c,0x3c,0x2a,0x1d,0x22,0x35,0x1a,
  0x16,0x1e,0x26,0x25,0x2e,0x36,0x3d,0x3e,0x46,0x45,
  0x5a,0x76,0x66,0x0d,0x29,0x4e,0x55,0x54,0x5b,0x5d,0x5d,0x4c,0x52,
  0x0e,0x41,0x49,0x4a,0x58,
  0x05,0x06,0x04,0x0c,0x03,0x0b,0x83,0x0a,0x01,0x09,0x78,0x07,
  0,0x7e,0,0x170,0x16c,0x17d,0x171,0x169,0x17a,0x174,0x16b,0x172,0x175,
  0x77,0x14a,0x7c,0x7b,0x79,0x15a,0x69,0x72,0x7a,0x6b,0x73,0x74,
  0x6c,0x75,0x7d,0x70,0x71,0x61,0x12f
};

fabgl::VirtualKey layoutKey(uint16_t code, const fabgl::KeyboardLayout *layout)
{
  for (; layout; layout = layout->inherited) {
    const auto *defs = code & 0x100 ? layout->exScancodeToVK : layout->scancodeToVK;
    size_t count = code & 0x100 ? 22 : 86;
    for (size_t i = 0; i < count && defs[i].scancode; ++i) {
      if (defs[i].scancode == (code & 0xff)) return defs[i].virtualKey;
    }
  }
  return fabgl::VK_NONE;
}

fabgl::VirtualKey alternateKey(fabgl::VirtualKey key, uint8_t modifiers,
                               const fabgl::KeyboardLayout *layout)
{
  for (; layout; layout = layout->inherited) {
    for (const auto &alt : layout->alternateVK) {
      if (alt.reqVirtualKey == fabgl::VK_NONE) break;
      if (alt.reqVirtualKey == key && alt.ctrl == bool(modifiers & 0x11) &&
          alt.lalt == bool(modifiers & 0x04) && alt.ralt == bool(modifiers & 0x40) &&
          alt.shift == bool(modifiers & 0x22)) return alt.virtualKey;
    }
  }
  return key;
}

} // namespace

const KeyState &HidKeyMapper::map(const bt_hid::Keys &decoded)
{
  if (decoded.down[0x53] && !previous_.down[0x53]) num_lock_ = !num_lock_;
  if (decoded.down[0x39] && !previous_.down[0x39]) caps_lock_ = !caps_lock_;
  previous_ = decoded;

  held_.keys.fill(0);
  const fabgl::VirtualKey modifier_keys[] = {
    fabgl::VK_LCTRL, fabgl::VK_LSHIFT, fabgl::VK_LALT, fabgl::VK_LGUI,
    fabgl::VK_RCTRL, fabgl::VK_RSHIFT, fabgl::VK_RALT, fabgl::VK_RGUI
  };
  for (unsigned i = 0; i < 8; ++i) {
    if (decoded.modifiers & (1 << i)) held_.keys[0xe0 + i] = modifier_keys[i];
  }
  LayoutId layout_index = layout_;
  const auto *layout = layout_index < fabgl::SupportedLayouts::LAYOUTSCOUNT ?
      fabgl::SupportedLayouts::layouts()[layout_index] : &fabgl::USLayout;
  for (size_t usage = 0; usage < sizeof(scancodes) / sizeof(scancodes[0]); ++usage) {
    if (!decoded.down[usage] || !scancodes[usage]) continue;
    auto key = layoutKey(scancodes[usage], layout);
    if (num_lock_ && !(decoded.modifiers & 0x22)) {
      static const fabgl::VirtualKey keypad[] = {
        fabgl::VK_KP_1, fabgl::VK_KP_2, fabgl::VK_KP_3, fabgl::VK_KP_4,
        fabgl::VK_KP_5, fabgl::VK_KP_6, fabgl::VK_KP_7, fabgl::VK_KP_8,
        fabgl::VK_KP_9, fabgl::VK_KP_0, fabgl::VK_KP_PERIOD
      };
      if (usage >= 0x59 && usage <= 0x63) key = keypad[usage - 0x59];
    }
    key = alternateKey(key, decoded.modifiers, layout);
    if (caps_lock_) {
      if (key >= fabgl::VK_a && key <= fabgl::VK_z) {
        key = static_cast<fabgl::VirtualKey>(key - fabgl::VK_a + fabgl::VK_A);
      } else if (key >= fabgl::VK_A && key <= fabgl::VK_Z) {
        key = static_cast<fabgl::VirtualKey>(key - fabgl::VK_A + fabgl::VK_a);
      }
    }
    held_.keys[usage] = key;
  }
  return held_;
}

void HidKeyMapper::resetHeldKeys()
{
  previous_ = bt_hid::Keys{};
  held_ = KeyState{};
}

} // namespace keyb
