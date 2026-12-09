# power_policy.c is pure C (host tested in test/host/power). power.c builds for
# every board: without CONFIG_NS_POWER_OFF its wake check does nothing.
idf_component_register(
    SRCS "power.c" "power_policy.c" "power_trace.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES nvs_flash esp_driver_gpio esp_hw_support esp_system esp_timer gatt_server gps link ui_io
)
