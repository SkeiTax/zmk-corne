# Subscribe to physical presses before the keymap invokes BT_Print.
target_sources(app PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/levels.c
  ${CMAKE_CURRENT_SOURCE_DIR}/print.c
  ${CMAKE_CURRENT_SOURCE_DIR}/usb.c)

# Keep ZMK v0.3's local battery comparison separate from the level published over BLE.
target_link_options(zephyr_interface INTERFACE
  -Wl,--wrap=bt_bas_get_battery_level
  -Wl,--wrap=bt_bas_set_battery_level
  -Wl,--wrap=usb_hid_register_device
  -Wl,--wrap=zmk_split_transport_central_peripheral_event_handler)
