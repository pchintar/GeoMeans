CC ?= cc
PG_CONFIG ?= pg_config
PG_INCLUDE = $(shell $(PG_CONFIG) --includedir-server)
PG_CLIENT_INCLUDE = $(shell $(PG_CONFIG) --includedir)
PG_LIBDIR = $(shell $(PG_CONFIG) --pkglibdir)
CFLAGS ?= -O2
ARCH := $(shell uname -m)
ifneq (,$(filter x86_64 i386 i686,$(ARCH)))
ISA_FLAGS = -mno-avx -mno-avx2 -mno-avx512f
endif
FP_FLAGS = -ffp-contract=off $(ISA_FLAGS)
MODULES = build/emeans_fused.so build/emeans_next.so
HEADERS = $(wildcard src/*.h)
.PHONY: all install test clean
all: $(MODULES)
build:
	mkdir -p build
build/emeans_fused.so: src/fused_packed_window.c src/packed_window.c $(HEADERS) | build
	$(CC) $(CFLAGS) $(FP_FLAGS) -fPIC -shared -I"$(PG_INCLUDE)" -I"$(PG_CLIENT_INCLUDE)" $< -o $@ -lm
build/emeans_next.so: src/next_window.c $(HEADERS) | build
	$(CC) $(CFLAGS) $(FP_FLAGS) -fPIC -shared -I"$(PG_INCLUDE)" -I"$(PG_CLIENT_INCLUDE)" $< -o $@ -lm
install: all
	install -m 755 $(MODULES) "$(DESTDIR)$(PG_LIBDIR)/"
build/search_exact: tests/search_exact.c tests/cache_stand_extra.h $(HEADERS) | build
	$(CC) $(CFLAGS) $(FP_FLAGS) -Isrc -Itests $< -o $@ -lm
test: build/search_exact
	./build/search_exact
clean:
	rm -rf build
