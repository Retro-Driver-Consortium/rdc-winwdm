"""k2kemu.py: usb-wdm-free's axemu.py (AX88179 model) with the simulated host of tcphost.py (echo, discard, source and HTTP),
as ax7emu.py has it, so that the 179's reading can carry a file copy too. Rig code; the emulators are unchanged."""
import sys
from pathlib import Path

root = Path(__file__).resolve().parents[1] / "emu"
sys.path.insert(0, str(root / "ax88179"))
sys.path.insert(0, str(root / "ax88772"))
import axemu  # noqa: E402
import tcphost  # noqa: E402

axemu.Network = tcphost.Host


def main():
    return axemu.main()
