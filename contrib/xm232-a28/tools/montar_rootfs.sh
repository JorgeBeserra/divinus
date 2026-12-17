#!/bin/sh
# Monta o rootfs (squashfs) da A28 PTZ a partir de um rootfs OpenIPC xm232,
# dos arquivos deste diretório (contrib/xm232-a28) e dos binários compilados.
#
# Uso:
#   sh montar_rootfs.sh BASE.squashfs PECAS_DIR SAIDA.squashfs
#
# BASE.squashfs  rootfs.squashfs.xm232 do OpenIPC (openipc.xm232-nor-lite.tgz)
# PECAS_DIR      pasta com: divinus, ispcor, mmzreset, xm232.bin, kmotor.ko
#                e st/ (o chroot do isp do fabricante). kmotor.ko e st/ são
#                do firmware original; o jeito mais simples de obter é copiar
#                de usr/lib/ptz do rootfs do Release (unsquashfs).
# Precisa de squashfs-tools (unsquashfs, mksquashfs) e patch. Rodar como root
# (ou com fakeroot) para manter dono e permissões.
set -e
BASE=$1; P=$2; OUT=$3
[ -f "$BASE" ] && [ -d "$P" ] && [ -n "$OUT" ] || { sed -n 2,14p "$0"; exit 1; }
C=$(cd "$(dirname "$0")/.." && pwd)
T=$(mktemp -d); R=$T/r
unsquashfs -q -d $R "$BASE"

# USB do fabricante para o Wi-Fi (dwc2/xm_usb0) e os módulos do vendor antes da rede
patch -s --no-backup-if-mismatch -p2 -d $R < $C/firmware/rootfs-usb-vendor.patch || \
	echo "aviso: rootfs-usb-vendor.patch não aplicou (base diferente?), confira etc/wireless/usb"
[ -f $R/etc/init.d/S70vendor ] && mv $R/etc/init.d/S70vendor $R/etc/init.d/S39vendor

# scripts e configuração
cp $C/rootfs/etc/init.d/S39vendor $C/rootfs/etc/init.d/S40network $C/rootfs/etc/init.d/S95ptz $R/etc/init.d/
cp $C/rootfs/etc/divinus.yaml $R/etc/
cp $C/rootfs/usr/bin/load_xiongmai $R/usr/bin/
chmod 755 $R/etc/init.d/S39vendor $R/etc/init.d/S40network $R/etc/init.d/S95ptz $R/usr/bin/load_xiongmai

# /usr/lib/ptz
D=$R/usr/lib/ptz; mkdir -p $D
cp $C/rootfs/usr/lib/ptz/pinos_sensor.sh $C/rootfs/usr/lib/ptz/so-ptz.txt $D/
for f in divinus ispcor mmzreset; do install -m 755 $P/$f $D/; done
install -m 644 $P/xm232.bin $D/; install -m 644 $P/kmotor.ko $D/
cp -a $P/st $D/

rm -f "$OUT"
mksquashfs $R "$OUT" -comp xz -b 128K -all-root -noappend -quiet
rm -rf $T
SZ=$(stat -c %s "$OUT")
[ $SZ -le $((0x500000)) ] || { echo "ERRO: $OUT tem $SZ bytes, maior que a partição rootfs (5 MB)"; exit 1; }
echo "ok: $OUT ($SZ bytes)"; md5sum "$OUT"
