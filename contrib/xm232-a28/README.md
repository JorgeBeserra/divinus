# Câmera A28 (iCSee, XM232) com OpenIPC + Divinus: só a lente PTZ

Firmware aberto para a câmera dupla **A28** (app iCSee/XMEye) com OpenIPC e o
Divinus deste branch. A câmera passa a mandar só a imagem da **lente PTZ**
(a de baixo), com:

- RTSP em `rtsp://IP:554/` (1920x1080, H.264, ~12 fps, ~1,2 Mbps);
- ONVIF na porta 8080 (perfis, PTZ, eventos), testado com DVR Multi/Intelbras
  e com o VMS Multi GIGA;
- motor PTZ por ONVIF, pela página `http://IP:8080/ptz` e por `/api/ptz`;
- IR e IR-cut automáticos (dia/noite) pelo `isp` do firmware original;
- Wi-Fi e cabo de rede.

> Tudo aqui foi feito e testado numa única câmera. Siga por sua conta: a
> gravação pelo CH341A apaga o firmware original, e só o seu backup traz ele
> de volta.

## Índice

1. [Confira se é a mesma câmera](#1-confira-se-é-a-mesma-câmera)
2. [O que você precisa](#2-o-que-você-precisa)
3. [Backup da flash original](#3-backup-da-flash-original-obrigatório)
4. [Gravar a imagem de 8 MB](#4-gravar-a-imagem-de-8-mb)
5. [Primeiro acesso e rede](#5-primeiro-acesso-e-rede)
6. [Vídeo, DVR/VMS e ONVIF](#6-vídeo-dvrvms-e-onvif)
7. [Motor da PTZ](#7-motor-da-ptz)
8. [Cor e imagem](#8-cor-e-imagem)
9. [Atualizar só o rootfs (sysupgrade)](#9-atualizar-só-o-rootfs-sysupgrade)
10. [Voltar ao firmware original](#10-voltar-ao-firmware-original)
11. [Limitações conhecidas](#11-limitações-conhecidas)
12. [Compilar do zero](#12-compilar-do-zero)
13. [Arquivos deste diretório](#13-arquivos-deste-diretório)
14. [Peças do fabricante](#14-peças-do-fabricante-blobs)

## 1. Confira se é a mesma câmera

| Item | Valor |
| --- | --- |
| Câmera | A28 dupla (lente fixa em cima + PTZ embaixo), app iCSee |
| Placa | `X6S-WEQ-H` (escrito na placa principal) |
| SoC | Xiongmai **XM232** (marcação `232W1`) |
| Flash | SPI NOR 8 MB, **FM25Q64A** (SOIC-8) |
| Sensores | 2x **SC2331**: 0x30 = lente fixa (MIPI), 0x32 = PTZ (DVP) |
| Wi-Fi | ATBM6132CU (USB) |
| Rede com cabo | sim (eth0, `xmmaceth`) |
| Firmware original testado | `V5.02.C01.000A19WS` |

Como conferir sem abrir: no app iCSee, *Configurações > Sobre* mostra a versão
do firmware. Abrindo, a marcação do SoC e da flash ficam na placa principal.
Pela serial (3 furos na placa, 115200 8N1) o boot original mostra
`mtdparts=xm_sfc:...` e o ID da placa.

Se o SoC, a flash ou os sensores forem outros, **não grave**: a imagem não vai
funcionar (o kernel, os pinos e o tuning são desta placa).

## 2. O que você precisa

- Programador **CH341A** + clip **SOIC-8** (o kit comum de ~R$ 50). Prefira o
  CH341A de 3,3 V (a versão preta antiga manda 5 V nas linhas de dados; se for
  ela, faça a modificação de 3,3 V ou use um adaptador).
- No Windows: [NeoProgrammer](https://github.com/OpenIPC/wiki/blob/master/en/help-programmer.md)
  ou AsProgrammer. No Linux/macOS: `flashrom`.
- Cabo de rede (para o primeiro acesso) ou um adaptador USB-serial 3,3 V.
- Os arquivos do Release `a28-ptz16` deste fork:
  - `openipc-xm232-a28-ptz16-8MB.bin`: a flash inteira (8 MB);
  - `rootfs.squashfs.xm232-a28-ptz16`: só o rootfs, para o sysupgrade;
  - `uImage.xm232`: o kernel corrigido (o mesmo que está na imagem de 8 MB);
  - `SHA256SUMS` e `MD5SUMS`.

Confira o hash antes de gravar:

```sh
sha256sum -c SHA256SUMS          # Linux/macOS
certutil -hashfile openipc-xm232-a28-ptz16-8MB.bin MD5   # Windows, compare com MD5SUMS
```

## 3. Backup da flash original (obrigatório)

1. Desligue a câmera da energia e abra a caixa até ver a flash (chip de 8
   pinos ao lado do SoC, marcado `FM25Q64A`/`25Q64`).
2. Encaixe o clip com o **pino 1** (bolinha no chip) no fio vermelho do clip
   e ligue o CH341A no PC. A câmera fica **sem** a fonte dela.
3. Leia a flash **duas vezes** e compare as duas leituras:

   NeoProgrammer: *Detect* (deve achar FM25Q64 / 8 MB), *Read*, salvar como
   `backup_a28_1.bin`; *Read* de novo, salvar `backup_a28_2.bin`.

   flashrom:

   ```sh
   flashrom -p ch341a_spi -r backup_a28_1.bin
   flashrom -p ch341a_spi -r backup_a28_2.bin
   cmp backup_a28_1.bin backup_a28_2.bin && echo iguais
   ```

4. As duas leituras precisam ser **idênticas** e ter 8.388.608 bytes. Se não
   forem, ajuste o clip e leia de novo. Guarde o backup em dois lugares: ele é
   o único jeito de voltar ao firmware original (e tem a calibração e o ID da
   sua câmera).

## 4. Gravar a imagem de 8 MB

Com o clip ainda encaixado e a câmera sem energia:

- NeoProgrammer: *Open* `openipc-xm232-a28-ptz16-8MB.bin`, *Erase*, *Write*,
  *Verify*.
- flashrom:

  ```sh
  flashrom -p ch341a_spi -w openipc-xm232-a28-ptz16-8MB.bin
  ```

  (o flashrom apaga, grava e verifica sozinho.)

Tire o clip, ligue a fonte da câmera. O primeiro boot leva ~40 s: o U-Boot do
OpenIPC sobe, o kernel cria o overlay (jffs2) e o S95ptz liga o vídeo.

Layout da flash (o mesmo do OpenIPC 8 MB):

| Partição | Início | Tamanho | Conteúdo |
| --- | --- | --- | --- |
| boot | 0x000000 | 256 KB | U-Boot do OpenIPC (`u-boot-xm232-nor.bin`) |
| env | 0x040000 | 64 KB | vazio (o U-Boot usa o ambiente padrão) |
| kernel | 0x050000 | 2 MB | `uImage.xm232` (3.10.103, com a correção) |
| rootfs | 0x250000 | 5 MB | squashfs (OpenIPC lite + Divinus + PTZ) |
| rootfs_data | 0x750000 | 704 KB | overlay jffs2 (suas configurações) |

## 5. Primeiro acesso e rede

A imagem vem **sem Wi-Fi configurado e sem senha**. Use o cabo de rede no
primeiro acesso:

1. Ligue o cabo da câmera no roteador. O eth0 pega IP por DHCP sozinho. Veja
   o IP na lista do roteador (nome `openipc-xm232`) ou procure com
   `nmap -p 554 192.168.X.0/24`.
2. Entre por SSH como `root`, **sem senha**:

   ```sh
   ssh root@IP_DA_CAMERA
   ```

3. Defina uma senha logo de cara:

   ```sh
   passwd
   ```

   (opcional, chave SSH: `cat sua_chave.pub >> /etc/dropbear/authorized_keys`.)

### Wi-Fi

O Wi-Fi fica no ambiente do U-Boot (não no rootfs). Ainda pelo SSH:

```sh
fw_setenv wlandev atbm606x-xm232-x6s-weq-h
fw_setenv wlanssid "NOME_DA_REDE"
fw_setenv wlanpass "SENHA_DA_REDE"
reboot
```

Confira com `fw_printenv wlandev wlanssid` e, depois do reboot,
`ip addr show wlan0`.

### Cabo e Wi-Fi juntos

O `S40network` vigia o eth0 a cada 1 s: com o cabo ligado, o eth0 pega DHCP e
vira a rota padrão (métrica 0) e o Wi-Fi fica de reserva (métrica 10). Sem
cabo, tudo vai pelo Wi-Fi. Para não usar o cabo: `fw_setenv netmode wifi`.

Sem rede nenhuma, dá para entrar pela serial (3 furos na placa, 115200 8N1,
usuário `root`, sem senha) e rodar os mesmos `fw_setenv`.

## 6. Vídeo, DVR/VMS e ONVIF

| O quê | Endereço |
| --- | --- |
| RTSP principal | `rtsp://IP:554/` (1920x1080) |
| RTSP estilo Xiongmai | `rtsp://IP:554/user=admin_password=_channel=0_stream=0&onvif=0.sdp?real_stream` (o RTSP responde o stream principal em qualquer caminho) |
| ONVIF | `http://IP:8080/onvif/device_service`, usuário `admin`, senha vazia |
| Página da PTZ | `http://IP:8080/ptz` |

Teste rápido no PC: `ffplay -rtsp_transport tcp rtsp://IP:554/` ou VLC
(*Mídia > Abrir fluxo de rede*).

### Adicionar no DVR/NVR ou VMS

- Protocolo **ONVIF**, IP da câmera, porta **8080**, usuário `admin`, senha
  em branco.
- O ONVIF entrega dois perfis (principal 1080p e secundário 640x360), PTZ e
  eventos.
- Dê **IP fixo** à câmera no roteador (reserva de DHCP): o DVR guarda o IP.
- O relógio vem do NTP; o S95ptz ignora o *SetSystemDateAndTime* do DVR
  (`DIVINUS_ONVIF_NOSETTIME=1`) porque alguns DVRs mandam a hora local sem
  fuso.

Para ligar senha no RTSP/ONVIF, edite `/etc/divinus.yaml` (`enable_auth: true`,
`auth_user`, `auth_pass` nas seções `onvif` e `rtsp`) e reinicie. Troque os
`12345`/`CHANGE_ME` por uma senha sua.

## 7. Motor da PTZ

O S95ptz carrega o `kmotor.ko` do fabricante no boot
(`IIC_SCL=10 IIC_SDA=35 IIC_EN=90 pin_antitone1=3 auto_test=0`).
`pin_antitone1` inverte o sentido dos motores: com `2` só um eixo é invertido e
o giro para os lados fica trocado (esquerda vai para a direita); `3` acerta o pan
sem mudar o tilt. O Divinus
controla o motor por:

- ONVIF (setas do DVR/VMS);
- a página `http://IP:8080/ptz`;
- a API:

  ```sh
  curl "http://IP:8080/api/ptz?move=left&speed=0.5"   # left|right|up|down|leftup|...|stop
  curl "http://IP:8080/api/ptz?move=stop"
  curl "http://IP:8080/api/ptz?goto=1000,300"         # posição absoluta (meios passos)
  curl "http://IP:8080/api/ptz?home"                  # vai para o meio do curso
  curl "http://IP:8080/api/ptz"                       # só lê x, y, max_x, max_y
  ```

Com `auto_test=0` a câmera **não** faz a volta de calibração no boot: a
posição em que ela liga conta como zero. Se as posições ficarem tortas depois
de mexer na câmera desligada, mova até os fins de curso pela página `/ptz` e
use `home`.

## 8. Cor e imagem

O vídeo passa pelo `isp` do firmware original (rodando num chroot), que faz a
exposição, o balanço de branco e o dia/noite (IR + IR-cut) sozinho.

Brilho, contraste, saturação e matiz (0 a 100) ficam em `/etc/ptz_cor`:

```sh
echo "50 50 65 50" > /etc/ptz_cor       # brilho contraste saturação matiz
/usr/lib/ptz/ispcor $(cat /etc/ptz_cor)  # aplica na hora
```

O valor vale a partir do boot seguinte também. Sem o arquivo, o padrão é
`50 50 65 50`.

Outros ajustes do S95ptz (em `/etc/init.d/S95ptz`):

- `touch /etc/ptz.disable` e reboot: desliga o vídeo (fica só o OpenIPC).
- Logs: `/tmp/ptz.log`, `/tmp/divinus.log`, `/tmp/isp_out.txt`.
- Bitrate e resolução: seção `mp4` do `/etc/divinus.yaml` (o QP do encoder
  fica entre 25 e 31, ~1,2 Mbps em 1080p).

Um arquivo editado em `/etc` vai para o overlay e sobrevive ao sysupgrade de
rootfs. Para voltar ao do rootfs, apague a cópia do overlay
(`rm /overlay/etc/init.d/S95ptz`, por exemplo) e reinicie.

## 9. Atualizar só o rootfs (sysupgrade)

Para trocar só o rootfs (Divinus, scripts, PTZ) sem o CH341A, com a câmera já
rodando esta imagem. As configurações do overlay (senha, `/etc/ptz_cor`,
chaves SSH) e o Wi-Fi (no env) ficam.

No PC (PowerShell, cmd ou terminal), na pasta onde está o arquivo:

```sh
# 1. hash no PC
certutil -hashfile rootfs.squashfs.xm232-a28-ptz16 MD5     # Windows
md5sum rootfs.squashfs.xm232-a28-ptz16                      # Linux/macOS

# 2. copia para a RAM da câmera (o -O é obrigatório: o dropbear não tem sftp)
scp -O rootfs.squashfs.xm232-a28-ptz16 root@IP_DA_CAMERA:/tmp/

# 3. confere o hash na câmera (tem que bater com o passo 1)
ssh root@IP_DA_CAMERA "md5sum /tmp/rootfs.squashfs.xm232-a28-ptz16"

# 4. para o vídeo, para liberar memória
ssh root@IP_DA_CAMERA "killall divinus isp; sleep 2"

# 5. grava o rootfs; a câmera reinicia sozinha no fim
ssh root@IP_DA_CAMERA "sysupgrade --rootfs=/tmp/rootfs.squashfs.xm232-a28-ptz16 --force_ver"
```

- O passo 5 derruba o SSH no meio (*Connection reset by peer*): é normal. A
  gravação segue pela RAM e a câmera volta em 1 a 2 minutos. Confira com
  `ssh root@IP_DA_CAMERA uptime`.
- **Não** use `-n`: ele apaga o overlay (senha, chaves, `/etc/ptz_cor`).
- `--force_ver` é preciso porque a versão do OpenIPC dentro do arquivo é a
  mesma da câmera.
- Não desligue a câmera durante a gravação. Se ela não voltar, grave a imagem
  de 8 MB pelo CH341A (seção 4).

Para gravar o kernel do mesmo jeito (só se ele mudar num Release futuro):
`sysupgrade --kernel=/tmp/uImage.xm232 --force_ver`. Esse caminho não foi
testado nesta câmera; o kernel do Release já está na imagem de 8 MB.

## 10. Voltar ao firmware original

Grave o seu backup pelo CH341A, igual à seção 4:

```sh
flashrom -p ch341a_spi -w backup_a28_1.bin
```

(NeoProgrammer: *Open* `backup_a28_1.bin`, *Erase*, *Write*, *Verify*.) A
câmera volta exatamente como estava, com o app iCSee.

## 11. Limitações conhecidas

- **Cartão SD**: com um cartão no slot, o U-Boot do OpenIPC trava no boot.
  Deixe o slot vazio e grave pelo DVR/NVR ou VMS (RTSP/ONVIF).
- A lente fixa (de cima) não é transmitida, mas o sensor dela continua ligado
  (o `isp` do fabricante sobe os dois).
- ~12 fps (o mesmo do firmware original nesta placa).
- Cores um pouco mais apagadas que no firmware original; ajuste em
  `/etc/ptz_cor`.
- Sem áudio.
- Sem WebUI do OpenIPC (o Majestic não roda no XM232); a configuração é por
  SSH e `/etc/divinus.yaml`.

## 12. Compilar do zero

Só precisa disto quem quiser mudar o código. A imagem do Release foi montada
exatamente com os passos abaixo.

### Kernel

O kernel do OpenIPC para o XM232 registra o watchdog SP805 e o DMA PL330, que
dão *external abort* na placa real (a câmera fica muda depois do U-Boot e
reinicia). O patch `kernel/0001-xm232-sem-sp805-pl330.patch` torna os dois
opcionais, e `firmware/0001-xm232-generic-config.patch` desliga os dois no
config do xm232.

```sh
git clone -b xiongmai-xm530 https://github.com/OpenIPC/linux
cd linux
patch -p1 < .../contrib/xm232-a28/kernel/0001-xm232-sem-sp805-pl330.patch
# config: br-ext-chip-xiongmai/board/xm530/xm232.generic.config do
# OpenIPC/firmware, com firmware/0001-xm232-generic-config.patch aplicado
cp .../xm232.generic.config .config
make ARCH=arm CROSS_COMPILE=arm-openipc-linux-musleabi- olddefconfig
make ARCH=arm CROSS_COMPILE=arm-openipc-linux-musleabi- LOCALVERSION= uImage
```

- Toolchain: [`toolchain.xiongmai-xm530.tgz`](https://github.com/OpenIPC/firmware/releases/download/toolchain/toolchain.xiongmai-xm530.tgz)
  (o `./build.sh xm232` do Divinus baixa a mesma).
- `LOCALVERSION=` vazio é obrigatório: sem ele o kernel sai como
  `3.10.103++` e os módulos (`vermagic 3.10.103+`) não carregam.

### Divinus (este branch)

```sh
git clone -b xm232-ptz https://github.com/JorgeBeserra/divinus
cd divinus
git clone https://github.com/OpenIPC/openxiongmai toolchain/openxiongmai
(cd toolchain/openxiongmai && git checkout 400f793 && \
 cd libraries && patch -p1 < ../../../contrib/xm232-a28/libxmv200/xm232.patch)
./build.sh xm232            # sai em ./divinus
```

O `xm232.bin` (tunings dos sensores) sai de `tools/xmv200-tunings` do
openxiongmai (`make`, arquivo `out/xm232.bin`), com o patch aplicado.

### ispcor e mmzreset

```sh
CC=toolchain/toolchain.xiongmai-xm530/bin/arm-openipc-linux-musleabi-gcc
$CC -Os -static -o ispcor   contrib/xm232-a28/ispcor/ispcor.c
$CC -Os -static -o mmzreset contrib/xm232-a28/tools/mmzreset.c
```

### Rootfs

Base: o `rootfs.squashfs.xm232` do OpenIPC
([`openipc.xm232-nor-lite.tgz`](https://github.com/OpenIPC/firmware/releases/tag/latest)).
A do Release é a nightly `a124104` de 2026-12-13; uma base mais nova deve
funcionar, mas não foi testada.

```sh
mkdir pecas
cp divinus ispcor mmzreset xm232.bin pecas/
# kmotor.ko e st/ (o chroot do isp do fabricante): copie do rootfs do Release
unsquashfs -d rel rootfs.squashfs.xm232-a28-ptz16
cp -a rel/usr/lib/ptz/kmotor.ko rel/usr/lib/ptz/st pecas/
sudo sh contrib/xm232-a28/tools/montar_rootfs.sh rootfs.squashfs.xm232 pecas rootfs_novo.squashfs
```

O script aplica `firmware/rootfs-usb-vendor.patch` (Wi-Fi pelo `dwc2.ko` e
`xm_usb0.ko` do fabricante: com o `open_dwc2` o USB não enumera nesta placa),
troca `S70vendor` por `S39vendor` (o `set_pll` do `load_xiongmai` derrubava o
USB já ligado) e copia os scripts, a configuração e o `/usr/lib/ptz`. O
resultado precisa caber em 5 MB.

### Imagem de 8 MB

```sh
sh contrib/xm232-a28/tools/montar_imagem.sh u-boot-xm232-nor.bin uImage.xm232 rootfs_novo.squashfs minha-imagem-8MB.bin
```

O U-Boot é o do OpenIPC:
[`u-boot-xm232-nor.bin`](https://github.com/OpenIPC/firmware/releases/download/latest/u-boot-xm232-nor.bin)
(o do Release é o de 2026-12-13).

## 13. Arquivos deste diretório

- `README.md`: este guia.
- `kernel/0001-xm232-sem-sp805-pl330.patch`: correção do kernel (OpenIPC/linux,
  branch `xiongmai-xm530`).
- `firmware/0001-xm232-generic-config.patch`: config do kernel xm232
  (OpenIPC/firmware).
- `firmware/rootfs-usb-vendor.patch`: `etc/wireless/usb` e
  `usr/bin/load_xiongmai` do rootfs (aplicar com `patch -p2` na raiz do
  rootfs extraído).
- `libxmv200/xm232.patch`: libxmv200 do
  [OpenIPC/openxiongmai](https://github.com/OpenIPC/openxiongmai/tree/main/libraries/libxmv200)
  (commit `400f793`): chip XM232, o par SC2331 (fixa 0x30 MIPI + PTZ 0x32
  DVP), ISP externo e a correção do QP/controle de bitrate do VENC.
- `ispcor/ispcor.c`: manda brilho, contraste, saturação e matiz ao `isp` do
  fabricante pela fila `/tmp/ispmsg` (comando 21), como o Sofia fazia.
- `tools/mmzreset.c`: reset do pool do `mmz.ko` do fabricante, que ele exige
  antes da primeira alocação.
- `tools/montar_rootfs.sh`, `tools/montar_imagem.sh`: montam o rootfs e a
  imagem de 8 MB.
- `rootfs/`: o que vai no rootfs.
  - `etc/init.d/S95ptz`: módulos do fabricante, kmotor, Divinus e o `isp` do
    fabricante num chroot. `touch /etc/ptz.disable` desliga.
  - `etc/init.d/S40network`: Wi-Fi e cabo juntos.
  - `etc/init.d/S39vendor`: o antigo `S70vendor`, antes da rede.
  - `etc/divinus.yaml`: configuração do Divinus.
  - `usr/lib/ptz/so-ptz.txt`: layout da libxmv200 (sensores e streams).
  - `usr/lib/ptz/pinos_sensor.sh`: pinmux dos sensores, como o `isp` original.
  - `usr/bin/load_xiongmai`: módulos do OpenIPC com o USB do fabricante.

Variáveis de ambiente usadas no S95ptz:

- `DIVINUS_ONVIF_ECHOTYPE=1`: GetSystemDateAndTime responde `Manual`.
- `DIVINUS_ONVIF_NOSETTIME=1`: ignora o SetSystemDateAndTime do DVR.
- `XMV200_*`: tunings, ISP externo, modo PTZ e registradores extras da
  libxmv200.

## 14. Peças do fabricante (blobs)

O rootfs do Release traz arquivos binários do firmware original da A28
(`V5.02.C01.000A19WS`, Xiongmai/iCSee), sem código-fonte disponível. Eles são
necessários porque o ISP e o caminho DVP do XM232 ainda não têm equivalente
aberto:

| Arquivo no rootfs | Origem no firmware original |
| --- | --- |
| `usr/lib/ptz/st/usr/bin/isp` | partição `usr` (`/usr/bin/isp`) |
| `usr/lib/ptz/st/usr/lib/libjson.so.0` | partição `usr` |
| `usr/lib/ptz/st/lib/*` (uClibc 1.0.26, libgcc) | partição `romfs` (`/lib`) |
| `usr/lib/ptz/st/bin/busybox` | partição `romfs` (`/bin/busybox`) |
| `usr/lib/ptz/st/var/modules/*.ko` (mmz, vb, sys, log, ddr, isp, vi_mu, rgn, venc, hevc, i2c) | módulos de vídeo do firmware original |
| `usr/lib/ptz/st/mnt/custom/CustomConfig/Isp.json` | partição `custom` |
| `usr/lib/ptz/kmotor.ko` | driver do motor do firmware original |
| `lib/modules/.../xiongmai/dwc2.ko`, `xm_usb0.ko`, `adc.ko` | módulos do fabricante que já vêm no OpenIPC xm232 |

Eles pertencem ao fabricante e estão aqui só para quem tem esta mesma câmera.
Quem preferir pode tirar os seus do próprio backup (seção 3): a flash
original tem `romfs` em 0x40000, `usr` em 0x2E0000 e `custom` em 0x6F0000.
