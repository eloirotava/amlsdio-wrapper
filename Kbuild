# amlsdio-wrapper: aml_sdio do LibreELEC-AML (Amlogic 3.10) intocado no Linux 7.2
obj-m := aml_sdio_w.o aml_sdio_dt.o
aml_sdio_w-objs := aml_sdio.o amlsd.o amlsd_of.o compat/compat.o compat/cd_irq.o
# modulo auxiliar: aplica o no DT da Amlogic como overlay (carregar antes)
aml_sdio_dt-objs := compat/dtload.o compat/dtbo.o
asflags-y += -Wa,-I$(obj)/compat
ccflags-y += -I$(src)/compat/include -I$(src)/compat -I$(src)/vendor-inc -include $(src)/compat/compat.h
ccflags-y += -Wno-error -Wno-date-time -Wno-misleading-indentation -Wno-unused-variable -Wno-unused-function
ccflags-y += -DCONFIG_ARCH_MESON8B=1 -DCONFIG_MMC_AML=1 -DVW_NO_EMMC_PARTITIONS=1 -DCONFIG_MESON_LEGACY_REGISTER_API=1
