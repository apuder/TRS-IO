idf_component_register(SRCS "keyb.cpp" "keyboard.cpp" "keyboard_controller.cpp"
                            "trs_keyboard_matrix.cpp" "ps2_keyboard.cpp"
                            "bt.cpp" "bt_hid.cpp" "bt_layout.cpp" "bt_http.cpp"
                       INCLUDE_DIRS "include"
                       REQUIRES main ptrs FabGL TRS-LIB
                                esp_hal_wdt bt esp_hid nvs_flash trs-io)
