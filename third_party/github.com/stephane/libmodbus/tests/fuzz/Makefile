# Run from this directory after configuring the repository root.
CC = clang
ROOT = ../..
CPPFLAGS += -I$(ROOT) -I$(ROOT)/src -include $(ROOT)/config.h
CFLAGS = -O1 -g -fno-omit-frame-pointer
SANITIZERS = -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all
LIB_SOURCES = $(ROOT)/src/modbus.c $(ROOT)/src/modbus-data.c \
              $(ROOT)/src/modbus-tcp.c $(ROOT)/src/modbus-rtu.c
TARGETS = fuzz-protocol fuzz-data

.PHONY: all smoke clean
all: $(TARGETS)

$(TARGETS): fuzz-%: fuzz-%.c $(LIB_SOURCES) $(wildcard $(ROOT)/src/*.h) $(ROOT)/config.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SANITIZERS) $< $(LIB_SOURCES) $(LDFLAGS) $(LDLIBS) -o $@

# Copy seeds so smoke tests never mutate the checked-in corpus.
smoke: all
	mkdir -p work/protocol work/data artifacts
	cp corpus/protocol/* work/protocol/
	cp corpus/data/* work/data/
	./fuzz-protocol work/protocol -runs=10000 -max_len=260 -timeout=5 -artifact_prefix=artifacts/
	./fuzz-data work/data -runs=10000 -max_len=260 -timeout=5 -artifact_prefix=artifacts/

clean:
	$(RM) $(TARGETS)
