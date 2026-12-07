# link_frame.c, link_ring.c, link_shut.c, link_tune.c, link_conn_policy.c,
# link_stream.c and link_orphan.c are pure C (host tested in test/host/link,
# link_shut, link_tune and link_stream).
idf_component_register(
    SRCS "link.c" "link_control.c" "link_session.c" "link_gatt.c" "link_sink.c" "link_sink_raw.c"
         "link_clock.c" "link_frame.c" "link_ring.c" "link_stream.c" "link_orphan.c" "link_shut.c"
         "link_send.c" "link_conn.c" "link_alloc.c" "link_tune.c" "link_conn_policy.c"
    INCLUDE_DIRS "include"
    REQUIRES ns_proto esp_common
    PRIV_REQUIRES board bt esp_app_format esp_timer gatt_server
)
