# NUCLEO-G474RE build with plain arm-none-eabi-gcc (no CubeIDE).
#   make                 link to the Pi on USART1 (PA9/PA10)
#   make LINK_VCP=1      link on the ST-LINK USB serial, for testing from a PC
#   make flash           copy the .bin to the ST-LINK drive (drag-and-drop flashing)
# ARMCC defaults to the Arduino IDE's bundled toolchain on macOS; override ARMCC= elsewhere.
ARMCC ?= $(firstword $(wildcard $(HOME)/Library/Arduino15/packages/arduino/tools/arm-none-eabi-gcc/*/bin/arm-none-eabi-gcc) arm-none-eabi-gcc)
OBJCOPY = $(ARMCC:gcc=objcopy)
SIZE = $(ARMCC:gcc=size)
LINK_VCP ?= 0
DRIVE ?= /Volumes/NOD_G474RE

CFLAGS = -mcpu=cortex-m4 -mthumb -Os -g -Wall -Wextra -ffunction-sections -fdata-sections \
         -DLINK_VCP=$(LINK_VCP) -I. -I../app -I../../common
LDFLAGS = -T g474.ld -Wl,--gc-sections --specs=nano.specs --specs=nosys.specs -nostartfiles
SRC = startup.c board.c ../app/app.c ../../common/frame.c
OUT = build/guardian_safety

$(OUT).bin: $(SRC) main.h g474.ld
	@mkdir -p build
	$(ARMCC) $(CFLAGS) $(SRC) $(LDFLAGS) -o $(OUT).elf
	$(OBJCOPY) -O binary $(OUT).elf $@
	$(SIZE) $(OUT).elf

flash: $(OUT).bin
	cp $< $(DRIVE)/ && sync

clean:
	rm -rf build
.PHONY: flash clean
