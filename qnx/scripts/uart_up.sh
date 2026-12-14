#!/bin/sh
# Enable UART0 (GPIO14 TX / GPIO15 RX) on Raspberry Pi 5 + QNX 8.0
# Run as root after every boot:  sudo sh uart_up.sh
# Pins: header pin 8 = TX (GPIO14), pin 10 = RX (GPIO15), pin 6 = GND

echo "Serial devices before:"
ls /dev/ser* 2>/dev/null

if [ -e /dev/ser1 ]; then
    echo "/dev/ser1 already exists - driver is probably running already. Nothing to do."
    exit 0
fi

msix-rp1 -m set 25l                 # enable RP1 interrupt for UART0 (lowercase L is required)
gpio-rp1 set 14,15 a4               # GPIO14/15 -> UART0 function
devc-serpl011-rpi5 -b115200 -c50000000 -e -F -u1 0x1f00030000,185 </dev/null >/dev/null 2>&1
sleep 1

if [ -e /dev/ser1 ]; then
    chmod 666 /dev/ser1             # let qnxuser open the port without root
    stty baud=115200 par=none bits=8 stopb=1 < /dev/ser1
    echo "OK: /dev/ser1 is ready (115200 8N1)"
else
    echo "ERROR: /dev/ser1 did not appear. Copy the messages above and check them."
fi
