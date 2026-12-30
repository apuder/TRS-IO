#include "trs_keyboard_matrix.h"

namespace keyb {
namespace {
enum class Shift { None, Add, Remove };
struct TrsKey {
  uint8_t row = 0, mask = 0;
  Shift shift = Shift::None;
};

// Model 4 matrix rows: @..G, H..O, P..W, X..Z, 0..7, 8..punctuation,
// Enter/Clear/Break/arrows/Space, and Shift/Ctrl/Caps/F1..F3.
// Unsupported keys remain zero. Named assignments survive FabGL enum additions.
constexpr auto makeKeymap()
{
  std::array<TrsKey, fabgl::VK_LAST> keys{};
  for (int i = 0; i < 26; ++i) {
    TrsKey key{static_cast<uint8_t>((i + 1) / 8), static_cast<uint8_t>(1u << ((i + 1) % 8)), Shift::None};
    keys[fabgl::VK_a + i] = keys[fabgl::VK_A + i] = key;
  }
  for (int i = 0; i < 10; ++i) {
    TrsKey key{static_cast<uint8_t>(i < 8 ? 4 : 5), static_cast<uint8_t>(1u << (i % 8)), Shift::None};
    keys[fabgl::VK_0 + i] = keys[fabgl::VK_KP_0 + i] = key;
  }
  keys[fabgl::VK_SPACE] = {6, 128, Shift::None};
  keys[fabgl::VK_QUOTE] = {4, 128, Shift::Add};
  keys[fabgl::VK_QUOTEDBL] = {4, 4, Shift::None};
  keys[fabgl::VK_EQUALS] = {5, 32, Shift::Add};
  keys[fabgl::VK_MINUS] = {5, 32, Shift::None};
  keys[fabgl::VK_KP_MINUS] = {5, 32, Shift::Remove};
  keys[fabgl::VK_PLUS] = {5, 8, Shift::None};
  keys[fabgl::VK_KP_PLUS] = {5, 8, Shift::Add};
  keys[fabgl::VK_KP_MULTIPLY] = {5, 4, Shift::Add};
  keys[fabgl::VK_ASTERISK] = {5, 4, Shift::None};
  keys[fabgl::VK_BACKSLASH] = {6, 2, Shift::None};
  keys[fabgl::VK_KP_DIVIDE] = {5, 128, Shift::Remove};
  keys[fabgl::VK_SLASH] = {5, 128, Shift::None};
  keys[fabgl::VK_KP_PERIOD] = {5, 64, Shift::Remove};
  keys[fabgl::VK_PERIOD] = {5, 64, Shift::None};
  keys[fabgl::VK_COLON] = {5, 4, Shift::Remove};
  keys[fabgl::VK_COMMA] = {5, 16, Shift::None};
  keys[fabgl::VK_SEMICOLON] = {5, 8, Shift::None};
  keys[fabgl::VK_AMPERSAND] = {4, 64, Shift::None};
  keys[fabgl::VK_HASH] = {4, 8, Shift::Add};
  keys[fabgl::VK_AT] = {0, 1, Shift::Remove};
  keys[fabgl::VK_DOLLAR] = {4, 16, Shift::None};
  keys[fabgl::VK_POUND] = {4, 8, Shift::None};
  keys[fabgl::VK_PERCENT] = {4, 32, Shift::None};
  keys[fabgl::VK_EXCLAIM] = {4, 2, Shift::None};
  keys[fabgl::VK_QUESTION] = {5, 128, Shift::None};
  keys[fabgl::VK_LEFTPAREN] = {5, 1, Shift::None};
  keys[fabgl::VK_RIGHTPAREN] = {5, 2, Shift::None};
  keys[fabgl::VK_LESS] = {5, 16, Shift::None};
  keys[fabgl::VK_GREATER] = {5, 64, Shift::None};
  keys[fabgl::VK_LSHIFT] = {7, 1, Shift::None};
  keys[fabgl::VK_RSHIFT] = {7, 2, Shift::None};
  keys[fabgl::VK_LCTRL] = {7, 4, Shift::None};
  keys[fabgl::VK_RCTRL] = {7, 4, Shift::None};
  keys[fabgl::VK_ESCAPE] = {6, 4, Shift::None};
  keys[fabgl::VK_BACKSPACE] = {6, 32, Shift::None};
  keys[fabgl::VK_HOME] = {6, 2, Shift::None};
  keys[fabgl::VK_BREAK] = {6, 4, Shift::None};
  keys[fabgl::VK_CAPSLOCK] = {7, 8, Shift::None};
  keys[fabgl::VK_RETURN] = {6, 1, Shift::None};
  keys[fabgl::VK_KP_ENTER] = {6, 1, Shift::None};
  keys[fabgl::VK_UP] = {6, 8, Shift::None};
  keys[fabgl::VK_KP_UP] = {6, 8, Shift::None};
  keys[fabgl::VK_DOWN] = {6, 16, Shift::None};
  keys[fabgl::VK_KP_DOWN] = {6, 16, Shift::None};
  keys[fabgl::VK_LEFT] = {6, 32, Shift::None};
  keys[fabgl::VK_KP_LEFT] = {6, 32, Shift::None};
  keys[fabgl::VK_RIGHT] = {6, 64, Shift::None};
  keys[fabgl::VK_KP_RIGHT] = {6, 64, Shift::None};
  keys[fabgl::VK_F1] = {7, 16, Shift::None};
  keys[fabgl::VK_F2] = {7, 32, Shift::None};
  keys[fabgl::VK_F3] = {7, 64, Shift::None};
  keys[fabgl::VK_F4] = {4, 1, Shift::Add};
  return keys;
}
constexpr auto keymap = makeKeymap();
static_assert(keymap[fabgl::VK_F5].mask == 0, "F5 is a controller action");
static_assert(fabgl::VK_z - fabgl::VK_a == 25 && fabgl::VK_9 - fabgl::VK_0 == 9);
} // namespace

void TrsKeyboardMatrix::setKeys(KeyboardId source, const LogicalKeys &keys)
{
  auto &rows = rows_[static_cast<size_t>(source)];
  rows.fill(0);
  bool add_shift = false, remove_shift = false;
  for (size_t vk = 0; vk < keymap.size(); ++vk) {
    if (!keys[vk]) continue;
    const auto &key = keymap[vk];
    rows[key.row] |= key.mask;
    add_shift |= key.shift == Shift::Add;
    remove_shift |= key.shift == Shift::Remove;
  }
  if (remove_shift) rows[7] &= ~3;
  if (add_shift) rows[7] |= 1;
  sendChanges();
}

void TrsKeyboardMatrix::setConfigurationMode(bool active)
{
  configuration_mode_ = active;
  sendChanges();
}

void TrsKeyboardMatrix::sendChanges()
{
  for (size_t i = 0; i < sent_.size(); ++i) {
    size_t row = (i + 7) % 8; // Apply shift overrides before character rows.
    uint8_t value = 0;
    if (!configuration_mode_) {
      for (const auto &device : rows_) value |= device[row];
    }
    if (value != sent_[row]) {
      writer_(row, value);
      sent_[row] = value;
    }
  }
}

} // namespace keyb
