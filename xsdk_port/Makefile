XSDK_ROOT ?= $(HOME)/xsdk
TOOLCHAIN ?= $(HOME)/xsdk-gcc/bin/powerpc-xsdk-elf-
PYTHON ?= python3
CC := $(TOOLCHAIN)gcc
OBJDUMP := $(TOOLCHAIN)objdump
BUILD ?= $(HOME)/bt360-upgrade-build
OUTPUT_DIR ?= build
BASE := 0x91440000

BT_SRC := ../third_party/btstack/src
SBC_SRC := ../third_party/btstack/3rd-party/bluedroid/encoder/srce
INCLUDES := -I. -I../src -I../src/compat -I$(BT_SRC) -I$(BT_SRC)/classic -I$(BT_SRC)/ble \
	-I$(BT_SRC)/ble/gatt-service -I$(BT_SRC)/mesh -I$(BT_SRC)/le-audio \
	-I../third_party/btstack/3rd-party/bluedroid/encoder/include
CFLAGS := -mcpu=cell -msoft-float -mno-altivec -fno-pic -fno-builtin -fno-tree-loop-distribute-patterns \
	-fshort-wchar -std=gnu17 -O2 -Wall -Wextra -Werror -DBT360_XSDK -D_XBOX -DNDEBUG $(INCLUDES)
BT_CFLAGS := $(filter-out -Werror,$(CFLAGS)) -Wno-error -MMD -MP
CFLAGS += -MMD -MP

BTSTACK_SOURCES := \
	$(BT_SRC)/btstack_linked_list.c $(BT_SRC)/btstack_memory.c $(BT_SRC)/btstack_memory_pool.c \
	$(BT_SRC)/btstack_ring_buffer.c $(BT_SRC)/btstack_run_loop.c $(BT_SRC)/btstack_run_loop_base.c \
	$(BT_SRC)/btstack_util.c $(BT_SRC)/btstack_tlv.c $(BT_SRC)/btstack_crypto.c \
	$(BT_SRC)/btstack_hid_parser.c $(BT_SRC)/ad_parser.c $(BT_SRC)/hci.c $(BT_SRC)/hci_cmd.c \
	$(BT_SRC)/hci_event.c $(BT_SRC)/hci_event_builder.c $(BT_SRC)/hci_dump.c $(BT_SRC)/l2cap.c \
	$(BT_SRC)/l2cap_signaling.c $(BT_SRC)/classic/btstack_link_key_db_tlv.c \
	$(BT_SRC)/classic/sdp_util.c $(BT_SRC)/classic/sdp_client.c $(BT_SRC)/classic/sdp_server.c \
	$(BT_SRC)/classic/hid_host.c $(BT_SRC)/classic/avdtp.c $(BT_SRC)/classic/avdtp_acceptor.c \
	$(BT_SRC)/classic/avdtp_initiator.c $(BT_SRC)/classic/avdtp_source.c $(BT_SRC)/classic/avdtp_util.c \
	$(BT_SRC)/classic/a2dp.c $(BT_SRC)/classic/a2dp_source.c $(BT_SRC)/classic/btstack_sbc_encoder_bluedroid.c \
	$(SBC_SRC)/sbc_analysis.c $(SBC_SRC)/sbc_dct.c $(SBC_SRC)/sbc_dct_coeffs.c $(SBC_SRC)/sbc_encoder.c \
	$(SBC_SRC)/sbc_enc_bit_alloc_mono.c $(SBC_SRC)/sbc_enc_bit_alloc_ste.c $(SBC_SRC)/sbc_enc_coeffs.c \
	$(SBC_SRC)/sbc_packing.c $(BT_SRC)/ble/att_dispatch.c $(BT_SRC)/ble/gatt_client.c \
	$(BT_SRC)/ble/gatt_service_client.c $(BT_SRC)/ble/le_device_db_tlv.c $(BT_SRC)/ble/sm.c \
	$(BT_SRC)/ble/gatt-service/hids_host.c $(BT_SRC)/ble/gatt-service/battery_service_client.c \
	$(BT_SRC)/classic/avrcp.c $(BT_SRC)/classic/avrcp_controller.c $(BT_SRC)/classic/avrcp_target.c

PLUGIN_SOURCES := \
	../src/bt360_log.c ../src/bt360_detour.c ../src/bt360_remap.c ../src/bt360_xinput.c \
	../src/bt360_hid_parse.c ../src/bt360_usb_hid.c ../src/hci_transport_xb360.c \
	../src/btstack_port_xb360.c ../src/bt360_host.c ../src/bt360_lang.c ../src/bt360_audio.c \
	../src/main.c compat.c
SOURCES := $(PLUGIN_SOURCES) $(BTSTACK_SOURCES)
OBJECTS := $(SOURCES:%.c=$(BUILD)/obj/%.o)

IMPORT_DIR := $(BUILD)/imports
IMPORT_NAMES := $(shell $(PYTHON) $(XSDK_ROOT)/tools/gen_imports.py --list imports.txt)
IMPORT_OBJECTS := $(addprefix $(IMPORT_DIR)/,$(addsuffix .o,$(IMPORT_NAMES)))
.SECONDARY: $(addprefix $(IMPORT_DIR)/,$(addsuffix .S,$(IMPORT_NAMES)))
.SECONDARY: $(OBJECTS)

.PHONY: all runtime imports
all: $(OUTPUT_DIR)/bt360.xex

runtime:
	$(MAKE) -C $(XSDK_ROOT) build/libxsdk_plugin.a

imports: $(IMPORT_DIR)/.generated

$(IMPORT_DIR)/.generated: imports.txt $(XSDK_ROOT)/tools/gen_imports.py
	mkdir -p $(IMPORT_DIR)
	$(PYTHON) $(XSDK_ROOT)/tools/gen_imports.py imports.txt $(IMPORT_DIR)
	touch $@

$(IMPORT_DIR)/%.S: $(IMPORT_DIR)/.generated
	@test -f $@

$(BUILD)/obj/%.o: %.c
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/obj/../third_party/btstack/%.o: ../third_party/btstack/%.c
	mkdir -p $(@D)
	$(CC) $(BT_CFLAGS) -c $< -o $@

$(IMPORT_DIR)/%.o: $(IMPORT_DIR)/%.S $(IMPORT_DIR)/.generated
	$(CC) -mcpu=cell -Wa,-mregnames -msoft-float -mno-altivec -c $< -o $@

$(BUILD)/bt360.elf: $(OBJECTS) $(IMPORT_OBJECTS) $(IMPORT_DIR)/.generated | runtime
	$(CC) -static -nostdlib -T $(XSDK_ROOT)/src/xsdk_plugin.ld -Wl,--defsym=xsdk_plugin_base=$(BASE) \
		-Wl,-Map,$(BUILD)/bt360.map -o $@ $(OBJECTS) $(IMPORT_OBJECTS) \
		$(XSDK_ROOT)/build/libxsdk_plugin.a -lgcc
	$(OBJDUMP) -d $@ | $(PYTHON) $(XSDK_ROOT)/tools/check_plugin.py

$(OUTPUT_DIR)/bt360.xex: $(BUILD)/bt360.elf pack_plugin.py ../src/bt360.def
	mkdir -p $(OUTPUT_DIR)
	$(PYTHON) pack_plugin.py --xsdk $(XSDK_ROOT) --base $(BASE) --def-file ../src/bt360.def --nm $(TOOLCHAIN)nm $< $@

-include $(OBJECTS:.o=.d)
