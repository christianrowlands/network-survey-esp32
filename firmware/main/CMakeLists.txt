idf_component_register(
    SRCS "app_main.c" "board_desc.c" "pairing_cmds.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES board ble_sniffer display gatt_server gps link ota power sniffer ui_io nvs_flash esp_app_format espcoredump
                  aggregator channel_planner dot11_parser
)

# Keep the board marker (board_desc.c) in the image: nothing references it, so
# the linker would otherwise drop it and sign_release.py would refuse the image.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u ns_board_desc")
