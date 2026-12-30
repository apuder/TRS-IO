#pragma once

#include "bt_keyboard.h"

struct mg_connection;
struct mg_http_message;

namespace keyb {

class BluetoothHttpApi {
public:
  explicit BluetoothHttpApi(BluetoothKeyboard &keyboard) : keyboard_(keyboard) {}
  bool handle(mg_connection *connection, mg_http_message *message);

private:
  BluetoothKeyboard &keyboard_;
};

} // namespace keyb
