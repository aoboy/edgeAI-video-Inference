# person-guard custom devicetree bindings.
# Zephyr scans <application>/dts/bindings automatically, so these are picked
# up without any BOARD_ROOT/DTS_ROOT configuration.

# pg-pir: the HC-SR501 OUT line. The sensor drives it actively HIGH for the
# duration of the detection window (it is not open-drain), hence a plain
# input with optional pull-down while it powers up.
#
# pg-buzzer: an active buzzer behind an NPN transistor (see docs/wiring.md);
# GPIO HIGH = beep.
