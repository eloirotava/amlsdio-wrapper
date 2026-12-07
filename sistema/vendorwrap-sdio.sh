#!/bin/sh
# SDIO vendor (aml_sdio do LibreELEC, wrap first) + ssvwrap no lugar do meson_mx_sdio/ssv6xxx
D=/lib/modules/$(uname -r)/extra/vendorwrap
rmmod ssv6xxx 2>/dev/null; rmmod meson_mx_sdio 2>/dev/null
insmod $D/aml_sdio_dt.ko || exit 1
insmod $D/aml_sdio_w.ko || exit 1
for i in $(seq 1 20); do ls /sys/bus/sdio/devices/ 2>/dev/null | grep -q . && break; sleep 0.5; done
modprobe mac80211
insmod $D/ssvwrap-s.ko stacfgpath=/lib/firmware/ssv6051-le/ssv6051-wifi.cfg
