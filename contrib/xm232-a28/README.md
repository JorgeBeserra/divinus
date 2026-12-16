# A28 PTZ (XM232, placa X6S-WEQ-H) com OpenIPC + Divinus

Arquivos que acompanham o HAL XM232 deste branch e que não fazem parte do
Divinus em si. Tudo aqui é o que roda hoje na câmera (rootfs_ptz16).

## Estrutura

- `libxmv200/xm232.patch`: mudanças na libxmv200 do
  [OpenIPC/openxiongmai](https://github.com/OpenIPC/openxiongmai/tree/main/libraries/libxmv200),
  feitas sobre o commit `400f793`. Aplicar dentro de `libraries/` com
  `patch -p1 < xm232.patch`. Inclui o chip XM232, o par de sensores SC2331
  (fixo 0x30 MIPI + PTZ 0x32 DVP) e a correção de QP de macrobloco do VENC
  (registradores 0x3c8/0x3cc), que tirava os blocos da imagem.
- `ispcor/ispcor.c`: manda brilho, contraste, saturação e matiz (0..100) ao
  `isp` do firmware original pela fila `/tmp/ispmsg` (comando 21), como o
  Sofia fazia. O S95ptz chama com os valores de `/etc/ptz_cor`
  (padrão `50 50 65 50`).
- `rootfs/`: scripts e configuração do rootfs do OpenIPC.
  - `etc/init.d/S95ptz`: sobe os módulos do vendor, o kmotor, o Divinus e o
    `isp` do vendor num chroot. `touch /etc/ptz.disable` desliga.
  - `etc/init.d/S40network`: Wi-Fi e cabo juntos. O eth0 (xmmaceth) é
    vigiado a cada 1 s; com cabo, pega DHCP e vira a rota padrão (métrica
    0), e o wlan0 fica com métrica 10. `fw_printenv netmode=wifi` desliga o
    cabo.
  - `etc/divinus.yaml`: configuração do Divinus. As senhas estão como
    `CHANGE_ME`.
  - `usr/lib/ptz/so-ptz.txt`: layout da libxmv200 (sensores e streams).
  - `usr/lib/ptz/pinos_sensor.sh`, `usr/bin/load_xiongmai`.

## O que não está aqui

Os binários do firmware original (`isp`, módulos `.ko` do vendor, uClibc,
`Isp.json`, `kmotor.ko`) e o `mmzreset` ficam só na câmera e nos backups
locais: são do fabricante e não têm fonte aqui.

## Variáveis de ambiente usadas no S95ptz

- `DIVINUS_ONVIF_ECHOTYPE=1`: GetSystemDateAndTime responde `Manual`.
- `DIVINUS_ONVIF_NOSETTIME=1`: ignora o SetSystemDateAndTime do DVR (que
  manda hora local sem fuso).
- `XMV200_*`: tunings, ISP externo, modo PTZ e registradores extras da
  libxmv200.
