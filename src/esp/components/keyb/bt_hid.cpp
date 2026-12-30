#include "bt_hid.h"
#include <algorithm>

namespace bt_hid {

bool KeyboardReports::add_map(uint8_t map_index, const uint8_t *data, size_t length)
{
  if (!data || !length) return false;
  struct Globals {
    uint16_t page = 0;
    uint32_t size = 0, count = 0;
    uint8_t id = 0;
  } global, stack[8];
  size_t stack_size = 0, depth = 0;
  bool keyboard_collection[16] = {};
  uint32_t offsets[256] = {};
  std::vector<uint32_t> usages;
  uint32_t minimum = 0, maximum = 0;
  bool has_range = false;
  std::vector<Report> parsed;

  for (size_t pos = 0; pos < length;) {
    uint8_t prefix = data[pos++];
    if (prefix == 0xfe) { // Long items have no keyboard layout meaning.
      if (pos + 2 > length || data[pos] > length - pos - 2) return false;
      pos += 2 + data[pos];
      continue;
    }
    size_t size = prefix & 3;
    if (size == 3) size = 4;
    if (size > length - pos) return false;
    uint32_t value = 0;
    for (size_t i = 0; i < size; ++i) value |= uint32_t(data[pos++]) << (8 * i);
    unsigned type = (prefix >> 2) & 3, tag = prefix >> 4;
    if (type == 1) { // Global items persist until changed or popped.
      switch (tag) {
      case 0: global.page = value; break;
      case 7: global.size = value; break;
      case 8:
        if (value == 0 || value > 255) return false;
        global.id = value;
        break;
      case 9: global.count = value; break;
      case 10:
        if (stack_size == 8) return false;
        stack[stack_size++] = global;
        break;
      case 11:
        if (!stack_size) return false;
        global = stack[--stack_size];
        break;
      }
    } else if (type == 2) {
      uint32_t usage = size == 4 ? value : (uint32_t(global.page) << 16) | value;
      if (tag == 0) {
        if (usages.size() == 256) return false;
        usages.push_back(usage);
      } else if (tag == 1) {
        minimum = usage;
      } else if (tag == 2) {
        maximum = usage;
        has_range = true;
      }
    } else if (type == 0) {
      if (tag == 10) { // Collection: retain keyboard context in nested collections.
        if (depth == 16) return false;
        uint32_t usage = usages.empty() ? minimum : usages.front();
        keyboard_collection[depth] = (depth && keyboard_collection[depth - 1]) ||
                                     (value == 1 && usage == 0x00010006);
        ++depth;
      } else if (tag == 12) {
        if (!depth) return false;
        --depth;
      } else if (tag == 8) { // Input: even padding and other usages consume bits.
        uint64_t bits = uint64_t(global.size) * global.count;
        if (bits > 65535 || offsets[global.id] + bits > 65535) return false;
        bool variable = (value & 2) != 0;
        bool key_page = global.page == 7;
        for (auto usage : usages) key_page |= (usage >> 16) == 7;
        if (has_range) key_page |= (minimum >> 16) == 7;
        if (!(value & 1) && key_page && depth && keyboard_collection[depth - 1]) {
          if (!global.size || global.size > 16 || !global.count || global.count > 256) return false;
          Field field{offsets[global.id], uint16_t(global.count), uint8_t(global.size), variable, {}};
          if (variable) {
            for (uint32_t i = 0; i < global.count; ++i) {
              uint32_t usage = 0;
              if (i < usages.size()) usage = usages[i];
              else if (has_range && maximum >= minimum && i <= maximum - minimum) usage = minimum + i;
              // Ignore fields on other usage pages in mixed-page reports.
              field.usages.push_back((usage >> 16) == 7 ? usage & 0xffff : 0);
            }
          }
          auto report = std::find_if(parsed.begin(), parsed.end(),
                                    [&](const Report &r) { return r.id == global.id; });
          if (report == parsed.end()) {
            if (parsed.size() == 32) return false;
            parsed.push_back(Report{map_index, global.id, {}, {}});
            report = parsed.end() - 1;
          }
          if (report->fields.size() == 32) return false;
          report->fields.push_back(field);
        }
        offsets[global.id] += bits;
      }
      // Local items apply only to the next Main item.
      usages.clear();
      minimum = maximum = 0;
      has_range = false;
    }
  }
  if (depth || stack_size || parsed.empty()) return false;
  for (auto &report : parsed) reports.push_back(report);
  return true;
}

bool KeyboardReports::decode(uint8_t map_index, uint8_t report_id, const uint8_t *data,
                              size_t length, Keys &keys)
{
  if (!data || length > 8192) return false;
  auto report = std::find_if(reports.begin(), reports.end(), [&](const Report &r) {
    return r.map_index == map_index && r.id == report_id;
  });
  if (report == reports.end()) return false;
  Keys next;
  for (const auto &field : report->fields) {
    if (field.offset + uint32_t(field.size) * field.count > length * 8) return false;
    for (unsigned i = 0; i < field.count; ++i) {
      uint16_t value = 0;
      uint32_t offset = field.offset + i * field.size;
      for (unsigned bit = 0; bit < field.size; ++bit) {
        value |= ((data[(offset + bit) / 8] >> ((offset + bit) % 8)) & 1) << bit;
      }
      uint16_t usage = field.variable ? field.usages[i] : value;
      if (!value || !usage) continue;
      if (usage >= 1 && usage <= 3) return false; // HID rollover/error: retain held keys.
      if (usage >= 0xe0 && usage <= 0xe7) next.modifiers |= 1 << (usage - 0xe0);
      else if (usage < 256) next.down[usage] = true;
    }
  }
  // Reports may carry different groups of keys; updating one must not
  // release keys that are still held in another report.
  report->state = next;
  keys = Keys{};
  for (const auto &r : reports) {
    keys.modifiers |= r.state.modifiers;
    for (unsigned i = 0; i < 256; ++i) keys.down[i] |= r.state.down[i];
  }
  return true;
}

} // namespace bt_hid
