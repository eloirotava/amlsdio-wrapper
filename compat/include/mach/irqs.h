/*
 * vendorwrap: mach/irqs.h da Amlogic (intocado, via include_next) + traducao
 * do INT_SDIO fixo do 3.10 para o IRQ virtual do 7.2, mapeado a partir do no
 * do controlador SDIO no DT do mainline (c1108c20, "amlogic,meson8-sdio").
 */
#include_next <mach/irqs.h>
#ifndef VW_MACH_IRQS_H
#define VW_MACH_IRQS_H
unsigned int vw_int_sdio(void);
#undef INT_SDIO
#define INT_SDIO vw_int_sdio()
#endif
