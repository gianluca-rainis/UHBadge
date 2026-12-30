cmake_minimum_required(VERSION 3.13...3.27)

set(PICO_SDK_PATH ${CMAKE_CURRENT_SOURCE_DIR}/pico-sdk)

set(PICO_BOARD pico2_w)

list(APPEND PICO_BOARD_HEADER_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/boards)

include(${PICO_SDK_PATH}/external/pico_sdk_import.cmake)

project(UHBadge C CXX ASM)

pico_sdk_init()

add_executable(UHBadge
	main.c
	firmware.c
	ui/framebuffer.c
	ui/eink.c
	ui/ui.c
	tools/badgeData.c
	tools/ble.c
	tools/buttons.c
	tools/console.c
	tools/contactExchange.c
	tools/contactsData.c
	tools/crashGuard.c
	tools/diskio.c
	tools/json.c
	tools/nfc.c
	tools/qrRender.c
	tools/radio.c
	tools/sd.c
	tools/settings.c
	tools/storage.c
	tools/sdStructure.c
	tools/textEdit.c
	tools/wifi.c
	tools/wifiNetworks.c
	lib/fatfs/ff.c
	lib/fatfs/ffunicode.c
	lib/qrCodeGen/qrcodegen.c
)

target_include_directories(UHBadge PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
	${CMAKE_CURRENT_SOURCE_DIR}/lib/fatfs
	${CMAKE_CURRENT_SOURCE_DIR}/lib/qrcodegen
)

target_link_libraries(UHBadge
    pico_stdlib
    hardware_spi
    hardware_gpio
	hardware_i2c
	hardware_watchdog
	pico_cyw43_arch_lwip_poll
	pico_btstack_ble
    pico_btstack_cyw43
)

pico_enable_stdio_usb(UHBadge 1)
pico_enable_stdio_uart(UHBadge 1)

pico_add_extra_outputs(UHBadge)
