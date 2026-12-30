#include "bt_http.h"
#include "bluetooth_stub.h"
#include "mongoose.h"
#include "cJSON.h"
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

// Minimal HTTP transport: requests and responses use the production handler
// and JSON library; no sockets or ESP32 are needed.
struct mg_str mg_str(const char *text) { return {text, strlen(text)}; }
bool mg_match(struct mg_str a, struct mg_str b, void *) {
  return a.len == b.len && memcmp(a.buf, b.buf, a.len) == 0;
}
int mg_strcasecmp(struct mg_str a, struct mg_str b) {
  return strcasecmp(std::string(a.buf, a.len).c_str(), std::string(b.buf, b.len).c_str());
}
void mg_http_reply(mg_connection *c, int code, const char *headers, const char *format, ...) {
  c->code = code;
  c->headers = headers ? headers : "";
  char text[8192];
  va_list args;
  va_start(args, format);
  vsnprintf(text, sizeof(text), format, args);
  va_end(args);
  c->body = text;
}

void testBluetoothHttp()
{
  using namespace keyb;
  auto &status = test::bluetooth_status;
  status.available = true;
  status.paired = status.connected = true;
  status.name = "Keyboard \"K380\"";
  status.activity = BluetoothActivity::Pairing;
  status.passkey = 123456;
  status.found = {{"01:23:45:67:89:ab", "Nearby", -30}};
  BluetoothHttpApi api(bluetoothKeyboard());
  auto request = [&](const char *path, const char *method, const std::string &body = "{}") {
    mg_connection c;
    mg_http_message hm{mg_str(path), mg_str(method), {body.data(), body.size()}};
    assert(api.handle(&c, &hm));
    return c;
  };
  auto c = request("/bt/status", "GET");
  assert(c.code == 200 && c.headers.find("no-store") != std::string::npos);
  cJSON *json = cJSON_Parse(c.body.c_str());
  assert(json);
  for (const auto *name : {"available", "paired", "connected", "name", "activity", "passkey", "message", "found"}) {
    assert(cJSON_GetObjectItem(json, name));
  }
  assert(cJSON_GetObjectItem(json, "activity")->valueint == 2);
  assert(cJSON_GetObjectItem(json, "passkey")->valueint == 123456);
  assert(std::string(cJSON_GetObjectItem(json, "name")->valuestring) == status.name);
  assert(cJSON_GetArraySize(cJSON_GetObjectItem(json, "found")) == 1);
  cJSON_Delete(json);
  assert(request("/bt/status", "POST").code == 405);
  for (auto path : {"/bt/scan", "/bt/pair", "/bt/unpair"}) {
    assert(request(path, "GET").code == 405);
  }
  auto before = test::requests;
  assert(request("/bt/scan", "POST").code == 200 && test::last_command == BluetoothCommand::Scan);
  assert(request("/bt/pair", "POST", "{\"addr\":\"01:23:45:67:89:ab\"}").code == 200);
  assert(test::last_command == BluetoothCommand::Pair && test::last_address == "01:23:45:67:89:ab");
  assert(request("/bt/pair", "POST", "{bad").code == 200 && test::last_address.empty());
  assert(request("/bt/pair", "POST", std::string(300, 'x')).code == 200 && test::last_address.empty());
  assert(request("/bt/unpair", "POST").code == 200 && test::last_command == BluetoothCommand::Unpair);
  assert(test::requests == before + 5);
  mg_connection unused;
  mg_http_message unknown{mg_str("/other"), mg_str("GET"), mg_str("")};
  assert(!api.handle(&unused, &unknown));
  puts("PASS: Bluetooth HTTP schema, escaping, method checks and typed commands");
}
