# TGOVR payload (needs the PS5 payload SDK: https://github.com/ps5-payload-dev/sdk)
# The one every helper is built with (engine/helper_sdk.json); an older PS5_PAYLOAD_SDK in the shell doesn't count.
override PS5_PAYLOAD_SDK := $(shell python3 ../../tools/helper_sdk.py)
ifeq ($(PS5_PAYLOAD_SDK),)
    $(error tools/helper_sdk.py gave no payload SDK)
endif
include $(PS5_PAYLOAD_SDK)/toolchain/prospero.mk
CFLAGS := -O2 -Wall -I../../core
SRCS := main.c pt.c prepare.c out_dir.c fwfind.c live_elf.c selfpager.c fself.c rdna2gcn.c eboot_keep.c kernel_end.c crash_look.c tile_ends.c sensors.c wheel_usb.c clocks.c promode.c
HDRS := astrobot.c driveclub.c ../agent/dc128_sites.h wheel_usb.h clocks.h promode.h ../../core/clocks.h sensors.h fwfind.h out_dir.h move_tilt.h standin_srv.c ../../core/standin.h ../../core/perf.h ../../core/vrmenu.h ../../core/vrset.h ../../core/unity_learn.h pt.h prepare.h live_elf.h eboot_keep.h kernel_end.h crash_look.h tile_ends.h selfpager.h fself.h rdna2gcn.h rdna2gcn_tables.h ../../core/engine_scan.h ../../core/fw/firmware.h ../../engine/helper_sdk.json

# SQLite 3.46.1 as it comes from sqlite.org (public domain), for promode.c's one number in the console's list of titles
SQLITE_FLAGS := -Os -w -DSQLITE_THREADSAFE=0 -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_OMIT_WAL -DSQLITE_DEFAULT_MEMSTATUS=0 -DSQLITE_OMIT_DEPRECATED \
  -DSQLITE_OMIT_PROGRESS_CALLBACK -DSQLITE_OMIT_SHARED_CACHE -DSQLITE_OMIT_AUTOINIT -DSQLITE_DQS=0 -DSQLITE_TEMP_STORE=3 -DSQLITE_OMIT_JSON \
  -ffunction-sections -fdata-sections
LIBS := build/sqlite3.o -Wl,--gc-sections -lkernel_sys -lpthread -lSceSystemService -lSceUserService

tgovr.elf: $(SRCS) $(HDRS) build/sqlite3.o ../agent/build/agent.elf
	$(CC) $(CFLAGS) -o $@ $(SRCS) $(LIBS)
	python3 ../../tools/helper_fw.py $@

# The one that asks for files: released on its own (GitHub tag fw14-dumper), linked from #firmwares
tgovr-fw14.elf: $(SRCS) $(HDRS) build/sqlite3.o ../agent/build/agent.elf
	$(CC) $(CFLAGS) -DTGOVR_SAVE_FILES -o $@ $(SRCS) $(LIBS)
	python3 ../../tools/helper_fw.py $@

build/sqlite3.o: sqlite/sqlite3.c sqlite/sqlite3.h Makefile
	mkdir -p build
	$(CC) $(SQLITE_FLAGS) -c -o $@ $<

../agent/build/agent.elf: FORCE
	$(MAKE) -C ../agent

FORCE:

clean:
	rm -rf build tgovr.elf tgovr-fw14.elf
