<!-- question 509 -->
509. **Common imports at boot** (task 1.5; design record 0041, section 3.1 and record 0042, section 4.11). (a) Exclude four WMI forwarders from the supplement's boot import set and register at `Device_Init` before CONFIGMG; (b) defer registration until the full set binds. **Recommended: (a)** because boot devnodes can need the exports before CONFIGMG initializes. **Decided** under the maintainers' standing instruction: (a); delegated.

<!-- question 510 -->
510. **One import address table per module** (task 1.5; design record 0041, section 3.2 and record 0042, section 4.11). (a) Link the supplement with the generated import libraries alone and alias the C declarations to the same slots; (b) keep the second provider of import-library symbols. **Recommended: (a)** because the loader must bind every slot the initializer and the supplement can call. **Decided** under the maintainers' standing instruction: (a); delegated.

<!-- question 511 -->
511. **XP USBSTOR data import** (task 1.5; design record 0041, section 4.8). (a) Supply the 98-family private application address ceiling as a data cell when the native name is absent; (b) use the XP value on every host; (c) omit the import. **Recommended: (a)** because the ceiling describes the running system and a caller imports the address of the cell. **Decided** under the maintainers' standing instruction: (a); delegated.
