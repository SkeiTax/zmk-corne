#include <zmk/events/endpoint_changed.h>
#include <zmk/events/keycode_state_changed.h>
#include <zmk/events/layer_state_changed.h>
#include <zmk/events/position_state_changed.h>

// Register before ZMK resolves positions and sends HID reports. The listener
// itself lives with the state it protects in dynamic_macro.c.
ZMK_SUBSCRIPTION(dm_interrupt, zmk_position_state_changed);
ZMK_SUBSCRIPTION(dm_interrupt, zmk_layer_state_changed);
ZMK_SUBSCRIPTION(dm_interrupt, zmk_keycode_state_changed);
ZMK_SUBSCRIPTION(dm_interrupt, zmk_endpoint_changed);
