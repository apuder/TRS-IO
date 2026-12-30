#pragma once

#include <stddef.h>
#include <stdint.h>
#include <vector>

namespace bt_hid {

struct Keys {
  uint8_t modifiers = 0;
  bool down[256] = {};
};

// ESP-IDF removes the report ID before delivering an input event. Offsets
// here are therefore relative to that event's data, not the Bluetooth packet.
class KeyboardReports {
public:
  bool add_map(uint8_t map_index, const uint8_t *data, size_t length);
  bool decode(uint8_t map_index, uint8_t report_id, const uint8_t *data,
              size_t length, Keys &keys);
  bool empty() const { return reports.empty(); }
  void clear() { reports.clear(); }

private:
  struct Field {
    uint32_t offset;
    uint16_t count;
    uint8_t size;
    bool variable;
    std::vector<uint16_t> usages;
  };
  struct Report {
    uint8_t map_index, id;
    std::vector<Field> fields;
    Keys state;
  };
  std::vector<Report> reports;
};

} // namespace bt_hid
