# Host (macOS) build of the port, for inspecting rendering without hardware.
#
# NOTE: tools/build_sim.py is the maintained simulator build (it handles Windows,
# macOS and Linux, and keeps object files out of the tree). This Makefile is a
# thin macOS-only convenience wrapper kept because it is what the port was
# originally developed with: `make && ./sim`.
SRC := $(wildcard ../src/*.cpp) \
       $(wildcard ../src/platform/*.cpp) \
       ../src/graphics/NspireGfx.cpp \
       $(wildcard ../src/pbg3/*.cpp) \
       $(wildcard ../src/thirdparty/*.cpp) \
       host_platform.cpp host_main.cpp
SRC_NO_MAIN := $(filter-out ../src/main.cpp ../src/platform/nsp_platform.cpp,$(SRC))

CXXFLAGS := -std=c++20 -O2 -w -I ../include -I ../src \
            -DGAME_WINDOW_WIDTH_REAL=320 -DGAME_WINDOW_HEIGHT_REAL=240 -DTH_LANG_JP=1 -DNSP_TRACE_DRAW

all: sim

sim: $(SRC_NO_MAIN) ../src/main.cpp
	clang++ $(CXXFLAGS) -Dmain=th06_main -c ../src/main.cpp -o main_host.o
	clang++ $(CXXFLAGS) $(SRC_NO_MAIN) main_host.o -o sim

clean:
	rm -f sim main_host.o

.PHONY: all clean
