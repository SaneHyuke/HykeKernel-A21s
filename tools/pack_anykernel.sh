#!/usr/bin/env bash
set -Eeuo pipefail

# Creates an AnyKernel3 flashable zip with the built kernel Image.
#
# Usage:
#   tools/pack_anykernel.sh [--kernel out-a21s/arch/arm64/boot/Image] [--out out-a21s]

OUT_DIR="out-a21s"
KERNEL_IMAGE=""

while (($# > 0)); do
  case "$1" in
    --kernel) KERNEL_IMAGE="$2"; shift 2 ;;
    --out) OUT_DIR="$2"; shift 2 ;;
    -h|--help)
      echo "Uso: tools/pack_anykernel.sh [--kernel out-a21s/arch/arm64/boot/Image] [--out out-a21s]"
      exit 0
      ;;
    *) echo "Argumento desconhecido: $1" >&2; exit 2 ;;
  esac
done

ROOT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
AK_DIR="$ROOT_DIR/anykernel"

if [[ -z "$KERNEL_IMAGE" ]]; then
  KERNEL_IMAGE="$OUT_DIR/arch/arm64/boot/Image"
fi

if [[ ! -d "$AK_DIR" ]]; then
  echo "Erro: diretório AnyKernel não encontrado: $AK_DIR" >&2
  exit 1
fi
if [[ ! -f "$KERNEL_IMAGE" ]]; then
  echo "Erro: kernel Image não encontrado: $KERNEL_IMAGE" >&2
  exit 1
fi

mkdir -p "$OUT_DIR"
ZIP_NAME="HykeKernel-A21s-AnyKernel3.zip"
TMP_DIR="$(mktemp -d "$OUT_DIR/anykernel.XXXXXX")"
trap 'rm -rf "$TMP_DIR"' EXIT

cp -a "$AK_DIR/." "$TMP_DIR/"
cp -f "$KERNEL_IMAGE" "$TMP_DIR/Image"

rm -f "$OUT_DIR/$ZIP_NAME"
(
  cd "$TMP_DIR"
  zip -r9 "$OLDPWD/$OUT_DIR/$ZIP_NAME" . -x '*.git*'
)

echo "AnyKernel3 zip criado: $OUT_DIR/$ZIP_NAME"
