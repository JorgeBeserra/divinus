#!/bin/sh
# Pinos dos sensores da A28 (XM232), como o daemon "isp" do firmware original configura
# (extraído de /usr/bin/isp do backup, função de init do sensor).
# Não mexe no 0x10020160 (GPIO88 = energia do cartão SD).
w() { devmem $1 32 $2; }
w 0x2000011C 0x1
w 0x10020030 0x0          # GPIO12
w 0x10020028 0xC00        # GPIO10 saída em nível alto
for a in 0x10020080 0x10020088 0x10020094 0x10020084 0x10020090; do w $a 0x82; done
w 0x10020170 0x4000
# modo de dois sensores MIPI (o segundo sensor)
for a in 0x10020140 0x10020144 0x10020148 0x1002014C 0x10020150 0x10020154 0x10020158 0x1002015C; do w $a 0x4000; done
w 0x10020098 0x82
w 0x1002009C 0x82
w 0x1002016C 0x4000
