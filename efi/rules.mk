# Optional single-hart UEFI exercise, independent of the default M-mode image.
EFI := target/efi
EFI_CFLAGS := $(filter-out -MD,$(CFLAGS)) -msmall-data-limit=0 -DLAB1_DTB -DLAB1_UEFI
EFI_SOURCES := $(filter-out src/kernel/boot/%,$(KernelSourceFile)) src/kernel/boot/bootinfo.c
EFI_HEADERS := $(wildcard src/kernel/*/*.h)
UBOOT ?= /usr/lib/u-boot/qemu-riscv64_smode/uboot.elf

.PHONY: efi check-efi
efi: $(EFI)/BOOTRISCV64.EFI
check-efi: $(EFI)/BOOTRISCV64.EFI
	python3 efi/check.py "$(UBOOT)" $<

$(EFI)/kernel.bin: efi/entry.S $(EFI_SOURCES) $(EFI_HEADERS) efi/payload.ld efi/rules.mk common.mk
	@mkdir -p $(@D)
	$(CC) $(EFI_CFLAGS) -Wl,--build-id=none -T efi/payload.ld -o $(EFI)/kernel.elf efi/entry.S $(EFI_SOURCES)
	$(OBJCOPY) -O binary $(EFI)/kernel.elf $@

$(EFI)/BOOTRISCV64.EFI: $(EFI)/kernel.bin efi/loader.c efi/loader.ld efi/pe.py
	$(CC) $(EFI_CFLAGS) -Wl,--build-id=none -T efi/loader.ld -o $(EFI)/loader.elf efi/loader.c src/kernel/boot/bootinfo.c
	$(OBJCOPY) -O binary $(EFI)/loader.elf $(EFI)/loader.bin
	python3 efi/pe.py $(EFI)/loader.bin $@
