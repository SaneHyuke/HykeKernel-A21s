# HykeKernel A21s

Kernel Linux 5.10.276-rc2 para o Samsung Galaxy A21s (SM-A217F/M), com SoC Exynos 850 (S5E3830), migrado para a base oficial `android12-5.10-lts`.

## Estado

O port está em desenvolvimento e ainda não foi validado em hardware. A árvore contém apenas os alvos de dispositivo A21s; DTS, defconfig, painéis e firmwares específicos de A12s/M12s foram removidos. A base Android 12 inclui earlycon UART0 e `ramoops` em `0xf1310000` com tamanho de `0x8000`.

## Principais integrações

- Device Trees A21s `a21s_eur_open_w00_r00`, `r01`, `r02`, `r03` e `r06`.
- Defconfig `exynos850-a21snsxx_defconfig` e configuração DTBO `arch/arm64/configs/dtbo/a21s.cfg`.
- Painéis TD4150, HX83104 e NT36575.
- Touchscreen Himax HX83112A, Synaptics TD4150 e Novatek NT36675.
- Mali Bifrost r38p1 selecionado para o A21s (Android S/vendor); r49p1 permanece disponível no Kconfig.
- SensorHub Nacho, câmeras GM2/HI1336/GC02M1/4HA/SR846, PMIC S2MPB03 e drivers de carga S2MU106.
- Firmwares A21s incorporados por `firmware/Makefile`, incluindo conversão de `.ihex` para `.bin`.

## Compilação

O script `build.sh` configura o defconfig A21s quando necessário e compila
`Image`, módulos, Device Trees e `dtbo.img` (quando habilitado pela configuração):

```bash
./build.sh
JOBS=8 OUT_DIR=out-a21s ./build.sh
./build.sh menuconfig
./build.sh clean
```

### GCC (padrão do script)

```bash
sudo apt install gcc-aarch64-linux-gnu bc bison flex libssl-dev libelf-dev dwarves
JOBS=8 OUT_DIR=out-a21s ./build.sh
```

### Clang (recomendado, compatível com `build.config.a21s`)

O `build.config.a21s` define `CLANG_VERSION=clang-r450784e` e `LLVM=1`. Coloque o
Clang em `toolchains/clang/host/linux-x86/<CLANG_VERSION>/bin/clang` (ou aponte
`CLANG_DIR`):

```bash
mkdir -p toolchains/clang/host/linux-x86/clang-r450784e
curl -L "https://android.googlesource.com/platform/prebuilts/clang/host/linux-x86/+archive/refs/heads/android-gs-bluejay-5.10-android13-qpr3/clang-r450784e.tar.gz" \
  -o /tmp/clang-r450784e.tar.gz
tar -xzf /tmp/clang-r450784e.tar.gz -C toolchains/clang/host/linux-x86/clang-r450784e
rm -f /tmp/clang-r450784e.tar.gz

TOOLCHAIN=clang CLANG_VERSION=clang-r450784e JOBS=8 OUT_DIR=out-a21s ./build.sh
```

Também é possível compilar manualmente:

```bash
make O=out ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- exynos850-a21snsxx_defconfig
make -j$(nproc) O=out ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu-
```

Para compilar apenas os Device Trees:

```bash
make -j$(nproc) O=out ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- dtbs
```

O arquivo `build.config.a21s` também define os alvos `Image`, `modules` e `dtbs` para o fluxo de build Android.

## Empacotamento para Odin (Samsung)

O script `tools/pack_boot_odin.sh` gera um pacote `.tar.md5` para flash via Odin.

Reempacotar um `boot.img` stock com o kernel compilado (requer `magiskboot`):

```bash
tools/pack_boot_odin.sh --stock-boot stock_boot.img --kernel out-a21s/arch/arm64/boot/Image --out out-a21s
# gera: out-a21s/boot.img e out-a21s/boot.tar.md5
```

Empacotar um `boot.img` já pronto:

```bash
tools/pack_boot_odin.sh --boot-image boot.img --out out-a21s
# gera: out-a21s/boot.tar.md5
```

## Backports pontuais do Linux 7.2

A base permanece no Linux 5.10. As decisões abaixo refletem os arquivos presentes
nesta árvore; não se deve adicionar suporte de hardware ou callbacks sem
evidência específica do A21s.

| Passo | Estado nesta árvore | Decisão |
| --- | --- | --- |
| Clock APM/I3C | O driver do SoC é `drivers/clk/samsung/clk-s5e3830.c`; `CLK_IGNORE_UNUSED` está definido no kernel. | Preservar os clocks APM/I3C identificados. Não há `clk-exynos850.c` nem tabela `cpu_pll_rates` para receber o sentinel PLL. |
| PMU / suspend | `drivers/soc/samsung/exynos-pmu.c` não contém `syscore_ops`; o fluxo de suspend/resume e seus callbacks `syscore` estão em `drivers/soc/samsung/exynos-pm.c`. | Não adicionar um segundo callback de resume sem um defeito reproduzível. |
| PMIC | `drivers/mfd/sec-core.c` não contém a mensagem `"DMA mask not set"`. | Nenhuma alteração necessária por esse motivo. |
| ACPM / TMU | O código ACPM TMU existe em `drivers/thermal/samsung/exynos_acpm_tmu.c` e `exynos_tmu_v2.c`. Não foram encontrados nós TMU, zona térmica ou `acpm_tmu` nos DTS do A21s. O IPC ACPM tem timeout de resposta de 50 ms. | O driver não está ausente, mas a configuração da placa não foi localizada. Não inventar nós DTS, comandos ou parâmetros de sensor. |
| UFS / DMA | Não há `drivers/ufs/host/` nesta árvore nem referências UFS nos DTS do A21s. | Não forçar uma máscara DMA sem driver, evidência de hardware e validação. |

O sentinel PLL sugerido para `clk-exynos850.c` não foi aplicado porque esse
arquivo e a tabela citada não existem nesta base. As mudanças de clock devem
permanecer pontuais; os demais passos ficam sem alterações até haver necessidade
e informações específicas suficientes para implementá-los e testá-los.

## Créditos

- Base comum Android 12 LTS e vendor Exynos 850.
- Comunidade `samsungexynos850/atlas`, usada como referência de hardware e drivers A21s.
- Samsung e comunidade Linux.

## Aviso

Use por sua conta e risco. Faça backup completo antes de instalar uma versão em desenvolvimento.
