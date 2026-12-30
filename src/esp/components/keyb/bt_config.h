#pragma once
#include "sdkconfig.h"

#if defined(CONFIG_TRS_IO_PP) && !defined(CONFIG_MINI_TRS) && \
    defined(CONFIG_BT_HID_HOST_ENABLED) && defined(CONFIG_BT_BLE_ENABLED)
#define KEYB_BLUETOOTH_ENABLED 1
#else
#define KEYB_BLUETOOTH_ENABLED 0
#endif
