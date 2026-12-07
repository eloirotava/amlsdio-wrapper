// SPDX-License-Identifier: GPL-2.0
/*
 * amlsdio-wrapper: aplica o no "amlogic,aml_sdio" (DT do LibreELEC) como
 * overlay ao carregar e remove ao descarregar. Carregar antes de aml_sdio_w.
 */
#include <linux/module.h>
#include <linux/of.h>

extern const char vw_dtbo_start[], vw_dtbo_end[];
static int vw_ovcs = -1;

static int __init vw_dt_init(void)
{
	int ret = of_overlay_fdt_apply(vw_dtbo_start, vw_dtbo_end - vw_dtbo_start,
				       &vw_ovcs, NULL);

	pr_info("amlsdio-wrapper: overlay aml_sdio %s (%d)\n", ret ? "falhou" : "aplicado", ret);
	return ret;
}

static void __exit vw_dt_exit(void)
{
	if (vw_ovcs >= 0)
		of_overlay_remove(&vw_ovcs);
}

module_init(vw_dt_init);
module_exit(vw_dt_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("amlsdio-wrapper: no DT amlogic,aml_sdio (overlay)");
