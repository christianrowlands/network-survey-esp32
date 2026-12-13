idf_component_register(
    SRCS "conn_track.c" "gap.c" "gap_adv.c" "gap_conns.c" "gap_link.c" "gatt_svc.c" "pairing.c"
         "pairing_policy.c" "pairing_store.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES board bt esp_app_format ns_proto
)
