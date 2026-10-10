# Dual-mode CMakeLists.txt for esp_compat.h: the ESP-IDF error, logging, heap
# and timer shims the portable libraries use off-target. Header-only.
#
# Under ESP-IDF the header is empty and the libraries only include it outside
# ESP_PLATFORM, so nothing requires this component there; it is registered
# because the firmware's scan of libs/ finds it.
#
# Define ESP_COMPAT_FROZEN_CLOCK on a consumer to freeze esp_timer_get_time()
# at 0 (tests/ does).

if(DEFINED IDF_PATH)
    idf_component_register(INCLUDE_DIRS "include")
else()
    add_library(esp_compat INTERFACE)
    add_library(SimRacing::EspCompat ALIAS esp_compat)
    target_include_directories(esp_compat INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
endif()
