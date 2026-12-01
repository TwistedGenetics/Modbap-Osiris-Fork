VERSION = 1.1

FLAGS = -Wall -Wextra -Wno-unused-parameter -g -Wno-unused -O3 -ffast-math -fno-finite-math-only \
	-DVERSION=$(VERSION) -DPFFFT_SIMD_DISABLE \
	-I. -Iext -Iext/imgui -Idep/include -Idep/include/SDL2
CFLAGS =
CXXFLAGS = -std=c++11
LDFLAGS =


SOURCES = \
	ext/pffft/pffft.c \
	ext/lodepng/lodepng.cpp \
	ext/imgui/imgui.cpp \
	ext/imgui/imgui_draw.cpp \
	ext/imgui/imgui_demo.cpp \
	ext/imgui/examples/sdl_opengl2_example/imgui_impl_sdl.cpp \
	$(wildcard src/*.cpp)


# CPU-specific
# -march=nocona is an Intel-only flag; Apple Silicon (arm64) compilers reject it.
CPU := $(shell uname -m)
ifneq (,$(filter x86_64 i686 i386,$(CPU)))
	FLAGS += -march=nocona
endif


# OS-specific
include Makefile-arch.inc
ifeq ($(ARCH),lin)
	# Linux
	FLAGS += -DARCH_LIN $(shell pkg-config --cflags gtk+-2.0)
	LDFLAGS += -static-libstdc++ -static-libgcc \
		-lGL -lpthread \
		-Ldep/lib -lSDL2 -lsamplerate -lsndfile -ljansson -lcurl \
		-lgtk-x11-2.0 -lgobject-2.0
	SOURCES += ext/osdialog/osdialog_gtk2.c
else ifeq ($(ARCH),mac)
	# Mac (Apple Silicon or Intel)
	# Libraries come from Homebrew: brew install sdl2 libsndfile libsamplerate jansson dylibbundler
	# libcurl is the one that ships with macOS.
	BREW_PREFIX ?= $(shell brew --prefix 2>/dev/null || echo /opt/homebrew)
	MACOS_MIN ?= 11.0
	SDL3_DYLIB ?= $(shell brew --prefix sdl3 2>/dev/null)/lib/libSDL3.0.dylib
	FLAGS += -DARCH_MAC -DGL_SILENCE_DEPRECATION \
		-mmacosx-version-min=$(MACOS_MIN) \
		-I$(BREW_PREFIX)/include -I$(BREW_PREFIX)/include/SDL2
	CXXFLAGS += -stdlib=libc++
	LDFLAGS += -mmacosx-version-min=$(MACOS_MIN) \
		-stdlib=libc++ -lpthread \
		-framework Cocoa -framework OpenGL -framework IOKit -framework CoreVideo \
		-L$(BREW_PREFIX)/lib -lSDL2 -lsamplerate -lsndfile -ljansson -lcurl
	SOURCES += ext/osdialog/osdialog_mac.m
else ifeq ($(ARCH),win)
	# Windows
	FLAGS += -DARCH_WIN
	LDFLAGS += \
		-Ldep/lib -lmingw32 -lSDL2main -lSDL2 -lsamplerate -lsndfile -ljansson -lcurl \
		-lopengl32 -mwindows
	SOURCES += ext/osdialog/osdialog_win.c
	OBJECTS += info.o
info.o: info.rc
	windres $^ $@
endif


.DEFAULT_GOAL := build
build: OsirisEdit

run: OsirisEdit
	LD_LIBRARY_PATH=dep/lib ./OsirisEdit

debug: OsirisEdit
ifeq ($(ARCH),mac)
	lldb ./OsirisEdit
else
	gdb -ex 'run' ./OsirisEdit
endif


OBJECTS += $(SOURCES:%=build/%.o)

# DSP translation units: -O3 without -ffast-math (OS-018/OS-019, authorised for Milestone 5). Under fast-math the
# compiler may reorder sums differently whenever surrounding code changes, which broke version 1's byte-identity with
# build 11 (Bell, on Apple clang) and moved vintage tables off their quantisation grid. Strict, they are byte-identical
# to build 11's source and to the CI reference on every platform, at the same speed (docs/wavpak/ALGORITHMS.md section 15).
# pffft is shared with the editor's effects, which therefore also round strictly now.
DSP_SOURCES = src/generator.cpp src/wtprocess.cpp src/mutation.cpp src/quality.cpp src/wavpak.cpp src/snapshot.cpp \
	src/seeds.cpp ext/pffft/pffft.c
DSP_FLAGS := $(filter-out -ffast-math -fno-finite-math-only,$(FLAGS))
$(DSP_SOURCES:%=build/%.o): FLAGS = $(DSP_FLAGS)
# Phase 2 (OSIRIS INTELLIGENCE): strict too, and without fused multiply-add contraction, which clang enables by default
# on arm64 and gcc doesn't use on x86-64: a contracted a * b + c rounds once instead of twice, so Mac and Linux would
# otherwise differ in the last bit (PROPOSAL.md section 6). Phase 1's files keep their flags, so their output is unchanged.
P2_FLAGS = $(DSP_FLAGS) -ffp-contract=off
build/src/landscape.cpp.o build/src/banksort.cpp.o: FLAGS = $(P2_FLAGS)


OsirisEdit: $(OBJECTS)
	$(CXX) -o $@ $^ $(LDFLAGS)

clean:
	rm -frv $(OBJECTS) OsirisEdit dist build/card_test build/osiris-card-tool


# Unit tests: SD card naming/sorting (no libraries needed), and wavetable processing (links the editor's wave code)
.PHONY: test
test: build/card_test build/process_test build/morph_test build/wavpak_test build/source_test build/wavpak_engine_test build/session_test build/library_test build/pcm_test build/landscape_test build/sorting_test
	./build/card_test
	./build/process_test
	./build/morph_test
	./build/wavpak_test
	./build/source_test
	./build/wavpak_engine_test
	./build/session_test
	./build/library_test
	./build/pcm_test
	./build/landscape_test
	./build/sorting_test

MORPH_TEST_SOURCES = tests/morph_test.cpp src/wtprocess.cpp src/generator.cpp src/seeds.cpp src/keyframes.cpp src/wave.cpp src/math.cpp src/bank.cpp src/history.cpp \
	src/snapshot.cpp src/snapshot_editor.cpp src/mutation.cpp

build/morph_test: $(MORPH_TEST_SOURCES) src/wtprocess.hpp src/generator.hpp src/keyframes.hpp src/OsirisEdit.hpp src/snapshot.hpp src/mutation.hpp build/pffft_test.o
	@mkdir -p build
	$(CXX) $(FLAGS) $(CXXFLAGS) -Isrc -o $@ $(MORPH_TEST_SOURCES) build/pffft_test.o $(LDFLAGS)

# WavPak Phase 1 (no UI, no audio or file libraries)
WAVPAK_TEST_SOURCES = tests/wavpak_test.cpp src/seeds.cpp src/generator.cpp src/wtprocess.cpp

build/wavpak_test: $(WAVPAK_TEST_SOURCES) src/seeds.hpp src/generator.hpp src/wtprocess.hpp build/pffft_test.o
	@mkdir -p build
	$(CXX) $(DSP_FLAGS) $(CXXFLAGS) -Isrc -o $@ $(WAVPAK_TEST_SOURCES) build/pffft_test.o

# Source snapshots and mutation (items 10-11; no UI, audio or file libraries)
SOURCE_TEST_SOURCES = tests/source_test.cpp src/snapshot.cpp src/mutation.cpp src/seeds.cpp src/generator.cpp src/wtprocess.cpp

build/source_test: $(SOURCE_TEST_SOURCES) src/snapshot.hpp src/mutation.hpp src/seeds.hpp src/generator.hpp src/wtprocess.hpp build/pffft_test.o
	@mkdir -p build
	$(CXX) $(DSP_FLAGS) $(CXXFLAGS) -Isrc -o $@ $(SOURCE_TEST_SOURCES) build/pffft_test.o

# WavPak engine (items 12-14; no UI, audio or file libraries)
ENGINE_TEST_SOURCES = tests/wavpak_engine_test.cpp src/wavpak.cpp src/quality.cpp src/snapshot.cpp src/mutation.cpp \
	src/seeds.cpp src/generator.cpp src/wtprocess.cpp

build/wavpak_engine_test: $(ENGINE_TEST_SOURCES) src/wavpak.hpp src/quality.hpp src/snapshot.hpp src/mutation.hpp src/generator.hpp build/pffft_test.o
	@mkdir -p build
	$(CXX) $(DSP_FLAGS) $(CXXFLAGS) -Isrc -o $@ $(ENGINE_TEST_SOURCES) build/pffft_test.o

# WavPak sessions (Milestone 5: save, reopen, regenerate; no UI, audio or file libraries)
SESSION_TEST_SOURCES = tests/session_test.cpp src/wavpak_session.cpp src/wavpak.cpp src/quality.cpp src/snapshot.cpp \
	src/mutation.cpp src/seeds.cpp src/generator.cpp src/wtprocess.cpp

build/session_test: $(SESSION_TEST_SOURCES) src/wavpak_session.hpp src/wavpak.hpp src/snapshot.hpp build/pffft_test.o
	@mkdir -p build
	$(CXX) $(DSP_FLAGS) $(CXXFLAGS) -Isrc -o $@ $(SESSION_TEST_SOURCES) build/pffft_test.o

# Global profile library (response 07, M5-3; no UI, audio or file libraries)
LIBRARY_TEST_SOURCES = tests/library_test.cpp src/wavpak_library.cpp src/wavpak.cpp src/quality.cpp src/snapshot.cpp \
	src/mutation.cpp src/seeds.cpp src/generator.cpp src/wtprocess.cpp

build/library_test: $(LIBRARY_TEST_SOURCES) src/wavpak_library.hpp src/wavpak.hpp build/pffft_test.o
	@mkdir -p build
	$(CXX) $(DSP_FLAGS) $(CXXFLAGS) -Isrc -o $@ $(LIBRARY_TEST_SOURCES) build/pffft_test.o

# DSP-Lab validation fixture package (Milestone 6, item 18; no UI, audio or file libraries)
FIXTURE_SOURCES = tools/fixtures/make_fixtures.cpp src/wavpak_session.cpp src/wavpak.cpp src/quality.cpp src/snapshot.cpp \
	src/mutation.cpp src/seeds.cpp src/generator.cpp src/wtprocess.cpp

build/make_fixtures: $(FIXTURE_SOURCES) src/wavpak.hpp src/generator.hpp src/mutation.hpp src/quality.hpp build/pffft_test.o
	@mkdir -p build
	$(CXX) $(DSP_FLAGS) $(CXXFLAGS) -Isrc -o $@ $(FIXTURE_SOURCES) build/pffft_test.o

fixtures: build/make_fixtures
	./build/make_fixtures $(or $(FIXTURES),build/fixtures) --platform "$(shell uname -s)-$(shell uname -m)"

# WavPak and the card file layer: exporter PCM, card adapter, project provenance (needs libsndfile and jansson)
PCM_TEST_SOURCES = tests/pcm_test.cpp src/cardio.cpp src/osiriscard.cpp src/wavpak_card.cpp src/wavpak_export.cpp \
	src/wavpak_session.cpp src/wavpak.cpp src/quality.cpp \
	src/snapshot.cpp src/mutation.cpp src/seeds.cpp src/generator.cpp src/wtprocess.cpp

build/pcm_test: $(PCM_TEST_SOURCES) src/cardio.hpp src/wavpak.hpp src/wavpak_card.hpp src/quality.hpp build/pffft_test.o
	@mkdir -p build
	$(CXX) $(DSP_FLAGS) $(CXXFLAGS) -Isrc -o $@ $(PCM_TEST_SOURCES) build/pffft_test.o $(LDFLAGS)

# Phase 2: the 32 x 32 landscape (OSIRIS INTELLIGENCE)
LANDSCAPE_TEST_SOURCES = tests/landscape_test.cpp src/landscape.cpp src/wavpak.cpp src/quality.cpp src/snapshot.cpp \
	src/mutation.cpp src/seeds.cpp src/generator.cpp src/wtprocess.cpp
build/landscape_test: $(LANDSCAPE_TEST_SOURCES) src/landscape.hpp src/wavpak.hpp build/pffft_test.o
	@mkdir -p build
	$(CXX) $(P2_FLAGS) $(CXXFLAGS) -Isrc -o $@ $(LANDSCAPE_TEST_SOURCES) build/pffft_test.o

SORTING_TEST_SOURCES = tests/sorting_test.cpp src/banksort.cpp src/landscape.cpp src/wavpak.cpp src/quality.cpp \
	src/snapshot.cpp src/mutation.cpp src/seeds.cpp src/generator.cpp src/wtprocess.cpp
build/sorting_test: $(SORTING_TEST_SOURCES) src/banksort.hpp src/landscape.hpp src/wavpak.hpp build/pffft_test.o
	@mkdir -p build
	$(CXX) $(P2_FLAGS) $(CXXFLAGS) -Isrc -o $@ $(SORTING_TEST_SOURCES) build/pffft_test.o

# Phase 2 fixture package (P2-7; not added to DSP-Lab)
P2_FIXTURE_SOURCES = tools/phase2/make_p2_fixtures.cpp src/banksort.cpp src/landscape.cpp src/wavpak.cpp src/quality.cpp \
	src/snapshot.cpp src/mutation.cpp src/seeds.cpp src/generator.cpp src/wtprocess.cpp
build/make_p2_fixtures: $(P2_FIXTURE_SOURCES) src/landscape.hpp src/banksort.hpp build/pffft_test.o
	@mkdir -p build
	$(CXX) $(P2_FLAGS) $(CXXFLAGS) -Isrc -o $@ $(P2_FIXTURE_SOURCES) build/pffft_test.o

# Phase 2: diagnostic WavPak for physical Osiris measurements (docs/phase2/HARDWARE_MEASUREMENT.md)
DIAG_SOURCES = tools/hardware/make_diagnostic_wavpak.cpp src/landscape.cpp src/osiriscard.cpp src/wavpak.cpp \
	src/quality.cpp src/snapshot.cpp src/mutation.cpp src/seeds.cpp src/generator.cpp src/wtprocess.cpp
build/make_diagnostic_wavpak: $(DIAG_SOURCES) src/landscape.hpp build/pffft_test.o
	@mkdir -p build
	$(CXX) $(P2_FLAGS) $(CXXFLAGS) -Isrc -o $@ $(DIAG_SOURCES) build/pffft_test.o

diagnostic-wavpak: build/make_diagnostic_wavpak
	./build/make_diagnostic_wavpak $(or $(DIAG),build/diagnostic-wavpak)

build/process_test: tests/process_test.cpp src/wtprocess.cpp src/wtprocess.hpp src/wave.cpp src/math.cpp build/pffft_test.o
	@mkdir -p build
	$(CXX) $(FLAGS) $(CXXFLAGS) -Isrc -o $@ tests/process_test.cpp src/wtprocess.cpp src/wave.cpp src/math.cpp build/pffft_test.o $(LDFLAGS)

build/pffft_test.o: ext/pffft/pffft.c
	@mkdir -p build
	$(CC) $(DSP_FLAGS) $(CFLAGS) -c -o $@ $<

build/card_test: tests/card_test.cpp src/osiriscard.cpp src/osiriscard.hpp
	@mkdir -p build
	$(CXX) -std=c++11 -Wall -Wextra -O1 -Isrc -o $@ tests/card_test.cpp src/osiriscard.cpp

# Command-line card tool, used by CI to export and verify a test card
.PHONY: cardtool
cardtool: build/osiris-card-tool

CARDTOOL_SOURCES = tools/osiris_card_tool.cpp src/cardio.cpp src/osiriscard.cpp src/wtprocess.cpp src/batch.cpp src/generator.cpp src/seeds.cpp

build/osiris-card-tool: $(CARDTOOL_SOURCES) src/cardio.hpp src/osiriscard.hpp src/wtprocess.hpp src/batch.hpp src/generator.hpp build/pffft_test.o
	@mkdir -p build
	$(CXX) $(FLAGS) $(CXXFLAGS) -Isrc -o $@ $(CARDTOOL_SOURCES) build/pffft_test.o $(LDFLAGS)


.PHONY: dist
dist: OsirisEdit
	mkdir -p dist/OsirisEdit
	cp -R banks dist/OsirisEdit
	cp LICENSE* dist/OsirisEdit
	cp doc/manual.pdf dist/OsirisEdit
ifeq ($(ARCH),lin)
	cp -R logo*.png fonts catalog dist/OsirisEdit
	cp OsirisEdit OsirisEdit.sh dist/OsirisEdit
	cp dep/lib/libSDL2-2.0.so.0 dist/OsirisEdit
	cp dep/lib/libsamplerate.so.0 dist/OsirisEdit
	cp dep/lib/libsndfile.so.1 dist/OsirisEdit
	cp dep/lib/libjansson.so.4 dist/OsirisEdit
	cp dep/lib/libcurl.so.4 dist/OsirisEdit
else ifeq ($(ARCH),mac)
	mkdir -p dist/OsirisEdit/OsirisEdit.app/Contents/MacOS
	mkdir -p dist/OsirisEdit/OsirisEdit.app/Contents/Resources
	mkdir -p dist/OsirisEdit/OsirisEdit.app/Contents/Frameworks
	cp Info.plist dist/OsirisEdit/OsirisEdit.app/Contents
	cp OsirisEdit dist/OsirisEdit/OsirisEdit.app/Contents/MacOS
	cp -R logo*.png logo.icns fonts catalog dist/OsirisEdit/OsirisEdit.app/Contents/Resources
	# Copy the Homebrew dylibs (and everything they depend on) into the bundle and repoint the binary at them
	dylibbundler -of -b -cd \
		-x dist/OsirisEdit/OsirisEdit.app/Contents/MacOS/OsirisEdit \
		-d dist/OsirisEdit/OsirisEdit.app/Contents/Frameworks \
		-p @executable_path/../Frameworks/
	otool -L dist/OsirisEdit/OsirisEdit.app/Contents/MacOS/OsirisEdit
	# Homebrew's sdl2 is sdl2-compat, which dlopen()s SDL3 at startup, so dylibbundler can't see it.
	# sdl2-compat looks for libSDL3.dylib next to itself, so put a copy in Frameworks.
	if [ -f "$(SDL3_DYLIB)" ]; then \
		cp "$(SDL3_DYLIB)" dist/OsirisEdit/OsirisEdit.app/Contents/Frameworks/libSDL3.dylib && \
		chmod u+w dist/OsirisEdit/OsirisEdit.app/Contents/Frameworks/libSDL3.dylib && \
		install_name_tool -id @executable_path/../Frameworks/libSDL3.dylib dist/OsirisEdit/OsirisEdit.app/Contents/Frameworks/libSDL3.dylib && \
		otool -L dist/OsirisEdit/OsirisEdit.app/Contents/Frameworks/libSDL3.dylib; \
	fi
	# arm64 code must be signed to run; ad-hoc signing is enough for local use
	codesign --force --deep --sign - dist/OsirisEdit/OsirisEdit.app
	codesign --verify --deep --strict dist/OsirisEdit/OsirisEdit.app
else ifeq ($(ARCH),win)
	cp -R logo*.png fonts catalog dist/OsirisEdit
	cp OsirisEdit.exe dist/OsirisEdit
	cp /mingw32/bin/libgcc_s_dw2-1.dll dist/OsirisEdit
	cp /mingw32/bin/libwinpthread-1.dll dist/OsirisEdit
	cp /mingw32/bin/libstdc++-6.dll dist/OsirisEdit
	cp dep/bin/SDL2.dll dist/OsirisEdit
	cp dep/bin/libsamplerate-0.dll dist/OsirisEdit
	cp dep/bin/libsndfile-1.dll dist/OsirisEdit
	cp dep/bin/libjansson-4.dll dist/OsirisEdit
	cp dep/bin/libcurl-4.dll dist/OsirisEdit
endif
	cd dist && zip -9 -r -y OsirisEdit-$(VERSION)-$(ARCH)-$(CPU).zip OsirisEdit


# SUFFIXES:

build/%.c.o: %.c
	@mkdir -p $(@D)
	$(CC) $(FLAGS) $(CFLAGS) -c -o $@ $<

build/%.cpp.o: %.cpp
	@mkdir -p $(@D)
	$(CXX) $(FLAGS) $(CXXFLAGS) -c -o $@ $<

build/%.m.o: %.m
	@mkdir -p $(@D)
	$(CC) $(FLAGS) $(CFLAGS) -c -o $@ $<
