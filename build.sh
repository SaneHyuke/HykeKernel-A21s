#!/usr/bin/env bash

set -Eeuo pipefail

ROOT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
OUT_DIR="${OUT_DIR:-$ROOT_DIR/out}"
JOBS="${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || printf '1')}"
ARCH="arm64"
DEFCONFIG="${DEFCONFIG:-exynos850-a21snsxx_defconfig}"
CROSS_COMPILE="${CROSS_COMPILE:-aarch64-linux-gnu-}"
TOOLCHAIN="${TOOLCHAIN:-gcc}"
MAKE_BIN="${MAKE:-make}"

if [[ "$OUT_DIR" != /* ]]; then
	OUT_DIR="$ROOT_DIR/$OUT_DIR"
fi

usage() {
	cat <<'EOF'
Uso: ./build.sh [build|defconfig|menuconfig|clean] [alvos do make...]

Comandos:
  build       Configura o out/ se necessário e compila Image, módulos,
              Device Trees e dtbo.img quando a configuração o habilita.
  defconfig   Gera a configuração A21s padrão em OUT_DIR.
  menuconfig  Abre o configurador usando o .config atual ou o defconfig A21s.
  clean       Remove somente os artefatos gerados no OUT_DIR.

Variáveis:
  OUT_DIR=out                 diretório de saída
  JOBS=8                      número de tarefas paralelas
  DEFCONFIG=exynos850-a21snsxx_defconfig
  CROSS_COMPILE=aarch64-linux-gnu-
  TOOLCHAIN=gcc|clang         GCC é o padrão; clang usa toolchains/fetch-clang.sh
  CLANG_VERSION=clang-r614150 versão usada quando TOOLCHAIN=clang
  CLANG_DIR=/caminho/clang    diretório que contém bin/clang
  RECONFIGURE=1               regenera o defconfig antes do build

Exemplos:
  ./build.sh
  JOBS=8 OUT_DIR=out-a21s ./build.sh
  ./build.sh menuconfig
  TOOLCHAIN=clang ./build.sh
  ./build.sh build dtbs
EOF
}

action="${1:-build}"
if (($# > 0)); then
	shift
fi

if [[ "$action" == "help" || "$action" == "--help" || "$action" == "-h" ]]; then
	usage
	exit 0
fi

if ! command -v "$MAKE_BIN" >/dev/null 2>&1; then
	echo "Erro: make não encontrado: $MAKE_BIN" >&2
	exit 1
fi

make_kernel() {
	"$MAKE_BIN" -C "$ROOT_DIR" "O=$OUT_DIR" "ARCH=$ARCH" \
		"CROSS_COMPILE=$CROSS_COMPILE" "${make_tool_args[@]}" "$@"
}

make_tool_args=()
case "$action" in
	clean)
		make_kernel clean
		exit 0
		;;
	build|defconfig|menuconfig)
		;;
	*)
		echo "Comando desconhecido: $action" >&2
		usage >&2
		exit 2
		;;
esac

case "$TOOLCHAIN" in
	gcc)
		if ! command -v "${CROSS_COMPILE}gcc" >/dev/null 2>&1; then
			echo "Erro: compilador não encontrado: ${CROSS_COMPILE}gcc" >&2
			echo "Instale o cross-compiler AArch64 ou defina CROSS_COMPILE." >&2
			exit 1
		fi
		;;
	clang)
		CLANG_VERSION="${CLANG_VERSION:-clang-r614150}"
		if [[ -n "${CLANG_DIR:-}" ]]; then
			clang_bin="$CLANG_DIR/bin"
			if [[ ! -x "$clang_bin/clang" ]]; then
				echo "Erro: clang não encontrado em $clang_bin" >&2
				exit 1
			fi
		else
			clang_bin="$ROOT_DIR/toolchains/clang/host/linux-x86/$CLANG_VERSION/bin"
			if [[ ! -x "$clang_bin/clang" ]]; then
				fetch_script="$ROOT_DIR/toolchains/fetch-clang.sh"
				if [[ ! -x "$fetch_script" ]]; then
					echo "Erro: clang não encontrado em $clang_bin" >&2
					echo "Defina CLANG_DIR ou instale toolchains/fetch-clang.sh." >&2
					exit 1
				fi
				"$fetch_script" "$CLANG_VERSION"
			fi
		fi
		PATH="$clang_bin:$PATH"
		export PATH
		make_tool_args+=(LLVM=1)
		;;
	*)
		echo "Erro: TOOLCHAIN deve ser gcc ou clang (recebido: $TOOLCHAIN)" >&2
		exit 2
		;;
esac

if [[ "$action" == "defconfig" ]]; then
	make_kernel "$DEFCONFIG"
	exit 0
fi

if [[ "$action" == "menuconfig" ]]; then
	if [[ ! -s "$OUT_DIR/.config" ]]; then
		make_kernel "$DEFCONFIG"
	fi
	make_kernel menuconfig
	exit 0
fi

if [[ ! -s "$OUT_DIR/.config" || "${RECONFIGURE:-0}" == "1" ]]; then
	make_kernel "$DEFCONFIG"
fi
make_kernel olddefconfig

if (($# > 0)); then
	build_targets=("$@")
else
	build_targets=(Image modules dtbs)
	if grep -Eq '^CONFIG_BUILD_ARM64_DTBO_CFG="[^"]+"$' "$OUT_DIR/.config"; then
		build_targets+=(dtbo.img)
	fi
fi

make_kernel -j"$JOBS" "${build_targets[@]}"

echo
echo "Build concluído. Saída: $OUT_DIR"
for artifact in \
	"$OUT_DIR/arch/arm64/boot/Image" \
	"$OUT_DIR/arch/arm64/boot/dtbo.img" \
	"$OUT_DIR/arch/arm64/boot/dts/exynos/s5e3830.dtb" \
	"$OUT_DIR/vmlinux" \
	"$OUT_DIR/System.map"; do
	if [[ -f "$artifact" ]]; then
		echo "  $artifact"
	fi
done
