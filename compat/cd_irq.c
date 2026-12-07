// SPDX-License-Identifier: GPL-2.0
/*
 * Card detect for the SD port, the vendor way.
 *
 * With irq_in/irq_out in the DT, the vendor probe calls amlogic_gpio_to_irq()
 * to route gpio_cd (CARD_6) to two GPIO interrupt lines (falling = card in,
 * rising = card out) and then request_threaded_irq(INT_GPIO_0 + line, ...)
 * for each, with its own handler and thread (which calls mmc_detect_change).
 *
 * On a current kernel those lines are inputs of meson-gpio-intc; the Meson8b
 * pin controller has no gpio-to-irq, so the input number comes from the
 * mainline pinctrl-meson8b bank table (cbus pin offset -> irq_first) and the
 * IRQ is mapped on the gpio-intc node directly. The Meson8b controller has no "both edges" mode, so
 * one IRQ is used and its edge is flipped after each event; each event is
 * handed to the vendor handler/thread registered for that edge. vendor/ is
 * untouched: compat.h redirects the vendor's request_threaded_irq here.
 *
 * Anything going wrong here is not fatal: the probe goes on and the card is
 * only seen at load time, as before.
 */
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/gpio/consumer.h>
#include <linux/of.h>
#include <linux/irqdomain.h>
#include <mach/irqs.h>
#include <mach/gpio.h>

struct gpio_desc *vw_pin_desc(unsigned int pin);
unsigned int vw_int_sdio(void);
/* the vendor's card detect handler: only its requests are card detect lines */
irqreturn_t aml_sd_irq_cd(int irq, void *dev_id);

static struct {
	bool routed;
	unsigned int pin;
	int type;		/* GPIO_IRQ_RISING / GPIO_IRQ_FALLING */
	irq_handler_t handler, thread;
	void *dev;
} lines[8];

static struct gpio_desc *cd_desc;
static int cd_virq = -1;

/* amlogic_gpio_to_irq(): remember which line carries which pin and edge */
void amlw_cd_note(unsigned int pin, unsigned int flag)
{
	unsigned int b = flag & 7;

	lines[b].routed = true;
	lines[b].pin = pin;
	lines[b].type = (flag >> 16) & 3;
}

/* pinctrl-meson8b BANK(): cbus pin offsets [first, last] -> gpio-intc irq_first */
static const struct { u8 first, last, irq_first; } cd_banks[] = {
	{ 47, 53, 43 },		/* CARD_0..CARD_6 */
};

static int cd_map_irq(unsigned int pin)
{
	struct irq_fwspec spec = { .param_count = 2 };
	struct device_node *np;
	unsigned int i, off = pin & 0xff;
	int virq = -ENOENT;

	if (pin & ~0xffu)		/* AO pins: not wired here */
		return -EINVAL;
	for (i = 0; i < ARRAY_SIZE(cd_banks); i++)
		if (off >= cd_banks[i].first && off <= cd_banks[i].last)
			spec.param[0] = cd_banks[i].irq_first + off - cd_banks[i].first;
	if (!spec.param[0])
		return -EINVAL;
	np = of_find_compatible_node(NULL, NULL, "amlogic,meson8b-gpio-intc");
	if (!np)
		return -ENODEV;
	spec.fwnode = of_fwnode_handle(np);
	spec.param[1] = IRQ_TYPE_EDGE_FALLING;
	virq = irq_create_fwspec_mapping(&spec);
	of_node_put(np);
	return virq ? virq : -ENXIO;
}

static irqreturn_t cd_thread(int irq, void *unused)
{
	int level = gpiod_get_raw_value(cd_desc);	/* 0 = card in */
	int edge = level ? GPIO_IRQ_RISING : GPIO_IRQ_FALLING;
	int b;

	for (b = 0; b < 8; b++) {
		if (!lines[b].handler || lines[b].type != edge)
			continue;
		if (lines[b].handler(INT_GPIO_0 + b, lines[b].dev) == IRQ_WAKE_THREAD &&
		    lines[b].thread)
			lines[b].thread(INT_GPIO_0 + b, lines[b].dev);
	}
	/* next event: the opposite edge */
	irq_set_irq_type(cd_virq, level ? IRQ_TYPE_EDGE_FALLING : IRQ_TYPE_EDGE_RISING);
	return IRQ_HANDLED;
}

int amlw_cd_request_threaded_irq(unsigned int irq, irq_handler_t handler,
				 irq_handler_t thread, unsigned long flags,
				 const char *name, void *dev)
{
	unsigned int b;
	int level, ret;

	/* not a card detect line (e.g. INT_SDIO, a virtual IRQ): untouched */
	if (handler != (irq_handler_t)aml_sd_irq_cd || irq < INT_GPIO_0 || irq > INT_GPIO_0 + 7)
		return (request_threaded_irq)(irq, handler, thread, flags, name, dev);

	b = irq - INT_GPIO_0;
	if (!lines[b].routed) {
		pr_warn("amlsdio-wrapper: GPIO IRQ line %u not routed, card detect off\n", b);
		return 0;
	}
	lines[b].handler = handler;
	lines[b].thread = thread;
	lines[b].dev = dev;
	if (cd_virq >= 0)
		return 0;

	cd_desc = vw_pin_desc(lines[b].pin);
	if (!cd_desc || gpiod_direction_input(cd_desc)) {
		pr_warn("amlsdio-wrapper: card detect GPIO unavailable, card seen at load only\n");
		return 0;
	}
	ret = cd_map_irq(lines[b].pin);
	if (ret <= 0) {
		pr_warn("amlsdio-wrapper: card detect GPIO has no IRQ (%d), card seen at load only\n", ret);
		return 0;
	}
	cd_virq = ret;
	level = gpiod_get_raw_value(cd_desc);
	ret = (request_threaded_irq)(cd_virq, NULL, cd_thread,
			IRQF_ONESHOT | (level ? IRQF_TRIGGER_FALLING : IRQF_TRIGGER_RISING),
			"aml_sdio_cd", NULL);
	if (ret) {
		pr_warn("amlsdio-wrapper: card detect IRQ %d failed (%d), card seen at load only\n",
			cd_virq, ret);
		cd_virq = -1;
		return 0;
	}
	pr_info("amlsdio-wrapper: card detect on IRQ %d (card %s)\n", cd_virq, level ? "out" : "in");
	return 0;
}

/*
 * The vendor remove() frees INT_SDIO but never its card detect lines: release
 * ours there too, so no handler outlives the module.
 */
void amlw_cd_free_irq(unsigned int irq, void *dev)
{
	(free_irq)(irq, dev);
	if (irq == vw_int_sdio() && cd_virq >= 0) {
		(free_irq)(cd_virq, NULL);
		cd_virq = -1;
	}
}
