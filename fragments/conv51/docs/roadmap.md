<!-- end of list in section ## Phase 6 - NDIS 5 miniports beside each system's NDIS -->
- [ ] 6.37 NT-form NDIS 5 miniports on Windows 98 SE and Me through the INF Converter and Have Disk (maintainers: "Still do option 2"; design record 0148): HOSTCTL's C port of `wkn51probe.py`'s NDIS 5 companion, the NDIS 5 scheme of route B's adoption transaction (`WKN51R.SYS` template, `WK51NNNN.SYS`, `WkNdis51` values), converter rule W25 and Setup's removal check.
<!-- end of list in section ## Phase 6 - NDIS 5 miniports beside each system's NDIS -->
- [ ] 6.37-R Read task 6.37 on an emulator: Windows 98 SE on the rtl8168 model with Realtek's unmodified Rtenic 5.836 (RTL8111F) and 5.780 (RTL8111E): kit Setup with the NDIS layer, the converter in the guest, the hardware wizard, the adapter bound through `WK51NNNN.SYS`, a DHCP lease and a ping; then Me.
<!-- question 1042 -->
1042. **Where the NDIS 5 companion is generated** (task 6.37; design record 0148, section 3.1). (a) At adoption, by the transaction on the 98 machine; (b) by the converter, in the converted package. **Recommended: (a)**. **Decided** by the recommended option under the maintainers' standing instruction; delegated.
<!-- question 1043 -->
1043. **Which NDIS 5 images the converter routes** (task 6.37; design record 0148, section 3.4). (a) Only record 0129's NT-form signature, an ambiguous form converted as before with a warning; (b) every NDIS 5 image on 98 SE and Me. **Recommended: (a)**. **Decided** by the recommended option under the maintainers' standing instruction; delegated.
<!-- question 1044 -->
1044. **The value names of the managed NDIS 5 adoption** (task 6.37; design record 0148, section 3.3). (a) The manual path's `WkNdis51` names with `WkNdis51Cleanup`, `WkNdis51Intent` and `Ndis51Pending`; (b) route B's `WkNdis6` names. **Recommended: (a)**. **Decided** by the recommended option under the maintainers' standing instruction; delegated.
<!-- question 1045 -->
1045. **The W25 report lines, refusals and the user steps** (task 6.37; design record 0148, section 5). Drafts until the maintainers approve them. Open.
