/* amlsdio-wrapper compat: API do Linux 3.10/Amlogic sobre o 7.2 (incluido antes de todo arquivo vendor) */
#ifndef AMLSDIO_COMPAT_H
#define AMLSDIO_COMPAT_H


/* capacidades MMC do 3.10 removidas do nucleo: sem efeito no 7.2 */
#include <linux/mmc/host.h>
#define MMC_CAP_ERASE			0
#define MMC_CAP2_CACHE_CTRL		0
#define MMC_CAP2_POWEROFF_NOTIFY	0
#define MMC_CAP2_NO_MULTI_READ		0
#define MMC_CAP2_NO_SLEEP_CMD		0
#define MMC_CAP2_BROKEN_VOLTAGE		0
#define MMC_CAP2_DETECT_ON_ERR		0
#define MMC_CAP2_HC_ERASE_SZ		0

/* headers mach/ da Amlogic: enderecos fisicos (plat/io.h da compat faz o ioremap) */
#undef CONFIG_VMSPLIT_3G
#define CONFIG_VMSPLIT_2G 1

#include <linux/interrupt.h>
/* card detect: the vendor's GPIO IRQ lines go through compat/cd_irq.c */
int amlw_cd_request_threaded_irq(unsigned int irq, irq_handler_t handler,
				 irq_handler_t thread, unsigned long flags,
				 const char *name, void *dev);
void amlw_cd_free_irq(unsigned int irq, void *dev);
void amlw_cd_note(unsigned int pin, unsigned int flag);
#define request_threaded_irq(i, h, t, f, n, d) amlw_cd_request_threaded_irq(i, h, t, f, n, d)
#define free_irq(i, d) amlw_cd_free_irq(i, d)
#ifndef IRQF_DISABLED
#define IRQF_DISABLED 0			/* removido no 4.1; ja era o comportamento padrao */
#endif

/* claim compartilhado entre hosts do nucleo MMC da Amlogic (so a struct; quem serializa e a compat) */
#include <linux/spinlock.h>
#include <linux/wait.h>
struct mmc_claim {
	spinlock_t lock;
	wait_queue_head_t wq;
};

/* suspend/resume do host saiu do nucleo MMC (3.x); o nucleo do 7.2 cuida sozinho */
static inline int mmc_suspend_host(struct mmc_host *host) { return 0; }
static inline int mmc_resume_host(struct mmc_host *host) { return 0; }

/*
 * Serializacao entre portas: no 3.10 da Amlogic o nucleo MMC fazia isso pelo
 * host->alldev_claim (um so pedido por vez no controlador SDIO, para SD e Wi-Fi).
 * Aqui a compat embrulha .request de cada host e libera em mmc_request_done.
 */
struct mmc_request;
int vw_mmc_add_host(struct mmc_host *host);
void vw_mmc_remove_host(struct mmc_host *host);
void vw_mmc_request_done(struct mmc_host *host, struct mmc_request *mrq);
#define mmc_add_host(h)		vw_mmc_add_host(h)
#define mmc_remove_host(h)	vw_mmc_remove_host(h)
#define mmc_request_done(h, m)	vw_mmc_request_done(h, m)

/* no ARM 3.10, asm/io.h trazia mach/io.h (READ_CBUS_REG & cia) */
#include <mach/io.h>

/* early_param nao existe em modulo; "storage=" era parametro de boot do 3.10 */
#ifndef early_param
#define early_param(str, fn)
#endif

#include <linux/string.h>
#define strlcpy(d, s, n)	strscpy(d, s, n)

#include <asm/cacheflush.h>
#define flush_kernel_dcache_page(p)	flush_dcache_page(p)

/*
 * pinctrl: o DT da Amlogic tinha estados por nome (sdio_all_pins, sd_all_pins...)
 * com setmask/clrmask nos PERIPHS_PIN_MUX; a compat aplica as mesmas mascaras.
 */
#include <linux/pinctrl/consumer.h>
struct pinctrl *vw_devm_pinctrl_get(struct device *dev);
void vw_devm_pinctrl_put(struct pinctrl *p);
struct pinctrl_state *vw_pinctrl_lookup_state(struct pinctrl *p, const char *name);
int vw_pinctrl_select_state(struct pinctrl *p, struct pinctrl_state *s);
#define devm_pinctrl_get(d)		vw_devm_pinctrl_get(d)
#define devm_pinctrl_put(p)		vw_devm_pinctrl_put(p)
#define pinctrl_lookup_state(p, n)	vw_pinctrl_lookup_state(p, n)
#define pinctrl_select_state(p, s)	vw_pinctrl_select_state(p, s)

/* clk81 por nome global (3.10) -> clock "clkin" do no SDIO do mainline */
#include <linux/clk.h>
struct clk *vw_clk_get_sys(const char *dev_id, const char *con_id);
#define clk_get_sys(d, c)	vw_clk_get_sys(d, c)

/* removido do nucleo; mesma definicao do 3.10 */
static inline int mmc_host_uhs(struct mmc_host *host)
{
	return host->caps & (MMC_CAP_UHS_SDR12 | MMC_CAP_UHS_SDR25 |
			     MMC_CAP_UHS_SDR50 | MMC_CAP_UHS_SDR104 |
			     MMC_CAP_UHS_DDR50);
}

#endif

