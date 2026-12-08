set(LIB_NAME lib_xua)
set(LIB_VERSION 5.5.0)
set(LIB_INCLUDES api
                 src
                 src/core
                 src/fifo
                 src/stream
                 src/clocking
                 src/buffer
                 src/legacy
                 src/usb
                 src/dfu
                 src/core/user
                 src/core/user/audiostream
                 src/core/user/audiohw
                 src/core/user/hostactive
                 src/core/user/suspend)

set(LIB_OPTIONAL_HEADERS    xua_conf.h
                            xua_conf_globals.h
                            xua_conf_declarations.h
                            xua_conf_cores.h
                            xua_conf_tasks.h
                            xua_conf_dfu.h
                            static_hid_report.h
                            xua_user_descriptors_incl.h
                            xua_user_descriptors_decl.h
                            xua_user_descriptors_content.h
                            xua_user_endpoint_init.h
                            xua_user_ep0_decl.h
                            xua_user_ep0_handler.h
                            )

set(LIB_DEPENDENT_MODULES "lib_locks(2.4.0)"
                          "lib_logging(3.4.0)"
                          "lib_sw_pll(2.4.1)"
                          "lib_xassert(4.3.2)"
                                                    "lib_xud(4.0.1)"
                          "lib_dfu(2.1.0)")

set(LIB_COMPILER_FLAGS -O3
                       -fasm-linenum
                       -fcomment-asm
                       -g
                       -Wall)

if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    list(APPEND LIB_COMPILER_FLAGS -DXASSERT_ENABLE_ASSERTIONS=1
                                   -DXASSERT_ENABLE_DEBUG=1
                                   -DXASSERT_ENABLE_LINE_NUMBERS=1)
else()
    list(APPEND LIB_COMPILER_FLAGS -DXASSERT_ENABLE_ASSERTIONS=0
                                   -DXASSERT_ENABLE_DEBUG=0
                                   -DXASSERT_ENABLE_LINE_NUMBERS=0)
endif()

if(ENABLE_I2S_TIMING_CHECK)
    list(APPEND LIB_COMPILER_FLAGS -D_XUA_ENABLE_I2S_TIMING_CHECK=1)
endif()

# Control path code: optimise for size
set(LIB_COMPILER_FLAGS_xua_ep0.c ${LIB_COMPILER_FLAGS} -Os -mno-dual-issue)
set(LIB_COMPILER_FLAGS_xua_uac2_requests.c ${LIB_COMPILER_FLAGS} -Os -mno-dual-issue)
set(LIB_COMPILER_FLAGS_xua_uac2_desc.c ${LIB_COMPILER_FLAGS} -Os -mno-dual-issue)
set(LIB_COMPILER_FLAGS_xua_usb_desc.c ${LIB_COMPILER_FLAGS} -Os -mno-dual-issue)
set(LIB_COMPILER_FLAGS_xua_usb_device.c ${LIB_COMPILER_FLAGS} -Os -mno-dual-issue)
set(LIB_COMPILER_FLAGS_xua_volume.c ${LIB_COMPILER_FLAGS} -Os -mno-dual-issue)

XMOS_REGISTER_MODULE()
