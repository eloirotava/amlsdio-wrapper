# amlsdio-wrapper

Driver SDIO **vendor** da Amlogic (`aml_sdio`, do kernel 3.10 do LibreELEC-AML)
rodando sem alteracao de fonte no Linux 7.2 (S805 / Meson8b, MXQ). Abordagem
"wrap first": o fonte do fabricante fica intocado em `vendor/` e `vendor-inc/`;
tudo que o 7.2 nao oferece fica em `compat/`, mais dois patches de API pequenos.

## Origem

- `vendor/`: `drivers/amlogic/mmc` de dtechsrv/linux-amlogic `1be06c23`
  (o kernel do LibreELEC-AML 9.2.8.21) + patch LE `018-reduce-sdio-log-messages`.
- `vendor-inc/`: headers `mach/`, `plat/`, `linux/amlogic/` do mesmo commit
  (hashes em `vendor-inc/.vendor-inc.sha256`).
- `dt/`: no `amlogic,aml_sdio` copiado do DT do LibreELEC HD18Q, aplicado
  como overlay em tempo de execucao (o DT do mainline nao muda).

## O que a compat faz

| 3.10 / Amlogic | 7.2 |
|---|---|
| `mach/io.h` com enderecos fisicos | `ioremap` sob demanda em janelas de 1 MiB |
| `INT_SDIO` fixo | IRQ do no `amlogic,meson-mx-sdio` do DT mainline |
| `clk_get_sys("clk81")` | clock `clkin` do mesmo no; liga o gate `core` |
| GPIO por nome (`CARD_6`, `GPIOX_11`) | gpiolib (`cbus-banks`/`aobus-banks`) |
| pinctrl por estado (`sdio_all_pins`...) | mesmas mascaras setmask/clrmask do LE nos `PERIPHS_PIN_MUX` |
| `host->alldev_claim` (nucleo MMC da Amlogic) | semaforo unico em `.request` e `.set_ios` das duas portas |
| `sdio_reinit()` (plataforma Wi-Fi da Amlogic) | exportado; `autoscan=1` varre a porta do Wi-Fi no probe |

Duas correcoes de comportamento, ambas na compat (vendor intocado):

- **DAT1 ja baixa ao armar a IRQ** (`dat1check=1`): o `enable_sdio_irq` do vendor
  limpa o IF_INT e arma deteccao por borda; se o cartao ja segura a DAT1, a
  interrupcao se perdia ate o proximo evento (dezenas de ms parado).
- **Wakeup perdido da thread SDIO**: o driver Wi-Fi pede TX com
  `mmc_signal_sdio_irq()` enquanto a `ksdioirqd` ainda trabalha; ela dormia ate a
  proxima IRQ real. A compat a reacorda se `sdio_irq_pending` estiver marcado.

## Uso (S805 MXQ, Armbian 7.2.7-edge-meson)

```sh
make                                    # duas portas (Wi-Fi A + SD B)
make DTSO=dt/aml_sdio-s805-mxq-sem-sd.dtso   # so o Wi-Fi (soquete SD com defeito)

rmmod meson_mx_sdio
insmod build/aml_sdio_dt.ko             # overlay DT (carregar antes)
insmod build/aml_sdio_w.ko
modprobe mac80211
insmod ssvwrap-s.ko stacfgpath=/caminho/ssv6051-wifi.cfg
```

- O `ssv6xxx.ko` do Armbian precisa ficar fora (ele pega o chip pelo modalias).
- Usar o firmware `ssv6051-sw.bin` do LibreELEC (versao 12978). O do Armbian
  (81176 bytes) nao envia `SOC_EVT_WATCHDOG_TRIGGER` e o driver reinicia o chip
  a cada 10 s, com qualquer SDIO.

## Resultado (05/12/2026, AP a -59 dBm, TCP puro, cliente tambem no Wi-Fi)

| SDIO | RX caixa | TX caixa |
|---|---|---|
| meson-mx-sdio (mainline) | ~2 Mbit/s | ~0 (trava) |
| **aml_sdio vendor (este)** | **11,8-15,5** | **6,7** |
| LibreELEC 3.10 (referencia, via ssh) | 13,6 | 10 |

## Limitacoes conhecidas

- Sem IRQ de deteccao de cartao no SD (as linhas `INT_GPIO_n` do 3.10 passam pelo
  `meson-gpio-intc`): o CD so e lido no probe. Polling nao e usado porque cada
  consulta remuxa os pinos para a porta B e o Wi-Fi perde a DAT1.
- Nao usar `unbind`/`rmmod` com o Wi-Fi ativo: o `remove` do vendor faz `iounmap`
  antes de `mmc_remove_host` (oops).
