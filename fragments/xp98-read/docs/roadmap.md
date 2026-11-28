<!-- question 509 -->
509. **Common imports at boot** (task 1.5; design record 0041, section 3.1 and record 0042, section 4.11). (a) Exclude four WMI forwarders from the supplement's boot import set and register at `Device_Init` before CONFIGMG; (b) defer registration until the full set binds. **Recommended: (a)** because boot devnodes can need the exports before CONFIGMG initializes. **Decided** under the maintainers' standing instruction: (a); delegated.

<!-- question 510 -->
510. **One import address table per module** (task 1.5; design record 0041, section 3.2 and record 0042, section 4.11). (a) Link the supplement with the generated import libraries alone and alias the C declarations to the same slots; (b) keep the second provider of import-library symbols. **Recommended: (a)** because the loader must bind every slot the initializer and the supplement can call. **Decided** under the maintainers' standing instruction: (a); delegated.
