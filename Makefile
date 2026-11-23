CC ?= cc
CFLAGS ?= -std=c11 -Wall -Wextra -Werror -Iinclude

.PHONY: test clean

test: tests/test_amp_protocol
	./tests/test_amp_protocol

tests/test_amp_protocol: src/amp_protocol.c src/qemu_virt_ipi.c tests/test_amp_protocol.c include/amp_protocol.h
	$(CC) $(CFLAGS) src/amp_protocol.c src/qemu_virt_ipi.c tests/test_amp_protocol.c -o $@

clean:
	rm -f tests/test_amp_protocol
