cmake_minimum_required(VERSION 3.22)
project(controller_native LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
option(SANITIZE "Enable address/undefined sanitizers" ON)
add_library(controller ../components/controller/policy.cpp ../components/controller/firmware_update.cpp ../components/controller/auto_journal.cpp ../components/controller/json.cpp
    ../components/controller/protocol.cpp ../components/controller/reliability.cpp ../components/controller/http_decoder.cpp ../components/controller/client.cpp)
target_include_directories(controller PUBLIC ../components/controller/include)
target_compile_options(controller PRIVATE -Wall -Wextra -Werror -Wpedantic)
if(SANITIZE AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(controller PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(controller PUBLIC -fsanitize=address,undefined)
endif()
enable_testing()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    foreach(header esp_tls.h esp_crt_bundle.h mbedtls/platform_util.h esp_wifi.h lwip/dns.h lwip/tcpip.h)
        file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/transport-sdk/${header}"
            CONTENT "#include \"transport_sdk_stubs.hpp\"\n")
    endforeach()
    add_executable(transport_runtime_tests transport_runtime_tests.cpp ../main/fleet_transport.cpp ../main/network_recovery.cpp)
    target_include_directories(transport_runtime_tests PRIVATE . ../main "${CMAKE_CURRENT_BINARY_DIR}/transport-sdk" "${CMAKE_CURRENT_BINARY_DIR}/runtime-sdk")
    target_link_libraries(transport_runtime_tests PRIVATE controller)
    target_compile_options(transport_runtime_tests PRIVATE -Wall -Wextra -Werror -Wpedantic)
    foreach(scenario success buffered_response partial_io slow_progress
            clock wifi allocation_failure dns_timeout tls_timeout connect_error certificate_failure
            headers_timeout body_timeout read_timeout partial_response read_error
            recovery_success recovery_queue_failure recovery_disconnect_failure recovery_provisioning recovery_ota recovery_fault recovery_disconnected)
        add_test(NAME transport_${scenario} COMMAND transport_runtime_tests ${scenario})
    endforeach()
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_executable(tesla_worker_tests tesla_worker_tests.cpp ../main/tesla.cpp)
    target_include_directories(tesla_worker_tests PRIVATE . ../main "${CMAKE_CURRENT_BINARY_DIR}/runtime-sdk")
    target_link_libraries(tesla_worker_tests PRIVATE controller)
    target_compile_options(tesla_worker_tests PRIVATE -Wall -Wextra -Werror -Wpedantic)
    target_link_options(tesla_worker_tests PRIVATE -Wl,--wrap=time -Wl,--wrap=gmtime_r)
    foreach(scenario unsent ambiguous certificate server off ota month_rollover visibility clock_streak)
        add_test(NAME worker_${scenario} COMMAND tesla_worker_tests ${scenario})
    endforeach()
    add_executable(outage_worker_tests outage_worker_tests.cpp ../main/tesla.cpp)
    target_include_directories(outage_worker_tests PRIVATE . ../main "${CMAKE_CURRENT_BINARY_DIR}/runtime-sdk")
    target_link_libraries(outage_worker_tests PRIVATE controller)
    target_compile_options(outage_worker_tests PRIVATE -Wall -Wextra -Werror -Wpedantic)
    target_link_options(outage_worker_tests PRIVATE -Wl,--wrap=time)
    foreach(scenario connect_48h clock_48h server_8h certificate_8h ambiguous_36h retry_after retry_with_clock_loss)
        add_test(NAME outage_${scenario} COMMAND outage_worker_tests ${scenario})
    endforeach()
    add_test(NAME worker_steady_31d COMMAND outage_worker_tests steady_31d)
    foreach(header esp_wifi.h esp_netif.h esp_event.h esp_netif_sntp.h mbedtls/platform_util.h)
        file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/wifi-sdk/${header}"
            CONTENT "#include \"wifi_runtime_sdk.hpp\"\n")
    endforeach()
    add_executable(wifi_runtime_tests wifi_runtime_tests.cpp ../main/network.cpp)
    target_include_directories(wifi_runtime_tests PRIVATE . ../main "${CMAKE_CURRENT_BINARY_DIR}/wifi-sdk" "${CMAKE_CURRENT_BINARY_DIR}/runtime-sdk")
    target_link_libraries(wifi_runtime_tests PRIVATE controller)
    target_compile_options(wifi_runtime_tests PRIVATE -Wall -Wextra -Werror -Wpedantic)
    add_test(NAME wifi_reconnect_and_sync COMMAND wifi_runtime_tests)
endif()
add_executable(controller_tests test_main.cpp firmware_update_tests.cpp policy_tests.cpp outage_policy_tests.cpp auto_journal_tests.cpp protocol_tests.cpp reliability_tests.cpp client_tests.cpp control_tests.cpp autonomy_tests.cpp)
target_link_libraries(controller_tests PRIVATE controller)
target_compile_options(controller_tests PRIVATE -Wall -Wextra -Werror -Wpedantic)
add_test(NAME controller_tests COMMAND controller_tests)
add_executable(bench_relay_tests test_bench_relay.cpp)
target_include_directories(bench_relay_tests PRIVATE ../main)
target_compile_options(bench_relay_tests PRIVATE -Wall -Wextra -Werror -Wpedantic)
if(SANITIZE AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(bench_relay_tests PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(bench_relay_tests PRIVATE -fsanitize=address,undefined)
endif()
add_test(NAME bench_relay_tests COMMAND bench_relay_tests)

# Compile the production entrypoint and board adapter unchanged against test-only
# SDK declarations. GNU-compatible time wrapping supplies deterministic UTC.
# Each scenario is a separate process so no previous boot's RAM is retained.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    set(runtime_sdk_headers
        freertos/FreeRTOS.h freertos/semphr.h freertos/queue.h driver/gpio.h nvs.h
        esp_timer.h esp_task_wdt.h esp_heap_caps.h esp_psram.h esp_system.h esp_random.h esp_err.h)
    foreach(header IN LISTS runtime_sdk_headers)
        file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/runtime-sdk/${header}"
            CONTENT "#include \"runtime_sdk_stubs.hpp\"\n")
    endforeach()
    foreach(header nvs_flash.h esp_app_desc.h esp_wifi.h mbedtls/pkcs5.h mbedtls/md.h mbedtls/x509_crt.h mbedtls/pk.h
            mbedtls/platform_util.h mbedtls/sha256.h driver/usb_serial_jtag.h esp_netif.h esp_sntp.h esp_mac.h)
        file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/profile-sdk/${header}"
            CONTENT "#include \"profile_sdk_stubs.hpp\"\n")
    endforeach()
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/profile-sdk/esp_https_server.h"
        CONTENT "#include \"management_sdk_stubs.hpp\"\n")
    add_executable(profile_runtime_tests profile_runtime_tests.cpp management_runtime_tests.cpp
        ../main/storage.cpp ../main/usb.cpp ../main/management.cpp ../main/fleet_transport.cpp)
    target_include_directories(profile_runtime_tests PRIVATE . ../main "${CMAKE_CURRENT_BINARY_DIR}/profile-sdk"
        "${CMAKE_CURRENT_BINARY_DIR}/runtime-sdk" "${CMAKE_CURRENT_BINARY_DIR}/transport-sdk")
    target_compile_features(profile_runtime_tests PRIVATE cxx_std_20)
    target_compile_options(profile_runtime_tests PRIVATE -Wall -Wextra -Werror -Wpedantic)
    target_link_libraries(profile_runtime_tests PRIVATE controller)
    add_test(NAME profile_runtime_tests COMMAND profile_runtime_tests)
    add_executable(firmware_runtime_tests runtime_tests.cpp ../main/app.cpp ../main/auto_state.cpp)
    target_include_directories(firmware_runtime_tests PRIVATE . ../main "${CMAKE_CURRENT_BINARY_DIR}/runtime-sdk")
    target_link_libraries(firmware_runtime_tests PRIVATE controller)
    target_compile_options(firmware_runtime_tests PRIVATE -Wall -Wextra -Werror -Wpedantic)
    target_link_options(firmware_runtime_tests PRIVATE -Wl,--wrap=time)
    foreach(scenario tesla_stack_reservation ota_abort_dwell ota_user_off boot armed_boot asleep_boot disabled uncommissioned dry_run
            latch_failure setup_failure usb_task_failure firmware_task_failure storage_failure allocation_monitor_failure
            queue_creation_failure psram_failure
            watchdog_add_failure queue_overflow lease_expiry gpio_failure off_during_io
            control_deadline watchdog_feed_failure recoverable_allocation)
        add_test(NAME runtime_${scenario} COMMAND firmware_runtime_tests ${scenario})
    endforeach()
    foreach(scenario held_boot held_asleep_boot held_outage held_off held_control_deadline)
        add_test(NAME runtime_${scenario} COMMAND firmware_runtime_tests ${scenario})
    endforeach()
    foreach(scenario held_saved_home held_saved_away held_saved_disabled held_saved_dry_run
            held_saved_watchdog held_saved_corrupt held_saved_fault_clear held_commit_blocked held_commit_failure
            held_off_pending held_storage_task_failure held_config_swap)
        add_test(NAME runtime_${scenario} COMMAND firmware_runtime_tests ${scenario})
    endforeach()
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    foreach(header esp_ota_ops.h esp_secure_boot.h esp_app_desc.h)
        file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/runtime-sdk/${header}"
            CONTENT "#include \"ota_runtime_sdk.hpp\"\n")
    endforeach()
    add_executable(ota_runtime_tests ota_runtime_tests.cpp ../main/ota.cpp)
    target_include_directories(ota_runtime_tests PRIVATE . ../main "${CMAKE_CURRENT_BINARY_DIR}/runtime-sdk")
    target_link_libraries(ota_runtime_tests PRIVATE controller)
    target_compile_options(ota_runtime_tests PRIVATE -Wall -Wextra -Werror -Wpedantic)
    target_compile_definitions(ota_runtime_tests PRIVATE CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=1
        CONFIG_SECURE_SIGNED_ON_UPDATE_NO_SECURE_BOOT=1 CONFIG_SECURE_SIGNED_APPS_RSA_SCHEME=1
        CONFIG_SECURE_BOOT=0 CONFIG_BOOTLOADER_APP_ANTI_ROLLBACK=0)
    foreach(scenario success early_begin full_slot begin_failure write_failure signature_failure select_failure
        timeout off_during_write off_after_select boot_success boot_fault boot_timeout boot_missing_profile boot_task_failure boot_confirm_failure)
        add_test(NAME ota_${scenario} COMMAND ota_runtime_tests ${scenario})
    endforeach()
endif()
