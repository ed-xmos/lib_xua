# Host (x86/ARM) unit tests for the hardware independent parts of lib_xua.
# Usage: make -C tests/host_unit_tests        (builds and runs)

LIB   := ../../lib_xua/src
SRCS  := $(LIB)/fifo/xua_pkt_fifo.c \
         $(LIB)/stream/xua_stream.c \
         $(LIB)/clocking/xua_feedback.c \
         $(LIB)/usb/xua_usb_desc.c $(LIB)/usb/xua_usb_device.c \
         $(LIB)/usb/xua_uac2_desc.c $(LIB)/usb/xua_dfu_desc.c $(LIB)/usb/xua_volume.c \
         $(LIB)/usb/xua_uac1_desc.c \
         main.c test_pkt_fifo.c test_stream.c test_feedback.c test_threaded.c test_descriptors.c test_volume.c test_uac1.c
INC   := -I. -I$(LIB)/../api -I$(LIB)/fifo -I$(LIB)/stream -I$(LIB)/clocking -I$(LIB)/usb
CFLAGS ?= -O1 -g -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all
BUILD := build

.PHONY: all run clean
all: run

$(BUILD)/xua_host_tests: $(SRCS) $(wildcard *.h) $(wildcard $(LIB)/*/*.h)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(INC) $(SRCS) -o $@ -lm -lpthread

run: $(BUILD)/xua_host_tests
	./$(BUILD)/xua_host_tests

clean:
	rm -rf $(BUILD)
