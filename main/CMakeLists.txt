
idf_component_register(
    SRCS
        "main.cpp"

    INCLUDE_DIRS
        "."

    REQUIRES
        esp-sr
        led_strip
        esp_driver_i2s
)
