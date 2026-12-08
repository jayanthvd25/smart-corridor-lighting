idf_component_register(
    SRCS "test.c" "main.c"
    INCLUDE_DIRS "."
    REQUIRES driver esp_timer
)