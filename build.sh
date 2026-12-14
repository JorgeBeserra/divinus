#!/bin/sh
DL="https://github.com/OpenIPC/firmware/releases/download/toolchain"
EXT="tgz"
PRE="linux"

fetch() {
	if [ ! -e toolchain/$1 ]; then
		wget -c -q $DL/$1.$EXT -P $PWD 2>/dev/null || curl -L -s -o $PWD/$1.$EXT $DL/$1.$EXT
		mkdir -p toolchain/$1
		if [ "$EXT" = "zip" ]; then
			unzip $1.$EXT || exit 1
			chmod -R +x toolchain/$1/bin
		else
			tar -xf $1.$EXT -C toolchain/$1 --strip-components=1 || exit 1
		fi
		rm -f $1.$EXT
	fi
}

toolchain() {
	fetch $1
	make -j $(nproc) -C src CC=$PWD/toolchain/$1/bin/$2-$PRE-gcc OPT="$OPT $3" LIBS="$LIBS"
}

# libxmv200 (OpenIPC/openxiongmai, MIT), linked statically into the
# Xiongmai V200 build: XMV200_DIR is a checkout of openxiongmai, cloned
# beside the toolchains when not given
xmv200() {
	XMV200_DIR=${XMV200_DIR:-$PWD/toolchain/openxiongmai}
	if [ ! -e $XMV200_DIR ]; then
		git clone --depth 1 https://github.com/OpenIPC/openxiongmai $XMV200_DIR || exit 1
	fi
	LIB=$XMV200_DIR/libraries/libxmv200
	make -j $(nproc) -C $LIB CROSS_COMPILE=$PWD/toolchain/$1/bin/arm-openipc-linux-musleabi- || exit 1
	OPT="$OPT -DHAL_XM -I$LIB"
	LIBS="$LIB/libxmv200.a -lpthread -lm"
}

if [ "$2" = "debug" ]; then
	OPT="-DDEBUG -gdwarf-3"
else
	OPT="-Os -s"
fi

previous=$(cat .previous 2>/dev/null)
if [ "$1" != "$previous" ]; then
	echo "$1" > .previous
	make -C src clean
fi

if [ "$1" = "arm-glibc" ] || [ "$1" = "hisi-v4a" ]; then
	toolchain toolchain.hisilicon-hi3516cv500 arm -lm
elif [ "$1" = "arm-musl3" ] || [ "$1" = "hisi-v2a" ] || [ "$1" = "hisi-v3a" ]; then
    toolchain toolchain.hisilicon-hi3516av100 arm
elif [ "$1" = "arm-musl4" ] || [ "$1" = "hisi-v4" ]; then
    toolchain toolchain.hisilicon-hi3516ev200 arm
elif [ "$1" = "xm232" ] || [ "$1" = "xiongmai-v200" ]; then
	fetch toolchain.xiongmai-xm530
	xmv200 toolchain.xiongmai-xm530
	toolchain toolchain.xiongmai-xm530 arm
elif [ "$1" = "ak39xx" ]; then
	toolchain toolchain.anyka-ak3918ev300 arm
elif [ "$1" = "arm9-musl3" ] || [ "$1" = "hisi-v1" ]; then
	toolchain toolchain.hisilicon-hi3516cv100 arm
elif [ "$1" = "arm9-musl4" ] || [ "$1" = "hisi-v2" ] || [ "$1" = "hisi-v3" ]; then
	toolchain toolchain.hisilicon-hi3516cv200 arm
elif [ "$1" = "arm9-uclibc" ] || [ "$1" = "gm813x" ]; then
	toolchain toolchain.grainmedia-gm8136 arm
elif [ "$1" = "armhf-glibc" ] || [ "$1" = "star6e" ]; then
	toolchain toolchain.sigmastar-infinity6e arm -lm
elif [ "$1" = "armhf-musl" ] || [ "$1" = "star6" ]; then
	toolchain toolchain.sigmastar-infinity6 arm
elif [ "$1" = "armhf-uclibc" ] || [ "$1" = "rv11xx" ]; then
	if [ ! -e toolchain/toolchain.rockchip-rv11xx ]; then
		git clone https://github.com/deerpi/arm-rockchip830-linux-uclibcgnueabihf toolchain/toolchain.rockchip-rv11xx
	fi
	PRE="rockchip830-linux-uclibcgnueabihf"
	toolchain toolchain.rockchip-rv11xx arm
elif [ "$1" = "fhan-v1" ]; then
	PRE="openipc-linux-musleabi"
	toolchain toolchain.fullhan-fh8852v100 arm
elif [ "$1" = "armv6-musl" ] || [ "$1" = "fhan-v2" ]; then
	PRE="openipc-linux-musleabi"
	toolchain toolchain.fullhan-fh8852v200 arm
elif [ "$1" = "mips-musl" ] || [ "$1" = "inge-t31" ]; then
	toolchain toolchain.ingenic-t31 mipsel
elif [ "$1" = "riscv64-musl" ] || [ "$1" = "cvitek" ]; then
	DL="https://toolchains.bootlin.com/downloads/releases/toolchains/riscv64-lp64d/tarballs"
	EXT="tar.xz"
	toolchain riscv64-lp64d--musl--stable-2024.05-1 riscv64
else
	echo "Usage: $0 [arm-glibc|arm-musl3|arm-musl4|arm9-glibc|arm9-musl3|arm9-musl4|arm9-uclibc|"
        echo "           armhf-glibc|armhf-musl|armhf-uclibc|armv6-musl|mips-musl|riscv64-musl|ak39xx|cvitek|gm813x|xm232|"
        echo "           hisi-v1|hisi-v2|hisi-v2a|hisi-v3|hisi-v3a|hisi-v4|hisi-v4a|fhan-v1|fhan-v2|inge-t31|rv11xx|"
        echo "           star6|star6e] (debug)"
	rm -f .previous
fi
