set(srcs "board.c")
if(CONFIG_NS_BOARD_FUEL_GAUGE_AXP2602)
    list(APPEND srcs "battery_axp2602.c")
endif()

idf_component_register(
    SRCS ${srcs}
    INCLUDE_DIRS "include"
    REQUIRES ns_proto
    PRIV_REQUIRES esp_adc esp_driver_gpio esp_driver_i2c esp_hw_support esp_timer
)
