#include "bt_keyboard.h"
#include "bt_config.h"
#include "bt_layout.h"

#if KEYB_BLUETOOTH_ENABLED
#include "esp_bt.h"
#include "esp_bt_main.h"
#include "esp_bt_device.h"
#include "esp_gap_bt_api.h"
#include "esp_gap_ble_api.h"
#include "esp_hidh.h"
#include "esp_hidh_gattc.h"
#include "esp_random.h"
#include "esp_log.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include <algorithm>
#include <mutex>
#include <stdio.h>
#include <string.h>
#include <utility>

namespace keyb {
namespace {
constexpr const char *TAG = "BT-KEYB";
constexpr size_t MAX_FOUND = 16;
constexpr unsigned SCAN_SECONDS = 8;
}

// Callback and task state belongs to the Bluetooth device. Public control
// methods take mutex_; helpers invoked by a callback already hold it.
struct BluetoothKeyboard::Impl {
  enum class StackPhase { Starting, Ready, Failed };
  enum class ConnectionPhase { Disconnected, Connecting, Authenticating, Connected, Disconnecting };
  enum class Authentication { Unknown, Succeeded, Failed };
  struct Peer {
    uint8_t addr[6] = {};
    char name[64] = {};
    int rssi = -127;
    esp_hid_transport_t transport = ESP_HID_TRANSPORT_BT;
    uint8_t addr_type = BLE_ADDR_TYPE_PUBLIC;
  };
  struct Stack {
    StackPhase phase = StackPhase::Starting;
    QueueHandle_t commands = nullptr;
  } stack;
  struct Connection {
    ConnectionPhase phase = ConnectionPhase::Disconnected;
    esp_hidh_dev_t *device = nullptr;
    TickType_t retry_at = 0;
    bool opening() const { return phase == ConnectionPhase::Connecting || phase == ConnectionPhase::Authenticating; }
    bool connected() const { return phase == ConnectionPhase::Connected || phase == ConnectionPhase::Authenticating; }
  } connection;
  struct Pairing {
    bool bonded = false, pending_unpair = false;
    Authentication authentication = Authentication::Unknown;
    uint32_t passkey = 0;
    Peer peer;
  } pairing;
  struct Discovery {
    bool ready = false;
    unsigned pending = 0;
    Peer devices[MAX_FOUND];
    size_t count = 0;
  } discovery;

  explicit Impl(BluetoothKeyboard &owner) : owner_(owner) {}
  BluetoothKeyboard &owner_;
  mutable std::mutex mutex_;
  BluetoothActivity activity_ = BluetoothActivity::Idle;
  TickType_t operation_deadline_ = 0;
  char message_[160] = {};
  bt_hid::KeyboardReports reports_;
  HidKeyMapper mapper_;

  // GAP and GATT registration provide no callback context. Bluedroid supports
  // one host here; other callbacks use their explicit task/handler argument.
  static Impl *active_;
  static void classicGapCallback(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *param) {
    if (active_) active_->onClassicGap(event, param);
  }
  static void bleGapCallback(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param) {
    if (active_) active_->onBleGap(event, param);
  }
  static void gattCallback(esp_gattc_cb_event_t event, esp_gatt_if_t interface, esp_ble_gattc_cb_param_t *param) {
    if (active_) active_->onGattEvent(event, interface, param);
  }
  static void hidCallback(void *arg, esp_event_base_t base, int32_t event, void *data) {
    static_cast<Impl *>(arg)->onHidEvent(base, event, data);
  }
  static void workerCallback(void *arg) { static_cast<Impl *>(arg)->run(); }

  void processReport(uint8_t map, uint16_t id, const uint8_t *data, size_t length) {
    bt_hid::Keys decoded;
    if (id > 255 || !reports_.decode(map, id, data, length, decoded)) {
      ESP_LOGW(TAG, "Ignoring incomplete or unsupported keyboard report: map %u, ID %u, length %u",
               map, id, unsigned(length));
      return;
    }
    mapper_.setLayout(owner_.layout_.load());
    owner_.submit({mapper_.map(decoded)});
  }

  void setMessage(const char *text)
  {
    snprintf(message_, sizeof(message_), "%s", text);
  }

  static void addressString(const uint8_t *addr, char (&text)[18])
  {
    snprintf(text, sizeof(text), "%02x:%02x:%02x:%02x:%02x:%02x",
             addr[0], addr[1], addr[2], addr[3], addr[4], addr[5]);
  }

  bool isPeer(const uint8_t *addr)
  {
    return addr && !pairing.pending_unpair && (pairing.bonded || connection.opening()) && memcmp(addr, pairing.peer.addr, 6) == 0;
  }

  esp_err_t savePeer(bool save)
  {
    nvs_handle_t nvs;
    esp_err_t err = nvs_open("bt_keyb", NVS_READWRITE, &nvs);
    if (err != ESP_OK) return err;
    if (save) {
      err = nvs_set_blob(nvs, "addr", pairing.peer.addr, sizeof(pairing.peer.addr));
      if (err == ESP_OK) err = nvs_set_str(nvs, "name", pairing.peer.name);
      if (err == ESP_OK) err = nvs_set_u8(nvs, "transport", pairing.peer.transport);
      if (err == ESP_OK) err = nvs_set_u8(nvs, "addr_type", pairing.peer.addr_type);
    } else {
      err = nvs_erase_all(nvs);
    }
    if (err == ESP_OK) err = nvs_commit(nvs);
    nvs_close(nvs);
    return err;
  }

  void loadPeer()
  {
    nvs_handle_t nvs;
    if (nvs_open("bt_keyb", NVS_READONLY, &nvs) != ESP_OK) return;
    size_t size = sizeof(pairing.peer.addr), name_size = sizeof(pairing.peer.name);
    uint8_t transport = 0;
    pairing.bonded = nvs_get_blob(nvs, "addr", pairing.peer.addr, &size) == ESP_OK && size == 6 &&
             nvs_get_str(nvs, "name", pairing.peer.name, &name_size) == ESP_OK &&
             nvs_get_u8(nvs, "transport", &transport) == ESP_OK &&
             nvs_get_u8(nvs, "addr_type", &pairing.peer.addr_type) == ESP_OK &&
             (transport == ESP_HID_TRANSPORT_BT || transport == ESP_HID_TRANSPORT_BLE) &&
             pairing.peer.addr_type <= BLE_ADDR_TYPE_RPA_RANDOM;
    pairing.peer.transport = static_cast<esp_hid_transport_t>(transport);
    nvs_close(nvs);
  }

  bool hasBond(const Peer &kbd)
  {
    bool bonded = false;
    if (kbd.transport == ESP_HID_TRANSPORT_BT) {
      int count = esp_bt_gap_get_bond_device_num();
      auto *list = static_cast<esp_bd_addr_t *>(calloc(count, sizeof(esp_bd_addr_t)));
      if (list && esp_bt_gap_get_bond_device_list(&count, list) == ESP_OK) {
        for (int i = 0; i < count; ++i) bonded |= memcmp(list[i], kbd.addr, 6) == 0;
      }
      free(list);
    } else {
      int count = esp_ble_get_bond_device_num();
      auto *list = static_cast<esp_ble_bond_dev_t *>(calloc(count, sizeof(esp_ble_bond_dev_t)));
      if (list && esp_ble_get_bond_device_list(&count, list) == ESP_OK) {
        for (int i = 0; i < count; ++i) bonded |= memcmp(list[i].bd_addr, kbd.addr, 6) == 0;
      }
      free(list);
    }
    return bonded;
  }

  void finishPairing()
  {
    if (!connection.connected() || (!pairing.bonded && pairing.authentication != Authentication::Succeeded)) return;
    if (!pairing.bonded) {
      pairing.bonded = true;
      setMessage(savePeer(true) == ESP_OK ? "Keyboard paired" :
                  "Keyboard connected, but saving the pairing failed");
    } else {
      setMessage("Keyboard connected");
    }
    connection.phase = ConnectionPhase::Connected;
    activity_ = BluetoothActivity::Idle;
    pairing.passkey = 0;
  }

  void authenticate(const uint8_t *addr, bool success)
  {
    if (!isPeer(addr)) return;
    pairing.authentication = success ? Authentication::Succeeded : Authentication::Failed;
    pairing.passkey = 0;
    if (success) {
      finishPairing();
    } else {
      setMessage("Authentication failed; put the keyboard in pairing mode and try again");
      if (connection.device) esp_hidh_dev_close(connection.device);
    }
  }

  void addFound(const uint8_t *addr, const uint8_t *name, size_t length,
                 int rssi, esp_hid_transport_t transport, uint8_t addr_type)
  {
    if (activity_ != BluetoothActivity::Scanning) return;
    size_t index = 0;
    while (index < discovery.count && (discovery.devices[index].transport != transport ||
           memcmp(discovery.devices[index].addr, addr, 6) != 0)) ++index;
    if (index == discovery.count) {
      if (discovery.count == MAX_FOUND) {
        // Keep the strongest signals when there are more than MAX_FOUND devices.
        index = std::min_element(discovery.devices, discovery.devices + discovery.count,
            [](const Peer &a, const Peer &b) { return a.rssi < b.rssi; }) - discovery.devices;
        if (rssi <= discovery.devices[index].rssi) return;
      } else {
        ++discovery.count;
      }
      discovery.devices[index] = Peer{};
      memcpy(discovery.devices[index].addr, addr, 6);
      discovery.devices[index].transport = transport;
      discovery.devices[index].addr_type = addr_type;
    }
    auto &kbd = discovery.devices[index];
    kbd.rssi = rssi;
    if (name && length) {
      length = std::min(length, sizeof(kbd.name) - 1);
      memcpy(kbd.name, name, length);
      kbd.name[length] = 0;
    }
    if (!kbd.name[0]) {
      char addr_text[18];
      addressString(addr, addr_text);
      snprintf(kbd.name, sizeof(kbd.name), "Keyboard %s", addr_text);
    }
  }

  void scanFinished(unsigned bit)
  {
    discovery.pending &= ~bit;
    if (activity_ == BluetoothActivity::Scanning && discovery.pending == 0) {
      activity_ = BluetoothActivity::Idle;
      setMessage(discovery.count ? "Select a keyboard to pair" : "No keyboards found");
    }
  }

  void onClassicGap(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *param)
  {
    std::lock_guard<std::mutex> lock(mutex_);
    switch (event) {
    case ESP_BT_GAP_DISC_RES_EVT: {
      uint32_t cod = 0;
      const uint8_t *name = nullptr;
      size_t length = 0;
      int rssi = -127;
      for (int i = 0; i < param->disc_res.num_prop; ++i) {
        const auto &prop = param->disc_res.prop[i];
        if (prop.type == ESP_BT_GAP_DEV_PROP_COD && prop.len >= 4) {
          memcpy(&cod, prop.val, 4);
        } else if (prop.type == ESP_BT_GAP_DEV_PROP_RSSI && prop.len >= 1) {
          rssi = *static_cast<int8_t *>(prop.val);
        } else if (prop.type == ESP_BT_GAP_DEV_PROP_BDNAME) {
          name = static_cast<uint8_t *>(prop.val);
          length = strnlen(reinterpret_cast<const char *>(name), prop.len);
        } else if (prop.type == ESP_BT_GAP_DEV_PROP_EIR && !name) {
          uint8_t len = 0;
          name = esp_bt_gap_resolve_eir_data(static_cast<uint8_t *>(prop.val),
                                           ESP_BT_EIR_TYPE_CMPL_LOCAL_NAME, &len);
          if (!name) name = esp_bt_gap_resolve_eir_data(static_cast<uint8_t *>(prop.val),
                                           ESP_BT_EIR_TYPE_SHORT_LOCAL_NAME, &len);
          length = len;
        }
      }
      // esp_hid_usage_from_cod() is a stub in IDF 6. Decode the peripheral
      // major class and keyboard minor-class bit directly (also keyboard/mice).
      bool known = std::any_of(discovery.devices, discovery.devices + discovery.count, [&](const Peer &kbd) {
        return kbd.transport == ESP_HID_TRANSPORT_BT && memcmp(kbd.addr, param->disc_res.bda, 6) == 0;
      });
      if ((((cod >> 8) & 0x1f) == ESP_BT_COD_MAJOR_DEV_PERIPHERAL && (cod & 0x40)) || known) {
        addFound(param->disc_res.bda, name, length, rssi, ESP_HID_TRANSPORT_BT, 0);
      }
      break;
    }
    case ESP_BT_GAP_DISC_STATE_CHANGED_EVT:
      if (param->disc_st_chg.state == ESP_BT_GAP_DISCOVERY_STOPPED) scanFinished(1);
      break;
    case ESP_BT_GAP_PIN_REQ_EVT: {
      // Legacy keyboards take a PIN typed on the keyboard. The web protocol
      // displays six digits, so use a six-digit PIN here as well.
      esp_bt_pin_code_t pin = {};
      bool accept = isPeer(param->pin_req.bda) && !param->pin_req.min_16_digit;
      if (accept) {
        pairing.passkey = 1 + esp_random() % 999999;
        snprintf(reinterpret_cast<char *>(pin), sizeof(pin), "%06lu", (unsigned long)pairing.passkey);
      }
      esp_bt_gap_pin_reply(param->pin_req.bda, accept, accept ? 6 : 0, pin);
      break;
    }
    case ESP_BT_GAP_KEY_NOTIF_EVT:
      if (isPeer(param->key_notif.bda)) pairing.passkey = param->key_notif.passkey;
      break;
    case ESP_BT_GAP_CFM_REQ_EVT:
      esp_bt_gap_ssp_confirm_reply(param->cfm_req.bda, isPeer(param->cfm_req.bda));
      break;
    case ESP_BT_GAP_KEY_REQ_EVT:
      // Display-only host: keyboards should request input on their end.
      esp_bt_gap_ssp_passkey_reply(param->key_req.bda, false, 0);
      break;
    case ESP_BT_GAP_AUTH_CMPL_EVT:
      ESP_LOGI(TAG, "Classic authentication status: 0x%02x", param->auth_cmpl.stat);
      authenticate(param->auth_cmpl.bda, param->auth_cmpl.stat == ESP_BT_STATUS_SUCCESS);
      break;
    default:
      break;
    }
  }

  void onBleGap(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param)
  {
    std::lock_guard<std::mutex> lock(mutex_);
    switch (event) {
    case ESP_GAP_BLE_SCAN_PARAM_SET_COMPLETE_EVT:
      discovery.ready = param->scan_param_cmpl.status == ESP_BT_STATUS_SUCCESS;
      break;
    case ESP_GAP_BLE_SCAN_START_COMPLETE_EVT:
      if (param->scan_start_cmpl.status != ESP_BT_STATUS_SUCCESS) scanFinished(2);
      break;
    case ESP_GAP_BLE_SCAN_RESULT_EVT: {
      const auto &result = param->scan_rst;
      if (result.search_evt == ESP_GAP_SEARCH_INQ_CMPL_EVT) {
        scanFinished(2);
        break;
      }
      if (result.search_evt != ESP_GAP_SEARCH_INQ_RES_EVT) break;
      // Parse both advertisement and scan response, and all advertised UUIDs.
      const uint8_t *name = nullptr;
      size_t name_length = 0;
      bool hid = false;
      uint16_t appearance = 0;
      const uint8_t *data = result.ble_adv;
      size_t length = result.adv_data_len + result.scan_rsp_len;
      for (size_t i = 0; i < length && data[i]; i += data[i] + 1) {
        size_t len = data[i];
        if (i + len >= length) break;
        uint8_t type = data[i + 1];
        const uint8_t *value = data + i + 2;
        --len;
        if (type == ESP_BLE_AD_TYPE_16SRV_CMPL || type == ESP_BLE_AD_TYPE_16SRV_PART) {
          for (size_t j = 0; j + 1 < len; j += 2) {
            hid |= (value[j] | (value[j + 1] << 8)) == ESP_GATT_UUID_HID_SVC;
          }
        } else if (type == ESP_BLE_AD_TYPE_APPEARANCE && len >= 2) {
          appearance = value[0] | (value[1] << 8);
        } else if (type == ESP_BLE_AD_TYPE_NAME_CMPL ||
                   (type == ESP_BLE_AD_TYPE_NAME_SHORT && !name)) {
          name = value;
          name_length = len;
        }
      }
      // IDF 6's appearance-to-usage helper is also a stub. 0x03c1 is a
      // keyboard; generic HID advertisements are verified after connecting.
      if (appearance == 0x03c1 || (hid && (appearance == 0 || appearance == 0x03c0))) {
        addFound(result.bda, name, name_length, result.rssi,
                  ESP_HID_TRANSPORT_BLE, result.ble_addr_type);
      }
      break;
    }
    case ESP_GAP_BLE_SEC_REQ_EVT:
      esp_ble_gap_security_rsp(param->ble_security.ble_req.bd_addr,
                              isPeer(param->ble_security.ble_req.bd_addr));
      break;
    case ESP_GAP_BLE_PASSKEY_NOTIF_EVT:
      if (isPeer(param->ble_security.key_notif.bd_addr)) pairing.passkey = param->ble_security.key_notif.passkey;
      break;
    case ESP_GAP_BLE_NC_REQ_EVT:
      esp_ble_confirm_reply(param->ble_security.key_notif.bd_addr,
                            isPeer(param->ble_security.key_notif.bd_addr));
      break;
    case ESP_GAP_BLE_PASSKEY_REQ_EVT:
      esp_ble_passkey_reply(param->ble_security.ble_req.bd_addr, false, 0);
      break;
    case ESP_GAP_BLE_AUTH_CMPL_EVT:
      authenticate(param->ble_security.auth_cmpl.bd_addr, param->ble_security.auth_cmpl.success);
      break;
    default:
      break;
    }
  }

  void onGattEvent(esp_gattc_cb_event_t event, esp_gatt_if_t interface,
                  esp_ble_gattc_cb_param_t *param)
  {
    if (event == ESP_GATTC_CONNECT_EVT) {
      std::lock_guard<std::mutex> lock(mutex_);
      if (isPeer(param->connect.remote_bda)) {
        esp_ble_set_encryption(param->connect.remote_bda, ESP_BLE_SEC_ENCRYPT_MITM);
      }
    }
    esp_hidh_gattc_event_handler(event, interface, param);
  }

  void onHidEvent(esp_event_base_t, int32_t event, void *event_data)
  {
    auto *param = static_cast<esp_hidh_event_data_t *>(event_data);
    std::lock_guard<std::mutex> lock(mutex_);
    if (event == ESP_HIDH_OPEN_EVENT) {
      auto *dev = param->open.dev;
      if (!isPeer(esp_hidh_dev_bda_get(dev))) {
        if (param->open.status == ESP_OK) {
          // An unpair may have been queued while BLE's open was blocking.
          // Track that connection until CLOSE so its handle cannot outlive it.
          const uint8_t *addr = esp_hidh_dev_bda_get(dev);
          if (pairing.pending_unpair && addr && memcmp(addr, pairing.peer.addr, 6) == 0) {
            connection.device = dev;
            connection.phase = ConnectionPhase::Disconnecting;
          }
          esp_hidh_dev_close(dev);
        }
        return;
      }
      if (param->open.status != ESP_OK) {
        ESP_LOGE(TAG, "HID open failed: 0x%x", unsigned(param->open.status));
        connection.device = nullptr;
        connection.phase = ConnectionPhase::Disconnected;
        activity_ = BluetoothActivity::Idle;
        pairing.passkey = 0;
        if (pairing.authentication != Authentication::Failed) setMessage("Could not connect to keyboard");
        connection.retry_at = xTaskGetTickCount() + pdMS_TO_TICKS(10000);
        return;
      }
      connection.device = dev;
      // Report protocol does not require the 8-byte boot keyboard layout.
      // Parse the descriptor so compact reports and larger key arrays work.
      size_t num_maps = 0;
      esp_hid_raw_report_map_t *maps = nullptr;
      bt_hid::KeyboardReports layouts;
      if (esp_hidh_dev_report_maps_get(dev, &num_maps, &maps) == ESP_OK) {
        for (size_t i = 0; i < num_maps && i < 256; ++i) {
          bool supported = layouts.add_map(i, maps[i].data, maps[i].len);
          ESP_LOGI(TAG, "HID map %u: %u descriptor bytes, keyboard layout %s",
                   unsigned(i), unsigned(maps[i].len), supported ? "supported" : "unsupported");
        }
        // Maps belong to the HID device and must not be freed here.
      }
      if (layouts.empty() || pairing.authentication == Authentication::Failed) {
        if (layouts.empty()) setMessage("Unsupported keyboard HID report descriptor");
        esp_hidh_dev_close(dev);
        return;
      }
      reports_ = std::move(layouts);
      mapper_.resetHeldKeys();
      connection.phase = ConnectionPhase::Authenticating;
      finishPairing();
    } else if (event == ESP_HIDH_INPUT_EVENT) {
      if (param->input.dev == connection.device && connection.connected() && pairing.bonded && !pairing.pending_unpair &&
          param->input.usage == ESP_HID_USAGE_KEYBOARD) {
        processReport(param->input.map_index, param->input.report_id, param->input.data, param->input.length);
      }
    } else if (event == ESP_HIDH_CLOSE_EVENT && param->close.dev == connection.device) {
      owner_.releaseAll();
      mapper_.resetHeldKeys();
      reports_.clear();
      connection.device = nullptr;
      connection.phase = ConnectionPhase::Disconnected;
      activity_ = BluetoothActivity::Idle;
      pairing.passkey = 0;
      connection.retry_at = xTaskGetTickCount() + pdMS_TO_TICKS(10000);
      if (pairing.bonded) setMessage("Keyboard disconnected; waiting to reconnect");
      // ESP-IDF 6 frees the device after this callback, including failed opens.
    }
  }

  void startScan()
  {
    std::lock_guard<std::mutex> lock(mutex_);
    discovery.pending = 3;
    operation_deadline_ = xTaskGetTickCount() + pdMS_TO_TICKS(15000);
    if (esp_bt_gap_start_discovery(ESP_BT_INQ_MODE_GENERAL_INQUIRY,
                                 (SCAN_SECONDS * 100 + 127) / 128, 0) != ESP_OK) scanFinished(1);
    if (!discovery.ready || esp_ble_gap_start_scanning(SCAN_SECONDS) != ESP_OK) scanFinished(2);
  }

  void openKeyboard()
  {
    Peer selected;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      selected = pairing.peer;
      connection.phase = ConnectionPhase::Connecting;
      // A previously bonded keyboard need not emit a new authentication event.
      pairing.authentication = hasBond(selected) ? Authentication::Succeeded : Authentication::Unknown;
      operation_deadline_ = xTaskGetTickCount() + pdMS_TO_TICKS(60000);
      if (selected.transport == ESP_HID_TRANSPORT_BLE) {
        uint32_t pin = 1 + esp_random() % 999999;
        esp_ble_gap_set_security_param(ESP_BLE_SM_SET_STATIC_PASSKEY, &pin, sizeof(pin));
      }
    }
    // BLE discovery/security may block. Keep it off Mongoose and GAP callbacks.
    auto *dev = esp_hidh_dev_open(selected.addr, selected.transport, selected.addr_type);
    std::lock_guard<std::mutex> lock(mutex_);
    if (connection.opening()) {
      connection.device = dev;
      if (!dev) {
        connection.phase = ConnectionPhase::Disconnected;
        activity_ = BluetoothActivity::Idle;
        pairing.passkey = 0;
        connection.retry_at = xTaskGetTickCount() + pdMS_TO_TICKS(10000);
        if (pairing.authentication != Authentication::Failed) setMessage("Could not connect to keyboard");
      }
    }
  }

  void unpairKeyboard()
  {
    std::lock_guard<std::mutex> lock(mutex_);
    esp_err_t err = savePeer(false);
    if (err != ESP_OK) {
      pairing.pending_unpair = false;
      activity_ = BluetoothActivity::Idle;
      setMessage("Could not remove saved pairing");
      return;
    }
    pairing.bonded = false;
    connection.phase = ConnectionPhase::Disconnected;
    owner_.releaseAll();
    mapper_.resetHeldKeys();
    reports_.clear();
    if (connection.device) esp_hidh_dev_close(connection.device);
    if (pairing.peer.transport == ESP_HID_TRANSPORT_BT) {
      err = esp_bt_gap_remove_bond_device(pairing.peer.addr);
    } else {
      err = esp_ble_remove_bond_device(pairing.peer.addr);
    }
    pairing.passkey = 0;
    activity_ = BluetoothActivity::Idle;
    pairing.pending_unpair = false;
    discovery.count = 0;
    setMessage(err == ESP_OK ? "Keyboard unpaired" : "Pairing removed; could not remove Bluetooth bond");
  }

  void run()
  {
    for (;;) {
      BluetoothCommand command;
      if (xQueueReceive(stack.commands, &command, pdMS_TO_TICKS(1000)) == pdTRUE) {
        if (command == BluetoothCommand::Scan) startScan();
        else if (command == BluetoothCommand::Pair) openKeyboard();
        else unpairKeyboard();
      }
      bool reconnect = false;
      {
        std::lock_guard<std::mutex> lock(mutex_);
        TickType_t now = xTaskGetTickCount();
        if ((activity_ == BluetoothActivity::Scanning || connection.opening()) && static_cast<int32_t>(now - operation_deadline_) >= 0) {
          if (activity_ == BluetoothActivity::Scanning) {
            esp_bt_gap_cancel_discovery();
            esp_ble_gap_stop_scanning();
            discovery.pending = 0;
          } else if (connection.device) {
            esp_hidh_dev_close(connection.device);
          }
          connection.phase = ConnectionPhase::Disconnected;
          activity_ = BluetoothActivity::Idle;
          pairing.passkey = 0;
          connection.retry_at = now + pdMS_TO_TICKS(10000);
          setMessage("Bluetooth operation timed out; try again");
        }
        reconnect = pairing.bonded && !connection.connected() && !connection.opening() && !connection.device && !pairing.pending_unpair &&
                    activity_ == BluetoothActivity::Idle && static_cast<int32_t>(now - connection.retry_at) >= 0;
      }
      if (reconnect) openKeyboard();
    }
  }

  esp_err_t startStack()
  {
    esp_bt_controller_config_t controller = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    esp_err_t err = esp_bt_controller_init(&controller);
    if (err != ESP_OK) return err;
    if ((err = esp_bt_controller_enable(ESP_BT_MODE_BTDM)) != ESP_OK) return err;
    if ((err = esp_bluedroid_init()) != ESP_OK) return err;
    if ((err = esp_bluedroid_enable()) != ESP_OK) return err;
    if ((err = esp_bt_gap_register_callback(classicGapCallback)) != ESP_OK) return err;
    if ((err = esp_ble_gap_register_callback(bleGapCallback)) != ESP_OK) return err;
    if ((err = esp_ble_gattc_register_callback(gattCallback)) != ESP_OK) return err;

    esp_bt_io_cap_t classic_io = ESP_BT_IO_CAP_OUT;
    if ((err = esp_bt_gap_set_security_param(ESP_BT_SP_IOCAP_MODE, &classic_io, sizeof(classic_io))) != ESP_OK) return err;
    esp_ble_io_cap_t ble_io = ESP_IO_CAP_OUT;
    esp_ble_auth_req_t auth = ESP_LE_AUTH_REQ_SC_MITM_BOND;
    uint8_t key_size = 16, keys = ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK;
    if ((err = esp_ble_gap_set_security_param(ESP_BLE_SM_IOCAP_MODE, &ble_io, sizeof(ble_io))) != ESP_OK) return err;
    if ((err = esp_ble_gap_set_security_param(ESP_BLE_SM_AUTHEN_REQ_MODE, &auth, sizeof(auth))) != ESP_OK) return err;
    if ((err = esp_ble_gap_set_security_param(ESP_BLE_SM_MAX_KEY_SIZE, &key_size, sizeof(key_size))) != ESP_OK) return err;
    if ((err = esp_ble_gap_set_security_param(ESP_BLE_SM_SET_INIT_KEY, &keys, sizeof(keys))) != ESP_OK) return err;
    if ((err = esp_ble_gap_set_security_param(ESP_BLE_SM_SET_RSP_KEY, &keys, sizeof(keys))) != ESP_OK) return err;
    if ((err = esp_bt_gap_set_device_name("PocketTRS")) != ESP_OK) return err;
    // Previously bonded Classic keyboards may initiate reconnection themselves.
    if ((err = esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_NON_DISCOVERABLE)) != ESP_OK) return err;
    esp_ble_scan_params_t scan = {};
    scan.scan_type = BLE_SCAN_TYPE_ACTIVE;
    scan.own_addr_type = BLE_ADDR_TYPE_PUBLIC;
    scan.scan_filter_policy = BLE_SCAN_FILTER_ALLOW_ALL;
    scan.scan_interval = 0x50;
    scan.scan_window = 0x30;
    scan.scan_duplicate = BLE_SCAN_DUPLICATE_DISABLE;
    if ((err = esp_ble_gap_set_scan_params(&scan)) != ESP_OK) return err;
    esp_hidh_config_t hid = {};
    hid.callback = hidCallback;
    hid.callback_arg = this;
    hid.event_stack_size = 4096;
    return esp_hidh_init(&hid);
  }

  bool begin()
  {
    if (active_ && active_ != this) return false;
    active_ = this;
    loadPeer(); // NVS is already initialized by the application.
    esp_err_t err = startStack();
    if (err == ESP_OK) {
      stack.commands = xQueueCreate(1, sizeof(BluetoothCommand));
      if (!stack.commands || xTaskCreate(workerCallback, "bt_keyb", 6144, this, 2, nullptr) != pdPASS) {
        if (stack.commands) vQueueDelete(stack.commands);
        stack.commands = nullptr;
        err = ESP_ERR_NO_MEM;
      }
    }
    std::lock_guard<std::mutex> lock(mutex_);
    stack.phase = err == ESP_OK ? StackPhase::Ready : StackPhase::Failed;
    if (err != ESP_OK) {
      ESP_LOGE(TAG, "Initialization failed: %s", esp_err_to_name(err));
      setMessage("Bluetooth initialization failed");
    } else {
      ESP_LOGI(TAG, "Classic and BLE keyboard host ready");
    }
    return err == ESP_OK;
  }

  BluetoothStatus status() const
  {
    std::lock_guard<std::mutex> lock(mutex_);
    BluetoothStatus result;
    result.available = stack.phase == StackPhase::Ready;
    result.paired = pairing.bonded;
    result.connected = connection.connected();
    result.name = pairing.bonded ? pairing.peer.name : "";
    result.activity = activity_;
    result.passkey = pairing.passkey;
    result.message = message_;
    for (size_t i = 0; i < discovery.count; ++i) {
      char address[18];
      addressString(discovery.devices[i].addr, address);
      result.found.push_back({address, discovery.devices[i].name, discovery.devices[i].rssi});
    }
    std::sort(result.found.begin(), result.found.end(),
              [](const BluetoothDevice &a, const BluetoothDevice &b) { return a.rssi > b.rssi; });
    return result;
  }

  void request(BluetoothCommand command, const std::string &address)
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stack.phase != StackPhase::Ready) return;
    if (activity_ != BluetoothActivity::Idle || pairing.pending_unpair ||
        (command != BluetoothCommand::Unpair && connection.opening())) {
      setMessage("Bluetooth is busy");
      return;
    }
    if (command == BluetoothCommand::Scan && !pairing.bonded && !connection.device) {
      discovery.count = 0;
      activity_ = BluetoothActivity::Scanning;
      setMessage("");
    } else if (command == BluetoothCommand::Pair && !pairing.bonded && !connection.device) {
      bool selected = false;
      for (size_t i = 0; i < discovery.count; ++i) {
        char text[18];
        addressString(discovery.devices[i].addr, text);
        if (address == text) {
          pairing.peer = discovery.devices[i];
          selected = true;
          break;
        }
      }
      if (!selected) {
        setMessage("Select a keyboard from the latest scan");
        return;
      }
      activity_ = BluetoothActivity::Pairing;
      pairing.passkey = 0;
      setMessage("");
    } else if (command == BluetoothCommand::Unpair && pairing.bonded) {
      pairing.pending_unpair = true;
      activity_ = BluetoothActivity::Pairing;
    } else {
      setMessage(pairing.bonded ? "Unpair the current keyboard first" : "No keyboard paired");
      return;
    }
    if (xQueueSend(stack.commands, &command, 0) != pdTRUE) {
      pairing.pending_unpair = false;
      activity_ = BluetoothActivity::Idle;
      setMessage("Bluetooth is busy");
    }
  }

};

BluetoothKeyboard::Impl *BluetoothKeyboard::Impl::active_ = nullptr;

} // namespace keyb
#else
namespace keyb { struct BluetoothKeyboard::Impl {}; }
#endif

namespace keyb {

BluetoothKeyboard::BluetoothKeyboard(KeyboardController &controller)
    : Keyboard(controller, KeyboardId::Bluetooth, RepeatMode::Synthesized) {}
BluetoothKeyboard::~BluetoothKeyboard() = default;

bool BluetoothKeyboard::begin()
{
#if KEYB_BLUETOOTH_ENABLED
  if (impl_) return impl_->status().available;
  impl_ = std::make_unique<Impl>(*this);
  return impl_->begin();
#else
  return false;
#endif
}

void BluetoothKeyboard::setLayout(LayoutId layout) { layout_.store(layout); }

BluetoothStatus BluetoothKeyboard::status() const
{
#if KEYB_BLUETOOTH_ENABLED
  if (impl_) return impl_->status();
#endif
  return {};
}

void BluetoothKeyboard::request(BluetoothCommand command, const std::string &address)
{
#if KEYB_BLUETOOTH_ENABLED
  if (impl_) impl_->request(command, address);
#else
  (void)command;
  (void)address;
#endif
}

} // namespace keyb
