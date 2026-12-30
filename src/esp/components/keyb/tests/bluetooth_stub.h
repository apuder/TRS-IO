#pragma once
#include "bt_keyboard.h"

namespace keyb::test {
extern BluetoothStatus bluetooth_status;
extern BluetoothCommand last_command;
extern std::string last_address;
extern unsigned requests;
}

void testBluetoothHttp();
