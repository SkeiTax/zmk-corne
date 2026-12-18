if(CONFIG_SHIELD_CORNE_LEFT)
  if(CONFIG_DT_HAS_ZMK_BEHAVIOR_BATTERY_PRINT_ENABLED)
    add_subdirectory(src/battery)
  endif()

  # Interrupt playback before a physical keystroke reaches ZMK's HID listener.
  target_sources(app PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/interrupt.c)

  # Module libraries follow app in the link order, so capture sees Caps Word
  # and hold-tap decisions exactly as delivered to the HID listener.
  zephyr_library_named(corne_dynamic_macro)
  zephyr_library_include_directories(include ${APPLICATION_SOURCE_DIR}/include)
  zephyr_library_sources(src/dynamic_macro.c src/sequence.c)
endif()
