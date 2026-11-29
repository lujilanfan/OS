.DEFAULT_GOAL := all
.PHONY: all qemu grade clean test benchmark
all:
	$(MAKE) -C code
qemu grade clean:
	$(MAKE) -C code $@
test:
	$(MAKE) -C code host-test
benchmark:
	python3 code/tools/verify_lab6.py --matrix
%:
	$(MAKE) -C code $@
