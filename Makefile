# Linux build:  make            (add NATIVE=1 to tune for this CPU)
CXX ?= g++
CXXFLAGS ?= -O3 -funroll-loops -fcx-limited-range -fno-math-errno -fno-trapping-math
ifeq ($(NATIVE),1)
CXXFLAGS += -march=native
endif
FLAGS = -std=c++17 -pthread -fPIC -fvisibility=hidden -Iinclude $(CXXFLAGS)
CORE = src/lossy.cpp src/lossless.cpp src/container.cpp
PREFIX ?= /usr/local

all: lum8 liblum8.so examples/decode_to_raw

lum8: $(CORE) cli/main.cpp cli/compare.cpp src/common.h
	$(CXX) $(FLAGS) $(CORE) cli/main.cpp cli/compare.cpp -o $@

liblum8.so: $(CORE) src/api.cpp src/common.h include/lum8_api.h
	$(CXX) $(FLAGS) -shared $(CORE) src/api.cpp -o $@

examples/decode_to_raw: examples/decode_to_raw.c liblum8.so
	$(CC) -O2 -Iinclude $< -L. -llum8 -Wl,-rpath,'$$ORIGIN/..' -o $@

install: all
	install -Dm755 lum8 $(DESTDIR)$(PREFIX)/bin/lum8
	install -Dm755 liblum8.so $(DESTDIR)$(PREFIX)/lib/liblum8.so
	install -Dm644 include/lum8_api.h $(DESTDIR)$(PREFIX)/include/lum8_api.h

clean:
	rm -f lum8 liblum8.so examples/decode_to_raw

.PHONY: all install clean
