#include "../bt_hid.h"
#include <assert.h>
#include <stdio.h>
#include <vector>

// A keyboard collection with eight modifier bits and a byte-sized key array.
// The reserved byte and array length are parameters, not format assumptions.
static std::vector<uint8_t> descriptor(bool reserved, uint8_t count, uint8_t id = 1)
{
  std::vector<uint8_t> result = {
    0x05,0x01, 0x09,0x06, 0xa1,0x01, 0x85,id,
    0x05,0x07, 0x19,0xe0, 0x29,0xe7, 0x15,0x00, 0x25,0x01,
    0x75,0x01, 0x95,0x08, 0x81,0x02
  };
  if (reserved) result.insert(result.end(), {0x75,0x08, 0x95,0x01, 0x81,0x01});
  result.insert(result.end(), {
    0x19,0x00, 0x29,0x65, 0x15,0x00, 0x25,0x65,
    0x75,0x08, 0x95,count, 0x81,0x00, 0xc0
  });
  return result;
}

static void check_array(bool reserved, uint8_t count)
{
  bt_hid::KeyboardReports reports;
  auto map = descriptor(reserved, count);
  assert(reports.add_map(0, map.data(), map.size()));
  std::vector<uint8_t> data((reserved ? 2 : 1) + count);
  size_t first = reserved ? 2 : 1;
  data[0] = 0x22; // both shifts
  data[first] = 4; // A
  data.back() = 0x1d; // Z: exercise the last array slot, beyond byte 8 for long reports.
  bt_hid::Keys keys;
  assert(reports.decode(0, 1, data.data(), data.size(), keys));
  assert(keys.modifiers == 0x22 && keys.down[4] && keys.down[0x1d]);
  assert(!reports.decode(0, 1, data.data(), data.size() - 1, keys));
  assert(!reports.decode(1, 1, data.data(), data.size(), keys));
  assert(!reports.decode(0, 2, data.data(), data.size(), keys));
  data[first] = 1; // ErrorRollOver must not release held keys.
  assert(!reports.decode(0, 1, data.data(), data.size(), keys));
  assert(keys.down[4] && keys.down[0x1d]);
  for (auto &byte : data) byte = 0;
  assert(reports.decode(0, 1, data.data(), data.size(), keys));
  assert(keys.modifiers == 0 && !keys.down[4] && !keys.down[0x1d]);
}

int main()
{
  check_array(false, 6); // compact 7-byte report
  check_array(true, 6);  // 8-byte boot-compatible report
  check_array(true, 8);  // 10-byte report, eight simultaneous keys

  bt_hid::KeyboardReports reports;
  auto map = descriptor(true, 6);
  assert(reports.add_map(0, map.data(), map.size()));
  // K380-style descriptor/wire-length mismatch: additional bytes must not
  // reject a valid report or become keys outside the declared keyboard array.
  uint8_t padded[] = {0x02,0,4,0,0,0,0,0,0x1d,0xff};
  bt_hid::Keys keys;
  assert(reports.decode(0, 1, padded, sizeof(padded), keys));
  assert(keys.modifiers == 2 && keys.down[4] && !keys.down[0x1d]);

  // Distinct report IDs and report maps retain independent held-key state.
  auto second = descriptor(false, 6, 2);
  map.insert(map.end(), second.begin(), second.end());
  reports.clear();
  assert(reports.empty());
  assert(reports.add_map(0, map.data(), map.size()));
  assert(reports.add_map(1, second.data(), second.size()));
  uint8_t compact[] = {1,5,0,0,0,0,0};
  uint8_t other[] = {2,6,0,0,0,0,0};
  assert(reports.decode(0, 1, padded, sizeof(padded), keys));
  assert(reports.decode(0, 2, compact, sizeof(compact), keys));
  assert(reports.decode(1, 2, other, sizeof(other), keys));
  assert(keys.modifiers == 3 && keys.down[4] && keys.down[5] && keys.down[6]);
  for (auto &byte : compact) byte = 0;
  assert(reports.decode(0, 2, compact, sizeof(compact), keys));
  assert(!keys.down[5] && keys.down[4] && keys.down[6] && keys.modifiers == 2);

  // A bitfield keyboard, including a non-byte-aligned padding field.
  const uint8_t bitmap[] = {
    0x05,0x01, 0x09,0x06, 0xa1,0x01,
    0x75,0x03, 0x95,0x01, 0x81,0x01,
    0x05,0x07, 0x19,0x04, 0x29,0x0b, 0x75,0x01, 0x95,0x08, 0x81,0x02,
    0xc0
  };
  reports.clear();
  assert(reports.add_map(0, bitmap, sizeof(bitmap)));
  uint8_t bits[] = {0x08,0x04}; // first and last key bits, at offsets 3 and 10
  assert(reports.decode(0, 0, bits, sizeof(bits), keys));
  assert(keys.down[4] && keys.down[11] && !keys.down[5]);

  // Consumer collections consume report bits without becoming keyboard keys.
  const uint8_t consumer[] = {
    0x05,0x0c, 0x09,0x01, 0xa1,0x01, 0x85,0x03,
    0x75,0x08, 0x95,0x01, 0x81,0x00, 0xc0
  };
  reports.clear();
  assert(!reports.add_map(0, consumer, sizeof(consumer)) && reports.empty());
  map = descriptor(true, 6);
  map.insert(map.end(), consumer, consumer + sizeof(consumer));
  assert(reports.add_map(0, map.data(), map.size()));
  assert(!reports.decode(0, 3, bits, sizeof(bits), keys));

  // Reject truncated descriptors and unbalanced stacks/collections atomically.
  reports.clear();
  map = descriptor(true, 6);
  assert(!reports.add_map(0, map.data(), map.size() - 1) && reports.empty());
  map.push_back(0xb4); // Pop without Push
  assert(!reports.add_map(0, map.data(), map.size()) && reports.empty());
  assert(!reports.add_map(0, nullptr, 0));
  assert(!reports.decode(0, 1, nullptr, 0, keys));
  puts("PASS: compact, standard, extended, padded, composite, bitmap and malformed HID reports");
}
