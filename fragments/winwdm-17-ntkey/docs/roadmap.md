<!-- note to task 4.10 -->
  For 1.7 (maintainers): `DevicePropertyDriverKeyName` of a PCI function on NT 3.1 to 4.0 answers the key its values are kept under, `Pci.<bus>.<device>.<function>`, no longer the PDO's object number, so that rdc-usb-windows' USB Tree (0.2.0.0 or later) can tie a controller that the host's walk found to its device again (design record 0189).
