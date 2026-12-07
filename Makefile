KDIR ?= /lib/modules/$(shell uname -r)/build
ARCH ?= arm
CROSS_COMPILE ?= arm-linux-gnueabihf-
KMAKE = $(MAKE) -C $(KDIR) M=$(CURDIR)/build ARCH=$(ARCH) CROSS_COMPILE=$(CROSS_COMPILE) KBUILD_MODPOST_WARN=1

all: build/.stamp
	$(KMAKE) -k modules

# build/ e recriado a partir de vendor/ (intocado) + compat/ + patches/
DTSO ?= dt/aml_sdio-s805-mxq.dtso

build/.stamp: $(wildcard vendor/* compat/* compat/*/* compat/*/*/* compat/*/*/*/* patches/* dt/*) Kbuild
	rm -rf build
	mkdir -p build
	cp vendor/*.c vendor/*.h build/
	cp -a compat build/compat
	dtc -@ -q -I dts -O dtb -o build/compat/aml_sdio-s805-mxq.dtbo $(DTSO)
	cp -a vendor-inc build/vendor-inc
	cp Kbuild build/Kbuild
	set -e; for p in $$(ls patches/*.patch 2>/dev/null | sort); do echo "patch $$p"; patch -s -p4 -d build < $$p; done
	touch $@

clean:
	rm -rf build

.PHONY: all clean
