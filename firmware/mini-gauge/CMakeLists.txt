# The following lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.5)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

add_compile_options(-Wno-format)
project(mini_gauge)

if(CONFIG_SPIRAM_RODATA)
    message(FATAL_ERROR "Keep boot assets in flash: use tools/build_firmware.py or disable SPIRAM_XIP_FROM_PSRAM and SPIRAM_RODATA in sdkconfig.")
endif()

# Compile the targeted upstream ACL fix inside this build, without modifying
# another project's ESP-IDF checkout. This also covers direct idf.py builds.
if(CONFIG_BT_BLUEDROID_ENABLED)
    set(ACL_ORIGINAL "$ENV{IDF_PATH}/components/bt/host/bluedroid/hci/packet_fragmenter.c")
    set(ACL_PREPARE "${CMAKE_CURRENT_LIST_DIR}/../../tools/prepare_bluetooth_fragmenter.py")
    set(ACL_FIXED "${CMAKE_BINARY_DIR}/sdk-overrides/packet_fragmenter.c")
    execute_process(COMMAND "${PYTHON}" "${ACL_PREPARE}" --source "${ACL_ORIGINAL}" --output "${ACL_FIXED}"
        RESULT_VARIABLE ACL_RESULT)
    if(NOT ACL_RESULT EQUAL 0)
        message(FATAL_ERROR "Could not prepare the verified Bluedroid ACL correction")
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ACL_ORIGINAL}" "${ACL_PREPARE}")
    idf_component_get_property(BT_LIBRARY bt COMPONENT_LIB)
    get_target_property(BT_SOURCES ${BT_LIBRARY} SOURCES)
    set(ACL_REPLACED FALSE)
    set(BT_FIXED_SOURCES "")
    foreach(BT_SOURCE IN LISTS BT_SOURCES)
        if(BT_SOURCE MATCHES "(^|/)hci/packet_fragmenter\\.c$")
            list(APPEND BT_FIXED_SOURCES "${ACL_FIXED}")
            set(ACL_REPLACED TRUE)
        else()
            list(APPEND BT_FIXED_SOURCES "${BT_SOURCE}")
        endif()
    endforeach()
    if(NOT ACL_REPLACED)
        message(FATAL_ERROR "Bluedroid source layout changed; cannot verify ACL correction")
    endif()
    set_property(TARGET ${BT_LIBRARY} PROPERTY SOURCES ${BT_FIXED_SOURCES})
endif()
