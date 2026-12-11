AS = nasm
CC = i686-elf-gcc
LD = i686-elf-ld

BUILD = build

CFLAGS = -m32 -ffreestanding -O2 -Wall -Wextra -fno-stack-protector -fno-pic -fno-pie

all: $(BUILD)/kernel.elf

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/boot.o: src/boot.asm | $(BUILD)
	$(AS) -f elf32 $< -o $@

$(BUILD)/keyboard.o: src/keyboard.asm | $(BUILD)
	$(AS) -f elf32 $< -o $@

$(BUILD)/kernel.o: src/kernel.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/kernel.elf: $(BUILD)/boot.o $(BUILD)/keyboard.o $(BUILD)/kernel.o
	$(LD) -m elf_i386 -T linker.ld -o $@ $^

run: all
ifeq ($(OS),Windows_NT)
	powershell.exe -NoProfile -ExecutionPolicy RemoteSigned -File tools/run-qemu.ps1 "$(BUILD)/kernel.elf"
else
	qemu-system-i386 -m 128M -kernel $(BUILD)/kernel.elf
endif

clean:
	rm -rf $(BUILD)

.PHONY: all run clean
