#!/usr/bin/env bash
set -Eeuo pipefail

# Packs a Samsung/Odin-flashable boot.tar.md5.
#
# Modes:
#   1) Wrap an existing boot image:
#        tools/pack_boot_odin.sh --boot-image path/to/boot.img [--out out]
#   2) Repack a stock boot image with a newly built kernel Image (requires magiskboot):
#        tools/pack_boot_odin.sh --stock-boot path/to/stock_boot.img --kernel out/arch/arm64/boot/Image [--out out]
#
# Output:
#   <out>/boot.img      (when repacking)
#   <out>/boot.tar
#   <out>/boot.tar.md5  (Odin-ready)

usage() {
  cat <<'EOF'
Uso:
  tools/pack_boot_odin.sh --boot-image boot.img [--out out]
  tools/pack_boot_odin.sh --stock-boot stock_boot.img --kernel out/arch/arm64/boot/Image [--out out]

Opções:
  --boot-image PATH   boot.img já pronto para empacotar em tar.md5
  --stock-boot PATH   boot.img stock para desempacotar e reempacotar com novo kernel
  --kernel PATH       Image/Kernel a injetar (padrão: out/arch/arm64/boot/Image)
  --out DIR           diretório de saída (padrão: out)
  -h, --help          mostra esta ajuda
EOF
}

OUT_DIR="out"
BOOT_IMAGE=""
STOCK_BOOT=""
KERNEL_IMAGE=""

while (($# > 0)); do
  case "$1" in
    --boot-image) BOOT_IMAGE="$2"; shift 2 ;;
    --stock-boot) STOCK_BOOT="$2"; shift 2 ;;
    --kernel) KERNEL_IMAGE="$2"; shift 2 ;;
    --out) OUT_DIR="$2"; shift 2 ;;
    -h|--help) usage; exit 0 ;;
    *) echo "Argumento desconhecido: $1" >&2; usage >&2; exit 2 ;;
  esac
done

mkdir -p "$OUT_DIR"

if [[ -n "$BOOT_IMAGE" && -n "$STOCK_BOOT" ]]; then
  echo "Erro: use --boot-image OU --stock-boot, não ambos." >&2
  exit 2
fi

if [[ -z "$BOOT_IMAGE" && -z "$STOCK_BOOT" ]]; then
  echo "Erro: informe --boot-image ou --stock-boot." >&2
  usage >&2
  exit 2
fi

if [[ -n "$STOCK_BOOT" ]]; then
  if [[ -z "$KERNEL_IMAGE" ]]; then
    KERNEL_IMAGE="$OUT_DIR/arch/arm64/boot/Image"
  fi
  if [[ ! -f "$STOCK_BOOT" ]]; then
    echo "Erro: stock boot não encontrado: $STOCK_BOOT" >&2
    exit 1
  fi
  if [[ ! -f "$KERNEL_IMAGE" ]]; then
    echo "Erro: kernel não encontrado: $KERNEL_IMAGE" >&2
    exit 1
  fi
  if ! command -v magiskboot >/dev/null 2>&1; then
    echo "Erro: magiskboot não encontrado no PATH." >&2
    echo "Instale o Magiskboot ou forneça um --boot-image já pronto." >&2
    exit 1
  fi

  WORK_DIR="$(mktemp -d "$OUT_DIR/boot-repack.XXXXXX")"
  trap 'rm -rf "$WORK_DIR"' EXIT
  cp -f "$STOCK_BOOT" "$WORK_DIR/boot.img"
  cp -f "$KERNEL_IMAGE" "$WORK_DIR/kernel.new"

  (
    cd "$WORK_DIR"
    magiskboot unpack boot.img
    # magiskboot names the kernel as 'kernel' after unpack
    if [[ ! -f kernel ]]; then
      echo "Erro: magiskboot não extraiu o kernel do boot.img stock." >&2
      exit 1
    fi
    cp -f kernel.new kernel
    magiskboot repack boot.img
  )

  NEW_BOOT="$WORK_DIR/new-boot.img"
  if [[ ! -f "$NEW_BOOT" ]]; then
    echo "Erro: magiskboot não gerou new-boot.img." >&2
    exit 1
  fi
  BOOT_IMAGE="$OUT_DIR/boot.img"
  cp -f "$NEW_BOOT" "$BOOT_IMAGE"
  echo "boot.img gerado: $BOOT_IMAGE"
fi

if [[ ! -f "$BOOT_IMAGE" ]]; then
  echo "Erro: boot.img não encontrado: $BOOT_IMAGE" >&2
  exit 1
fi

BOOT_BASENAME="boot.img"
TMP_TAR="$OUT_DIR/boot.tar"
TMP_MD5="$OUT_DIR/boot.tar.md5"

# Odin expects a tar (ustar) containing boot.img; md5 is appended as text.
cp -f "$BOOT_IMAGE" "$OUT_DIR/$BOOT_BASENAME"
tar --format=ustar -C "$OUT_DIR" -cf "$TMP_TAR" "$BOOT_BASENAME"
md5sum -t "$TMP_TAR" >> "$TMP_TAR"
mv -f "$TMP_TAR" "$TMP_MD5"

echo "Odin package criado: $TMP_MD5"
