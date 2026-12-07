/* embute o overlay compilado (build/aml_sdio-s805-mxq.dtbo) */
	.section .rodata
	.balign 8
	.global vw_dtbo_start
	.global vw_dtbo_end
vw_dtbo_start:
	.incbin "aml_sdio-s805-mxq.dtbo"
vw_dtbo_end:
