/*
 * vendorwrap: substitui arch/arm/plat-meson/include/plat/io.h da Amlogic.
 *
 * Com CONFIG_VMSPLIT_2G (definido em compat.h) os headers mach/ da Amlogic
 * geram enderecos FISICOS (IO_CBUS_BASE = 0xc1100000 ...). Aqui esses
 * enderecos sao traduzidos para um ioremap() feito sob demanda, por janela
 * de 1 MiB, mantendo a mesma API (aml_read_reg32 & cia).
 */
#ifndef __PLAT_MESON_IO_H
#define __PLAT_MESON_IO_H

#include <linux/types.h>
#include <linux/io.h>

void __iomem *vw_phys_to_virt(u32 phys);

#define MESON_SMP_RMB()	smp_rmb()
#define MESON_SMP_WMB()	smp_wmb()
#define MESON_SMP_MB()	smp_mb()

static inline u32 aml_read_reg32(u32 reg)
{
	return readl(vw_phys_to_virt(reg));
}

static inline void aml_write_reg32(u32 reg, const u32 val)
{
	writel(val, vw_phys_to_virt(reg));
}

static inline void aml_set_reg32_bits(u32 reg, const u32 val, const u32 start, const u32 len)
{
	u32 m = ((1U << len) - 1) << start;

	aml_write_reg32(reg, (aml_read_reg32(reg) & ~m) | ((val << start) & m));
}

static inline void aml_clrset_reg32_bits(u32 reg, const u32 clr, const u32 set)
{
	aml_write_reg32(reg, (aml_read_reg32(reg) & ~clr) | set);
}

static inline u32 aml_get_reg32_bits(u32 reg, const u32 start, const u32 len)
{
	return (aml_read_reg32(reg) >> start) & ((1U << len) - 1);
}

static inline void aml_set_reg32_mask(u32 reg, const u32 mask)
{
	aml_write_reg32(reg, aml_read_reg32(reg) | mask);
}

static inline void aml_clr_reg32_mask(u32 reg, const u32 mask)
{
	aml_write_reg32(reg, aml_read_reg32(reg) & ~mask);
}

#endif
