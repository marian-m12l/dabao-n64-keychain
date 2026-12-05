TARGET=n64-keychain
BUILD_DIR=../build/n64
include $(N64_INST)/include/n64.mk

src = main.c

#N64_CFLAGS = -Wno-error

all: $(BUILD_DIR)/$(TARGET).n64

$(BUILD_DIR)/$(TARGET).elf: $(src:%.c=$(BUILD_DIR)/%.o) $(src:%.S=$(BUILD_DIR)/%.o)

$(TARGET).z64: N64_ROM_TITLE="N64 KEYCHAIN ROM"

# We trick make into ignoring the %.z64 rules from libdragon's n64.mk
# But we actually get a z64 file
$(BUILD_DIR)/$(TARGET).n64:: $(TARGET).z64
	mv $< $(BUILD_DIR)/$(TARGET).z64

clean:
	rm -rf $(BUILD_DIR) $(TARGET).z64

-include $(wildcard $(BUILD_DIR)/*.d)

.PHONY: all clean