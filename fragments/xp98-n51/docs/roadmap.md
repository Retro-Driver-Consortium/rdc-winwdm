<!-- question 473 -->
473. **Startup on Windows 98 Second Edition and Me** (design record 0044, section 3.3.1). (a) A separate static VxD at `54002001h`, reusing the table loader, with native imports detected before adding names; (b) per-miniport loader adoption. **Recommended: (a)**: the QEMU readings with PCnet show the temporary table registered before the adapter initializes, with native imports available. Windows retains its own miniport load and registration path. **Decided** under the maintainers' standing instruction: (a); delegated.

<!-- note to task 6.10 -->
  The late static VxD, both libraries and the optional desktop component are built and host-tested for Windows 98 Second Edition and Me (design record 0044, section 3.3.1 and question 473, and `docs/testing/ndis-host.md`, section 13). The native path requires `NdisMRegisterDevice`, which is absent from First Edition's catalog. First Edition support still needs a design update under question 472.

<!-- note to task 6.10-R -->
  QEMU probes on Second Edition and Me registered the production `ndis.sys` table and bound a PE import of `NdisGetVersion`. The 5.1 fixture called that import, registered through its 5.0 fallback, and exchanged DHCP traffic on both systems (`docs/testing/ndis-host.md`, sections 12 and 14). First Edition's binary admits major 5, minor 0 characteristics of at least `60h` bytes past its version and length checks. Its live registration status remains open (section 15). The Windows 95 OSR2, NT 4.0 and Windows 2000 RTM readings are still owed.
