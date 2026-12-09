# The screen is built only for boards that have one; others get the no-op
# inline functions in display.h. Requirements are listed unconditionally:
# ESP-IDF resolves them before the board's Kconfig values are known. LVGL
# comes from idf_component.yml, only for boards with a screen.
if(CONFIG_NS_BOARD_HAS_DISPLAY)
    set(srcs "display.c" "display_lcd.c" "display_view.c" "display_model.c" "heard.c"
             "display_heartbeat.c" "heartbeat_model.c"
             "display_model_status.c" "display_model_pages.c" "display_model_power.c"
             "display_format.c" "display_stats.c" "display_sample.c"
             "screen_ctl.c" "display_power.c" "display_lvgl_mem.c" "display_wake.c")
else()
    set(srcs)
endif()

idf_component_register(
    SRCS ${srcs}
    INCLUDE_DIRS "include"
    REQUIRES ns_proto ui_io power
    PRIV_REQUIRES board gatt_server link ota sniffer gps channel_planner esp_app_format esp_lcd esp_driver_spi
                  esp_driver_gpio esp_timer esp_rom
)

# LVGL's allocator lives in display_lvgl_mem.c. Nothing outside LVGL calls it,
# so keep the linker from dropping it before LVGL asks for it.
if(CONFIG_NS_BOARD_HAS_DISPLAY AND CONFIG_LV_USE_CUSTOM_MALLOC)
    foreach(sym lv_mem_init lv_mem_deinit lv_mem_add_pool lv_mem_remove_pool lv_malloc_core
                lv_realloc_core lv_free_core lv_mem_monitor_core lv_mem_test_core)
        target_link_libraries(${COMPONENT_LIB} INTERFACE "-u ${sym}")
    endforeach()
endif()
