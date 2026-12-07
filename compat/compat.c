// SPDX-License-Identifier: GPL-2.0
/*
 * amlsdio-wrapper compat: o que o aml_sdio da Amlogic (3.10) esperava do
 * kernel/plataforma e que nao existe no Linux 7.2. vendor/ nao e editado.
 */
#include <linux/module.h>
#include <linux/io.h>
#include <linux/spinlock.h>
#include <linux/semaphore.h>
#include <linux/preempt.h>
#include <linux/mmc/host.h>
#include <linux/mmc/core.h>

/* os macros de compat.h nao valem aqui: precisamos das funcoes reais */
#undef mmc_add_host
#undef mmc_remove_host
#undef mmc_request_done

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Amlogic aml_sdio (LibreELEC-AML 3.10) wrapped on Linux 7.2");

/* ---- E/S: endereco fisico da Amlogic -> ioremap (janelas de 1 MiB) ---- */
#define VW_WIN_SHIFT	20
#define VW_MAX_WIN	8

static struct {
	u32 base;
	void __iomem *virt;
} vw_win[VW_MAX_WIN];
static DEFINE_SPINLOCK(vw_win_lock);

void __iomem *vw_phys_to_virt(u32 phys)
{
	u32 base = phys & ~((1U << VW_WIN_SHIFT) - 1);
	void __iomem *v;
	unsigned long flags;
	int i;

	for (i = 0; i < VW_MAX_WIN && vw_win[i].virt; i++)
		if (vw_win[i].base == base)
			return vw_win[i].virt + (phys - base);

	/* primeiro acesso a esta janela: no probe (contexto de processo) */
	WARN_ONCE(in_atomic() || irqs_disabled(),
		  "amlsdio-wrapper: primeiro acesso a 0x%08x em contexto atomico\n", phys);
	v = ioremap(base, 1U << VW_WIN_SHIFT);
	if (!v)
		return NULL;
	spin_lock_irqsave(&vw_win_lock, flags);
	for (i = 0; i < VW_MAX_WIN && vw_win[i].virt; i++)
		if (vw_win[i].base == base)
			break;
	if (i < VW_MAX_WIN && !vw_win[i].virt) {
		vw_win[i].base = base;
		vw_win[i].virt = v;
		v = NULL;
	}
	spin_unlock_irqrestore(&vw_win_lock, flags);
	if (v)		/* outro caminho mapeou antes, ou tabela cheia */
		iounmap(v);
	return i < VW_MAX_WIN ? vw_win[i].virt + (phys - base) : NULL;
}

static void vw_unmap_all(void)
{
	int i;

	for (i = 0; i < VW_MAX_WIN; i++)
		if (vw_win[i].virt) {
			iounmap(vw_win[i].virt);
			vw_win[i].virt = NULL;
		}
}

/* ---- um pedido por vez no controlador (papel do alldev_claim da Amlogic) ---- */
#define VW_MAX_HOST	4

static DEFINE_SEMAPHORE(vw_ctrl_sem, 1);

static struct {
	struct mmc_host *mmc;
	const struct mmc_host_ops *orig;
	struct mmc_host_ops ops;
	bool held;
} vw_host[VW_MAX_HOST];

static int vw_idx(struct mmc_host *mmc)
{
	int i;

	for (i = 0; i < VW_MAX_HOST; i++)
		if (vw_host[i].mmc == mmc)
			return i;
	return -1;
}

static struct mmc_host *vw_wifi_host;
static void __iomem *vw_irqc, *vw_irqs;	/* SDIO_IRQC / SDIO_IRQS (0xc1108c30 / 0xc1108c2c) */

/*
 * Resgate da borda perdida: a IRQ do SDIO e por borda no GIC e, com Wi-Fi e SD
 * juntos, o fim de um CMD18 do SD as vezes nao gera borda (cmd_int=1, ISR nao
 * roda, timeout do vendor a cada 500 ms). Enquanto um pedido do SD esta em
 * curso, um hrtimer de 1 ms olha cmd_int; ligado por >= 5 ms sem o pedido
 * terminar, marca a IRQ como pendente no GIC (uma vez por pedido).
 */
#include <linux/hrtimer.h>
#include <linux/interrupt.h>
unsigned int vw_int_sdio(void);
static struct hrtimer vw_resgate;
static bool vw_resgate_init;
static atomic_t vw_sd_ativo = ATOMIC_INIT(0);
static int vw_resgate_ms;

static unsigned long vw_resgates;
module_param_named(resgates, vw_resgates, ulong, 0444);

static enum hrtimer_restart vw_resgate_fn(struct hrtimer *t)
{
	if (!atomic_read(&vw_sd_ativo))
		return HRTIMER_NORESTART;
	if (readl(vw_irqs) & BIT(9)) {
		/* CMD18 e depois o CMD12 (stop) do mesmo pedido: pode faltar a borda dos dois */
		if (++vw_resgate_ms >= 5) {
			vw_resgate_ms = 0;
			vw_resgates++;
			irq_set_irqchip_state(vw_int_sdio(), IRQCHIP_STATE_PENDING, true);
		}
	} else {
		vw_resgate_ms = 0;
	}
	hrtimer_forward_now(t, ms_to_ktime(1));
	return HRTIMER_RESTART;
}

static void vw_request(struct mmc_host *mmc, struct mmc_request *mrq)
{
	int i = vw_idx(mmc);

	down(&vw_ctrl_sem);
	vw_host[i].held = true;
	if (mmc != vw_wifi_host && vw_irqc) {
		/*
		 * IRQ do SDIO e por borda (GIC): um IF_INT do Wi-Fi ja pendente
		 * deixaria a linha alta e o fim do CMD18 do SD nao geraria borda.
		 * Desarma e limpa (W1C) antes; o Wi-Fi e reacordado no fim.
		 */
		writel(readl(vw_irqc) & ~BIT(3), vw_irqc);	/* arc_if_int_en */
		writel(BIT(8), vw_irqs);			/* sdio_if_int */
		if (vw_resgate_init) {
			vw_resgate_ms = 0;

			atomic_set(&vw_sd_ativo, 1);
			hrtimer_start(&vw_resgate, ms_to_ktime(1), HRTIMER_MODE_REL);
		}
	}
	vw_host[i].orig->request(mmc, mrq);
}

/*
 * set_ios muda CONF/porta do controlador compartilhado: no 3.10 o alldev_claim
 * tambem o excluia enquanto a outra porta tinha um pedido em curso.
 */
static void vw_set_ios(struct mmc_host *mmc, struct mmc_ios *ios)
{
	int i = vw_idx(mmc);

	down(&vw_ctrl_sem);
	vw_host[i].orig->set_ios(mmc, ios);
	up(&vw_ctrl_sem);
}

void vw_mmc_request_done(struct mmc_host *mmc, struct mmc_request *mrq)
{
	int i = vw_idx(mmc);

	if (mmc != vw_wifi_host)
		atomic_set(&vw_sd_ativo, 0);
	if (i >= 0 && vw_host[i].held) {
		vw_host[i].held = false;
		up(&vw_ctrl_sem);
	}
	mmc_request_done(mmc, mrq);
	/*
	 * Pedido do SD terminou com o controlador na porta B: acorda a thread
	 * SDIO do Wi-Fi, que volta a porta A e rearma a IRQ de DAT1 dela.
	 */
	if (mmc != vw_wifi_host && vw_wifi_host && vw_wifi_host->sdio_irq_thread)
		mmc_signal_sdio_irq(vw_wifi_host);
}

/*
 * Plataforma Wi-Fi da Amlogic (3.10): a porta SDIO do Wi-Fi so e varrida
 * quando o driver Wi-Fi chama sdio_reinit() (ssv6051-generic-wlan.c do vendor).
 * No mainline o driver Wi-Fi espera o cartao ja no barramento, entao por padrao
 * a compat varre logo apos registrar o host (autoscan=1).
 */
static bool autoscan = true;
module_param(autoscan, bool, 0444);
MODULE_PARM_DESC(autoscan, "varrer a porta do Wi-Fi ao carregar (como o sdio_reinit do LE)");

void sdio_reinit(void)
{
	struct mmc_host *mmc = vw_wifi_host;

	if (!mmc)
		return;
	mmc->rescan_entered = 0;
	mmc_detect_change(mmc, 0);
}
EXPORT_SYMBOL(sdio_reinit);

/*
 * O enable_sdio_irq do vendor limpa o IF_INT pendente e arma a deteccao por
 * borda. Se o cartao ja segura a DAT1 em nivel baixo nesse instante, a borda
 * passou e a interrupcao so volta no proximo evento (dezenas de ms parado).
 * Depois de armar, olha o nivel da DAT1 (IRQC[9] lido = DAT1) e sinaliza.
 * So na thread SDIO e no tratador de IRQ (barramento livre nesses pontos).
 */
#define VW_SDIO_IRQC	(0xc1108c20 + 0x10)
static bool dat1check = true;
module_param(dat1check, bool, 0644);
MODULE_PARM_DESC(dat1check, "apos habilitar a IRQ SDIO, sinalizar se DAT1 ja estiver baixa");
static unsigned long vw_dat1_hits;
module_param_named(dat1_hits, vw_dat1_hits, ulong, 0444);

static void vw_enable_sdio_irq(struct mmc_host *mmc, int enable)
{
	int i = vw_idx(mmc);

	/*
	 * aml_sdio_irq() chama enable_sdio_irq(host->mmc, 1) ao fim de QUALQUER
	 * comando (SDIO_IRQ_SUPPORT e global). No host do SD isso armava a IRQ de
	 * DAT1 na porta B: no CMD18 seguinte os dados em DAT1 levantam IF_INT,
	 * a linha (borda) fica alta e o fim do comando se perde (timeout 500 ms).
	 * No 3.10 so o Wi-Fi tinha thread SDIO. Aqui: so o host do Wi-Fi arma.
	 */
	if (mmc != vw_wifi_host && enable)
		return;
	vw_host[i].orig->enable_sdio_irq(mmc, enable);
	if (!enable || !dat1check || mmc != vw_wifi_host || !mmc->sdio_irq_thread)
		return;
	if (!in_hardirq() && current != mmc->sdio_irq_thread)
		return;
	/*
	 * Wakeup perdido: o driver Wi-Fi pede TX com mmc_signal_sdio_irq() enquanto
	 * a thread ainda processa; ela entao dormiria ate a proxima IRQ real.
	 * Aqui a thread ja esta em TASK_INTERRUPTIBLE, logo antes do schedule.
	 */
	if (current == mmc->sdio_irq_thread && READ_ONCE(mmc->sdio_irq_pending)) {
		vw_dat1_hits++;
		mmc_signal_sdio_irq(mmc);
		return;
	}
	if (!(readl(vw_phys_to_virt(VW_SDIO_IRQC)) & BIT(9))) {
		vw_dat1_hits++;
		mmc_signal_sdio_irq(mmc);
	}
}

int vw_mmc_add_host(struct mmc_host *mmc)
{
	int i = vw_idx(NULL);

	if (i < 0)
		return -ENOSPC;
	vw_host[i].mmc = mmc;
	vw_host[i].orig = mmc->ops;
	vw_host[i].ops = *mmc->ops;
	vw_host[i].ops.request = vw_request;
	if (vw_host[i].ops.set_ios)
		vw_host[i].ops.set_ios = vw_set_ios;
	/* aml_sdio marca a porta do Wi-Fi com rescan_entered=1: so varre no sdio_reinit() */
	if (mmc->rescan_entered) {
		vw_wifi_host = mmc;
		vw_irqc = vw_phys_to_virt(VW_SDIO_IRQC);	/* mapeia aqui, em contexto de processo */
		vw_irqs = vw_phys_to_virt(VW_SDIO_IRQC - 4);
		if (!vw_resgate_init) {
			hrtimer_setup(&vw_resgate, vw_resgate_fn, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
			vw_resgate_init = true;
		}
	}
	/* todos os hosts: o do SD tambem (ver vw_enable_sdio_irq) */
	if (vw_host[i].ops.enable_sdio_irq)
		vw_host[i].ops.enable_sdio_irq = vw_enable_sdio_irq;
	mmc->ops = &vw_host[i].ops;
	i = mmc_add_host(mmc);
	if (!i && mmc == vw_wifi_host && autoscan)
		sdio_reinit();
	return i;
}

void vw_mmc_remove_host(struct mmc_host *mmc)
{
	int i = vw_idx(mmc);

	mmc_remove_host(mmc);
	if (i >= 0) {
		mmc->ops = vw_host[i].orig;
		vw_host[i].mmc = NULL;
	}
}

/* ---- INT_SDIO fixo do 3.10 -> IRQ virtual do 7.2 (DT do mainline) ---- */
#include <linux/of.h>
#include <linux/of_irq.h>

unsigned int vw_int_sdio(void)
{
	static unsigned int virq;
	struct device_node *np;

	if (virq)
		return virq;
	np = of_find_compatible_node(NULL, NULL, "amlogic,meson8-sdio");
	if (!np)
		np = of_find_compatible_node(NULL, NULL, "amlogic,meson-mx-sdio");
	if (np) {
		virq = irq_of_parse_and_map(np, 0);
		of_node_put(np);
	}
	WARN_ONCE(!virq, "amlsdio-wrapper: IRQ do SDIO nao encontrado no DT\n");
	return virq;
}

static void __exit vw_compat_exit(void)
{
	if (vw_resgate_init)
		hrtimer_cancel(&vw_resgate);
	vw_unmap_all();
}

/* ---- clk_get_sys("clk81") do 3.10 -> clocks do no SDIO do mainline ---- */
#include <linux/clk.h>

struct clk *vw_clk_get_sys(const char *dev_id, const char *con_id)
{
	static struct clk *clkin;
	struct device_node *np;
	struct clk *core, *c;

	if (clkin)
		return clkin;
	np = of_find_compatible_node(NULL, NULL, "amlogic,meson-mx-sdio");
	if (!np)
		return ERR_PTR(-ENODEV);
	/* o gate do SDIO fica desligado quando o meson_mx_sdio sai: religa */
	core = of_clk_get_by_name(np, "core");
	if (!IS_ERR(core))
		clk_prepare_enable(core);
	c = of_clk_get_by_name(np, "clkin");
	of_node_put(np);
	if (!IS_ERR(c))
		clkin = c;
	return c;
}

/* ---- simbolos da plataforma/nucleo MMC da Amlogic ---- */
int ext_codec;			/* mach/sd.h: codec de audio externo; 0 nesta placa */

#include <linux/mmc/card.h>
unsigned int mmc_capacity(struct mmc_card *card)	/* nucleo MMC da Amlogic: setores */
{
	if (!card)
		return 0;
	if (mmc_card_sd(card) || mmc_card_mmc(card))
		return card->csd.capacity;
	return 0;
}

/* ---- API de GPIO da Amlogic (pino por nome) sobre gpiolib do 7.2 ---- */
#include <linux/gpio.h>		/* GPIOF_* legados, como o vendor usa */
#include <linux/gpio/consumer.h>
#include <linux/gpio/driver.h>
#include <linux/pinctrl/pinconf-generic.h>
#include "vw_gpio_names.h"

#define VW_PIN_AO	0x100

int amlogic_gpio_name_map_num(const char *name)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(vw_gpio_names); i++)
		if (!strcmp(vw_gpio_names[i].name, name))
			return (vw_gpio_names[i].ao ? VW_PIN_AO : 0) | vw_gpio_names[i].off;
	return -EINVAL;
}

struct gpio_desc *vw_pin_desc(unsigned int pin)
{
	struct gpio_device *gdev;
	struct gpio_desc *d;

	gdev = gpio_device_find_by_label((pin & VW_PIN_AO) ? "aobus-banks" : "cbus-banks");
	if (!gdev)
		return NULL;
	d = gpio_device_get_desc(gdev, pin & 0xff);
	gpio_device_put(gdev);
	return IS_ERR(d) ? NULL : d;
}

int amlogic_gpio_request_one(unsigned int pin, unsigned long flags, const char *label)
{
	struct gpio_desc *d = vw_pin_desc(pin);

	if (!d)
		return -ENODEV;
	if (flags & GPIOF_IN)
		return gpiod_direction_input(d);
	return gpiod_direction_output_raw(d, !!(flags & GPIOF_OUT_INIT_HIGH));
}

int amlogic_gpio_free(unsigned int pin, const char *label)
{
	return 0;
}

int amlogic_gpio_direction_input(unsigned int pin, const char *owner)
{
	struct gpio_desc *d = vw_pin_desc(pin);

	return d ? gpiod_direction_input(d) : -ENODEV;
}

int amlogic_gpio_direction_output(unsigned int pin, int value, const char *owner)
{
	struct gpio_desc *d = vw_pin_desc(pin);

	return d ? gpiod_direction_output_raw(d, value) : -ENODEV;
}

int amlogic_get_value(unsigned int pin, const char *owner)
{
	struct gpio_desc *d = vw_pin_desc(pin);

	return d ? gpiod_get_raw_value(d) : -ENODEV;
}

int amlogic_set_value(unsigned int pin, int value, const char *owner)
{
	struct gpio_desc *d = vw_pin_desc(pin);

	if (!d)
		return -ENODEV;
	gpiod_set_raw_value(d, value);
	return 0;
}

int amlogic_set_pull_up_down(unsigned int pin, unsigned int val, const char *owner)
{
	struct gpio_desc *d = vw_pin_desc(pin);

	if (!d)
		return -ENODEV;
	return gpiod_set_config(d, pinconf_to_config_packed(val ?
			PIN_CONFIG_BIAS_PULL_UP : PIN_CONFIG_BIAS_PULL_DOWN, 1));
}

/* GPIO IRQ routing for card detect: noted here, wired in compat/cd_irq.c */
int amlogic_gpio_to_irq(unsigned int pin, const char *owner, unsigned int flag)
{
	amlw_cd_note(pin, flag);
	return 0;
}

/* ---- pinctrl por nome de estado: mascaras do DT do LibreELEC HD18Q ---- */
#include <linux/pinctrl/consumer.h>

#define VW_PIN_MUX_0	0xc11080b0	/* PERIPHS_PIN_MUX_0; registrador n em +4n */

struct vw_mask { u8 reg; u32 mask; };
static const struct vw_pstate {
	const char *name;
	struct vw_mask set[1];
	struct vw_mask clr[3];
} vw_pstates[] = {
	{ "sd_clk_cmd_pins",   { {2, 0xc00} },       { {6, 0x3f000000}, {8, 0x3f},  {2, 0xf0} } },
	{ "sd_all_pins",       { {2, 0xfc00} },      { {6, 0x3f000000}, {8, 0x63f}, {2, 0xf0} } },
	{ "sd_1bit_pins",      { {2, 0x8c00} },      { {6, 0x3f000000}, {8, 0x3f},  {2, 0xf0} } },
	{ "emmc_clk_cmd_pins", { {6, 0xc0000000} },  { {2, 0x6c2fc00},  {8, 0x3f},  {7, 0xc0000} } },
	{ "emmc_all_pins",     { {6, 0xfc000000} },  { {2, 0x6c2fc00},  {8, 0x3f},  {4, 0x6c000000} } },
	{ "sdio_clk_cmd_pins", { {8, 0x03} },        { {6, 0x3f000000}, {2, 0xfc00}, {5, 0x6c00} } },
	{ "sdio_all_pins",     { {8, 0x3f} },        { {6, 0x3f000000}, {2, 0xfc00}, {5, 0x6c00} } },
};

static int vw_pinctrl_token;
static DEFINE_SPINLOCK(vw_mux_lock);

struct pinctrl *vw_devm_pinctrl_get(struct device *dev)
{
	/* mapeia a janela do pinmux aqui (contexto de processo), nao no select */
	if (!vw_phys_to_virt(VW_PIN_MUX_0))
		return ERR_PTR(-ENOMEM);
	return (struct pinctrl *)&vw_pinctrl_token;
}

void vw_devm_pinctrl_put(struct pinctrl *p)
{
}

struct pinctrl_state *vw_pinctrl_lookup_state(struct pinctrl *p, const char *name)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(vw_pstates); i++)
		if (!strcmp(vw_pstates[i].name, name))
			return (struct pinctrl_state *)&vw_pstates[i];
	return ERR_PTR(-ENODEV);
}

int vw_pinctrl_select_state(struct pinctrl *p, struct pinctrl_state *s)
{
	const struct vw_pstate *st = (const struct vw_pstate *)s;
	unsigned long flags;
	void __iomem *r;
	int i;

	spin_lock_irqsave(&vw_mux_lock, flags);
	for (i = 0; i < ARRAY_SIZE(st->clr); i++) {
		r = vw_phys_to_virt(VW_PIN_MUX_0 + 4 * st->clr[i].reg);
		writel(readl(r) & ~st->clr[i].mask, r);
	}
	for (i = 0; i < ARRAY_SIZE(st->set); i++) {
		r = vw_phys_to_virt(VW_PIN_MUX_0 + 4 * st->set[i].reg);
		writel(readl(r) | st->set[i].mask, r);
	}
	spin_unlock_irqrestore(&vw_mux_lock, flags);
	return 0;
}
