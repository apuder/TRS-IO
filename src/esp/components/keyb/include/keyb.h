
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif
void init_bt(void);
#ifdef __cplusplus
}
#endif

// Complete set of held FabGL virtual keys from the Bluetooth keyboard.
// An empty set releases its keys without releasing keys held on PS/2.
void keyb_bt_keys(const uint16_t *keys, size_t count);

// The TRS-LIB configuration UI consumes both keyboards through this path.
// Reading is nonblocking: returns a TRS-LIB key/character or -1 if empty.
void keyb_begin_configuration();
void keyb_end_configuration();
int keyb_read_configuration_key();

struct mg_connection;
struct mg_http_message;
bool bt_handle_http(struct mg_connection *c, struct mg_http_message *message);

void check_keyb();
void set_keyb_layout();
void reset_keyb();
void init_keyb();
