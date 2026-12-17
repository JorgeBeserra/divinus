#!/bin/sh
# Monta a imagem completa de 8 MB (para gravar com o CH341A) da A28.
#
# Uso:
#   sh montar_imagem.sh u-boot-xm232-nor.bin uImage.xm232 rootfs.squashfs SAIDA.bin
#
# Layout (o mesmo do OpenIPC 8 MB):
#   0x000000 boot   256 KB  u-boot-xm232-nor.bin (OpenIPC)
#   0x040000 env     64 KB  vazio (o U-Boot usa o ambiente padrão)
#   0x050000 kernel   2 MB  uImage.xm232 (com o patch kernel/0001-...)
#   0x250000 rootfs   5 MB  rootfs.squashfs
#   0x750000 overlay 704 KB vazio (jffs2 criado no primeiro boot)
set -e
UB=$1; K=$2; RF=$3; OUT=$4
[ -f "$UB" ] && [ -f "$K" ] && [ -f "$RF" ] && [ -n "$OUT" ] || { sed -n 2,13p "$0"; exit 1; }
chk() { [ $(stat -c %s "$1") -le $2 ] || { echo "ERRO: $1 maior que $2 bytes"; exit 1; }; }
chk "$UB" $((0x40000)); chk "$K" $((0x200000)); chk "$RF" $((0x500000))
tr '\0' '\377' < /dev/zero | head -c 8388608 > "$OUT"
dd if="$UB" of="$OUT" conv=notrunc bs=1 seek=0 status=none
dd if="$K" of="$OUT" conv=notrunc bs=64k seek=5 status=none
dd if="$RF" of="$OUT" conv=notrunc bs=64k seek=37 status=none
echo "ok: $OUT"; md5sum "$OUT"
python3 -c "import zlib,sys;print('CRC32 %08X'%zlib.crc32(open(sys.argv[1],'rb').read()))" "$OUT" 2>/dev/null || true
