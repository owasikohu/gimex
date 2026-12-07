all: gimex-probe.exe gimex-converter.exe

MINGW_CC ?= x86_64-w64-mingw32-gcc

gimex-probe.exe: probe.c
	$(MINGW_CC) -Wall -Wextra -municode -o $@ $< -lole32 -luuid

gimex-converter.exe: converter.c
	$(MINGW_CC) -Wall -Wextra -municode -o $@ $<
