CC = gcc
CFLAGS = -O3 -fwrapv -ffast-math -Wall -Wno-psabi -Wno-parentheses
OLD = -msse2 -mtune=generic
NEW = -mavx2 -mfma
HEADERS = $(wildcard src/*.h)

# mingw misaligns avx values on the stack so its moves have to be the unaligned kind
ifeq ($(shell $(CC) -dumpmachine | grep -c mingw), 1)
EXE = .exe
CFLAGS += -Wa,-muse-unaligned-vector-move
LDFLAGS = -static -lshell32
endif

render$(EXE): build$(EXE)/main.o build$(EXE)/old.o build$(EXE)/new.o
	$(CC) -s -o $@ $^ -lz -lm -lpthread $(LDFLAGS)

build$(EXE)/main.o: src/main.c src/render.h src/settings.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -c -o $@ $<

build$(EXE)/old.o: src/render.c $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(OLD) -c -o $@ $<

build$(EXE)/new.o: src/render.c $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(NEW) -c -o $@ $<

clean:
	rm -rf build build.exe render render.exe

.PHONY: clean
