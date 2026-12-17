# Xiongmai V200 series (XM232, XM530V200, XM533, XM535)

These chips run on OpenIPC's open userspace,
[libxmv200](https://github.com/OpenIPC/openxiongmai/tree/main/libraries/libxmv200)
(MIT). The library is static, so the HAL is a build of its own:

```sh
./build.sh xm232
```

This fetches the `toolchain.xiongmai-xm530` toolchain and clones
openxiongmai beside it. To build against another checkout, set
`XMV200_DIR=/path/to/openxiongmai`. The binary links `libxmv200.a`
statically and needs only musl at run time.

## What the camera needs

- OpenIPC firmware with the V200 modules loaded by `load_xiongmai`.
- The sensor tunings for the chip family at `/usr/share/xmv200/<family>.bin`,
  such as `xm232.bin`. The firmware's `xiongmai-opensdk-xm530v200` package
  installs them. `XMV200_TUNINGS=/dir` points somewhere else.
- No other user of the pipeline running: majestic, `xmv200-test`, or the
  vendor `Sofia`/`isp`.

## Which board

`system.sensor_config` selects the layout:

- the path to a libxmv200 layout file: its sensors and streams are used as
  written;
- a board name that libxmv200 knows, such as `x6s-weq-h`: the board's
  sensors, with stream 0 at `mp4` size and stream 1 at `mjpeg` size;
- empty, or a path that does not exist: `auto`, the sensors found on I2C.

H.264 and H.265 encode stream 0. MJPEG and the `/image.jpg` snapshots come
from the last stream.

### One lens of a two-sensor board

Some X6S-WEQ-H boards (the A28 dual-lens camera) carry two SC2331 instead
of the SC2336 that libxmv200's `x6s-weq-h` board names: the fixed lens at
0x30 over MIPI and the pan/tilt lens at 0x32 over DVP. Upstream libxmv200
has no SC2331 tuning for the XM232 nor its DVP pairing yet. With those
added, a layout file runs the DVP lens alone:

```
# /etc/xm-ptz.layout
chip xm232
fps 12
sensor SC2331 bus=0 addr=0x30 width=1920 height=1080
sensor SC2331 bus=0 addr=0x32 x0=2 y0=0 width=1920 height=1080 vi_idx=1 dvp=1
stream 1920x1080 sensors=1
stream 640x360 sensors=1
```

The firmware side of that camera (kernel fix, vendor ISP, boot scripts) is
kept outside this repository.
