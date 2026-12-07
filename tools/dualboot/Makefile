# Boot_a dual boot shim: make -> shim.bin; make test -> host test of the flag logic. Needs clang, ld.lld, llvm-objcopy.
CC      = clang
CFLAGS  = --target=aarch64-linux-gnu -O2 -ffreestanding -fno-builtin -nostdlib -mgeneral-regs-only -mstrict-align \
          -mcmodel=tiny -fno-pic -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables -I../../uefi -I.

all: shim.bin

shim.bin: shim.S shim.c shim.ld DualBootFlag.h ../../uefi/BootResetCore.h
	$(CC) $(CFLAGS) -c shim.S -o shim-s.o
	$(CC) $(CFLAGS) -c shim.c -o shim-c.o
	ld.lld -T shim.ld -o shim.elf shim-s.o shim-c.o
	llvm-objcopy -O binary shim.elf shim.bin
	@! llvm-readelf -r shim.elf | grep -q "Relocation section" || (echo "shim has relocations"; false)
	@! llvm-objdump -d shim.elf | grep -qw adrp || (echo "shim uses adrp (page-relative)"; false)

test: shimtest.c shim.c DualBootFlag.h
	cc -Wall -O1 -I../../uefi -I. shimtest.c -o /tmp/dualboot-shimtest && /tmp/dualboot-shimtest

clean:
	rm -f shim-s.o shim-c.o shim.elf shim.bin

# end-to-end run of a patched image under qemu-aarch64 for each flag value (IMG=<patched boot.img>)
emu: emutest.c
	aarch64-linux-gnu-gcc -static -O1 -Wall emutest.c -o /tmp/dualboot-emutest
	@for f in 0x00 0xA5 0x5A 0x33; do printf "flag %s: " $$f; qemu-aarch64 /tmp/dualboot-emutest $(IMG) $$f || exit 1; done

# ruan.cfg parser of the dual boot UEFI tree (old asserts + boot_default/boot_timeout/menu_rotate)
UEFI_RUANTEST ?= /DATA/tank/ruan-win/uefi-db2/Platforms/Xiaomi/ruanPkg/Applications/RuanTest
cfgtest: cfgtest-boot.c
	cc -Wall -O1 -I$(UEFI_RUANTEST) cfgtest-boot.c -o /tmp/dualboot-cfgtest && /tmp/dualboot-cfgtest

# power-on menu (v2): font atlas -> UEFI tree; host render of the same BootMenuUi.c -> windows/testing/bootmenu-preview/*.png
font:
	python3 mkfont.py $(UEFI_RUANTEST)/BootMenuFont.h

PREVIEW ?= ../../testing/bootmenu-preview
preview: bmupreview.c $(UEFI_RUANTEST)/BootMenuUi.c $(UEFI_RUANTEST)/BootMenuUi.h $(UEFI_RUANTEST)/BootMenuFont.h
	cc -Wall -Wextra -O2 -I$(UEFI_RUANTEST) bmupreview.c -o /tmp/dualboot-bmupreview
	mkdir -p /tmp/bmupreview $(PREVIEW) && rm -f /tmp/bmupreview/*.ppm && /tmp/dualboot-bmupreview /tmp/bmupreview
	python3 -c "import sys,glob,os;from PIL import Image;[Image.open(p).save(os.path.join(sys.argv[1],os.path.basename(p)[:-4]+'.png'),optimize=True) for p in glob.glob('/tmp/bmupreview/*.ppm')]" $(PREVIEW)
