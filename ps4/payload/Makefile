# TGOVR payload (needs the PS5 payload SDK: https://github.com/ps5-payload-dev/sdk)
# The one every helper is built with (engine/helper_sdk.json); an older PS5_PAYLOAD_SDK in the shell doesn't count.
override PS5_PAYLOAD_SDK := $(shell python3 ../../tools/helper_sdk.py)
ifeq ($(PS5_PAYLOAD_SDK),)
    $(error tools/helper_sdk.py gave no payload SDK)
endif
include $(PS5_PAYLOAD_SDK)/toolchain/prospero.mk
CFLAGS := -O2 -Wall -I../../core
SRCS := main.c pt.c prepare.c out_dir.c fwfind.c live_elf.c selfpager.c fself.c rdna2gcn.c eboot_keep.c kernel_end.c crash_look.c tile_ends.c sensors.c
HDRS := sensors.h fwfind.h out_dir.h move_tilt.h standin_srv.c ../../core/standin.h ../../core/perf.h ../../core/vrmenu.h ../../core/vrset.h ../../core/unity_learn.h pt.h prepare.h live_elf.h eboot_keep.h kernel_end.h crash_look.h tile_ends.h selfpager.h fself.h rdna2gcn.h rdna2gcn_tables.h ../../core/engine_scan.h ../../core/fw/firmware.h ../../engine/helper_sdk.json

tgovr.elf: $(SRCS) $(HDRS) ../agent/build/agent.elf
	$(CC) $(CFLAGS) -o $@ $(SRCS) -lkernel_sys -lpthread
	python3 ../../tools/helper_fw.py $@

# The one that asks for files: released on its own (GitHub tag fw14-dumper), linked from #firmwares
tgovr-fw14.elf: $(SRCS) $(HDRS) ../agent/build/agent.elf
	$(CC) $(CFLAGS) -DTGOVR_SAVE_FILES -o $@ $(SRCS) -lkernel_sys -lpthread
	python3 ../../tools/helper_fw.py $@

../agent/build/agent.elf: FORCE
	$(MAKE) -C ../agent

FORCE:

clean:
	rm -f tgovr.elf tgovr-fw14.elf
