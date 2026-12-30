#include "bt_http.h"
#include "bt_config.h"

#if KEYB_BLUETOOTH_ENABLED
#include "mongoose.h"
#include "cJSON.h"
#include <string.h>

namespace keyb {
namespace {
char *statusJson(const BluetoothStatus &status)
{
  cJSON *json = cJSON_CreateObject();
  if (!json) return nullptr;
  cJSON_AddBoolToObject(json, "available", status.available);
  cJSON_AddBoolToObject(json, "paired", status.paired);
  cJSON_AddBoolToObject(json, "connected", status.connected);
  cJSON_AddStringToObject(json, "name", status.name.c_str());
  cJSON_AddNumberToObject(json, "activity", static_cast<int>(status.activity));
  cJSON_AddNumberToObject(json, "passkey", status.passkey);
  cJSON_AddStringToObject(json, "message", status.message.c_str());
  cJSON *array = cJSON_AddArrayToObject(json, "found");
  for (const auto &device : status.found) {
    cJSON *kbd = cJSON_CreateObject();
    cJSON_AddStringToObject(kbd, "addr", device.address.c_str());
    cJSON_AddStringToObject(kbd, "name", device.name.c_str());
    cJSON_AddNumberToObject(kbd, "rssi", device.rssi);
    cJSON_AddItemToArray(array, kbd);
  }
  char *result = cJSON_PrintUnformatted(json);
  cJSON_Delete(json);
  return result;
}

std::string pairAddress(const mg_http_message &message)
{
  char text[256];
  if (message.body.len >= sizeof(text)) return {};
  memcpy(text, message.body.buf, message.body.len);
  text[message.body.len] = 0;
  cJSON *body = cJSON_Parse(text);
  const cJSON *addr = cJSON_GetObjectItemCaseSensitive(body, "addr");
  std::string result = cJSON_IsString(addr) ? addr->valuestring : "";
  cJSON_Delete(body);
  return result;
}
} // namespace

bool BluetoothHttpApi::handle(mg_connection *c, mg_http_message *hm)
{
  bool status = mg_match(hm->uri, mg_str("/bt/status"), nullptr);
  bool scan = mg_match(hm->uri, mg_str("/bt/scan"), nullptr);
  bool pair = mg_match(hm->uri, mg_str("/bt/pair"), nullptr);
  bool unpair = mg_match(hm->uri, mg_str("/bt/unpair"), nullptr);
  if (!status && !scan && !pair && !unpair) return false;
  if (mg_strcasecmp(hm->method, mg_str(status ? "GET" : "POST")) != 0) {
    mg_http_reply(c, 405, status ? "Allow: GET\r\n" : "Allow: POST\r\n", "Method not allowed\n");
    return true;
  }
  if (scan) keyboard_.request(BluetoothCommand::Scan);
  else if (pair) keyboard_.request(BluetoothCommand::Pair, pairAddress(*hm));
  else if (unpair) keyboard_.request(BluetoothCommand::Unpair);

  // Copy the status under the device lock; HTTP/JSON work runs after release.
  // Operational errors remain 200 status objects so the client keeps polling.
  char *json = statusJson(keyboard_.status());
  if (json) {
    mg_http_reply(c, 200, "Content-Type: application/json\r\nCache-Control: no-store\r\n", "%s", json);
    free(json);
  } else {
    mg_http_reply(c, 500, nullptr, "Out of memory\n");
  }
  return true;
}
} // namespace keyb

#else
namespace keyb {
bool BluetoothHttpApi::handle(mg_connection *, mg_http_message *) { return false; }
} // namespace keyb
#endif
