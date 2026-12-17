/*
 * mmzreset: o mmz.ko do firmware original (A28, V5.02) só aloca depois de
 * um reset do pool, que o Sofia fazia com _IO('M', 0) em /dev/mmz. O S95ptz
 * chama isto uma vez, depois do insmod mmz.ko e antes do isp/Divinus.
 *
 * Compilar (toolchain OpenIPC xiongmai-xm530):
 *   arm-openipc-linux-musleabi-gcc -Os -static -o mmzreset mmzreset.c
 */
#include <fcntl.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <unistd.h>

int main(void)
{
	int fd = open("/dev/mmz", O_RDWR);
	if (fd < 0) {
		perror("/dev/mmz");
		return 1;
	}
	int r = ioctl(fd, _IO('M', 0));
	printf("mmz reset: %d\n", r);
	close(fd);
	return r < 0;
}
