# TGOVR agent: freestanding, position independent, loaded into the game by the payload.
LLVM ?= /opt/homebrew/opt/llvm/bin
CC := $(LLVM)/clang
# Homebrew ships lld in its own formula
LLD ?= $(firstword $(wildcard $(LLVM)/ld.lld /opt/homebrew/opt/lld/bin/ld.lld) ld.lld)
CFLAGS := -target x86_64-unknown-freebsd12 -ffreestanding -fno-builtin -nostdlib -fPIC \
	-fvisibility=hidden -O2 -Wall -fno-stack-protector -fno-asynchronous-unwind-tables \
	-fno-unwind-tables -mno-red-zone -std=gnu11 -fno-omit-frame-pointer -I../../core
SRCS := core.c table.c defaults.c hmd.c vrtracker.c camera.c move.c system.c sense.c vr.c vr2.c \
	compose.c gen1.c ps5compat.c mirror.c video.c exitlog.c np_score.c netlog.c waitprof.c aim.c hand.c mods.c \
	filter.c gaze.c menu.c feel.c comfort.c buttons.c perf.c made.c engine.c graphics.c astro.c astro_pads.c astro_head.c astro_aniso.c calib.c standin.c heapwhere.c reuse.c dc128.c dc128_gpu.c dc128_car.c dc128_look.c dc128_wheel.c dc128_pro.c
# the payload's shader translator, for libSceVrHand's shaders (hand.c)
OBJS := $(SRCS:%.c=build/%.o) build/gvr_stats.o build/psvr1_optics.o build/rdna2gcn.o build/dc128_tramp.o
CORE := ../../core
HDRS := agent.h psvr1.h vr.h vr2.h hooks_decl.h nids_gen.h hooks.inc defaults.inc imports.inc \
	mirror_gcn.h mirror_nv12_gcn.h compose_gcn.h strips_gcn.h strips.h screen_view.h filter_gcn.h spots_gcn.h made_gcn.h made_plan.h made_out.h warp.h \
	$(wildcard $(CORE)/*.h) $(wildcard *.h) $(CORE)/fw/firmware.h dc128.h dc128_cam.h dc128_pm4.h dc128_car.h dc128_look.h dc128_pace.h dc128_pad.h dc128_wheel.h dc128_sites.h dc128_rec.h dc128_gcn.h

all: build/agent.elf

nids_gen.h hooks.inc defaults.inc: imports.def hooks.def vrlibs.tsv ../tools/gen_nids.py
	python3 ../tools/gen_nids.py .

mirror_gcn.h: mirror.s ../tools/gcn_asm.py
	python3 ../tools/gcn_asm.py mirror.s $@ k_mirror_gcn

mirror_nv12_gcn.h: mirror_nv12.s ../tools/gcn_asm.py
	python3 ../tools/gcn_asm.py mirror_nv12.s $@ k_mirror_nv12_gcn

# the compositor, written in C (../gpu/compose.c), compiled for the PS4's GPU (gfx701)
compose_gcn.h: ../gpu/compose.c $(CORE)/look.h ../tools/gcn_cc.py
	GCN_ENTRY=compose_main python3 ../tools/gcn_cc.py ../gpu/compose.c $@ k_compose_gcn

# its Lanczos-3 in strips, a shader for each count of layers
strips_gcn.h: ../gpu/strips.c ../gpu/compose.c $(CORE)/look.h ../tools/gcn_cc.py
	rm -f $@.part
	for n in 1 2 3; do GCN_DEFINES=-DLAYERS=$$n GCN_ENTRY=strips_main python3 ../tools/gcn_cc.py ../gpu/strips.c $@.one k_strips_$$n && \
		cat $@.one >>$@.part || exit 1; done
	rm -f $@.one && mv $@.part $@

# the eye pictures' filter (sharpen, FXAA: filter.c), from AstroBotVR2's tools/gpu/filter.c
filter_gcn.h: ../gpu/filter.c $(CORE)/look.h ../tools/gcn_cc.py
	python3 ../tools/gcn_cc.py ../gpu/filter.c $@ k_filter_gcn

# places of an eye picture before and after it is read (reuse.c)
spots_gcn.h: ../gpu/spots.c ../tools/gcn_cc.py
	GCN_ENTRY=spots_main python3 ../tools/gcn_cc.py ../gpu/spots.c $@ k_spots_gcn

# made pictures (frame generation: made.c), a shader for each pass
made_gcn.h: ../gpu/made.c ../tools/gcn_cc.py
	rm -f $@.part
	for p in 0 1 2 3 4 5 6; do GCN_DEFINES=-DPASS=$$p GCN_ENTRY=made_main python3 ../tools/gcn_cc.py ../gpu/made.c $@.one k_made_$$p && \
		cat $@.one >>$@.part || exit 1; done
	rm -f $@.one && mv $@.part $@

# DRIVECLUB's pictures (dc128_gpu.c): the scene and its depth, the TV's, the other eye
dc128_gcn.h: ../gpu/dc128.c ../tools/gcn_cc.py
	rm -f $@.part
	for p in 0 1 2 3 4 5; do GCN_DEFINES=-DPASS=$$p GCN_ENTRY=dc128_main python3 ../tools/gcn_cc.py ../gpu/dc128.c $@.one k_dc128_$$p && \
		cat $@.one >>$@.part || exit 1; done
	rm -f $@.one && mv $@.part $@

build/rdna2gcn.o: ../payload/rdna2gcn.c ../payload/rdna2gcn.h ../payload/rdna2gcn_tables.h compat/string.h
	@mkdir -p build
	$(CC) $(CFLAGS) -isystem compat -c -o $@ $<

build/%.o: %.c $(HDRS)
	@mkdir -p build
	$(CC) $(CFLAGS) -c -o $@ $<

build/dc128_tramp.o: dc128_tramp.s
	@mkdir -p build
	$(CC) -target x86_64-unknown-freebsd12 -c -o $@ $<

build/gvr_stats.o: $(CORE)/gvr_stats.c $(CORE)/gvr_stats.h
	@mkdir -p build
	$(CC) $(CFLAGS) -c -o $@ $<

build/psvr1_optics.o: $(CORE)/psvr1_optics.c $(CORE)/psvr1_optics.h
	@mkdir -p build
	$(CC) $(CFLAGS) -c -o $@ $<

build/agent.elf: $(OBJS)
	$(LLD) -pie --no-dynamic-linker -z max-page-size=0x4000 -z norelro --hash-style=sysv \
		-e tgovr_hdr -o $@ $(OBJS)

clean:
	rm -rf build nids_gen.h hooks.inc defaults.inc filter_gcn.h
