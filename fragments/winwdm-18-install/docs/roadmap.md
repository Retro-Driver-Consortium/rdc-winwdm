<!-- question 1090 -->
1090. **Windows 95, 98 and Me** (tasks 7.11 and 7.24; design record 0197, section 8). (a) In 1.8 Info prepares the driver, shows the steps and opens Device Manager; an installation by Info itself is looked at for a later version. (b) Info installs by itself there already in 1.8, through a new 16-bit helper; 1.8 comes later. **Recommended: (a).** NT 3.1 to 4.0, where people have to type today, is not held up. **Decided: (a)** (maintainers: "Prepare and guide (Recommended)").

<!-- question 1091 -->
1091. **The restart on NT 3.1 to 4.0** (tasks 7.11 and 7.24; design record 0197, section 8). (a) One restart after an install or uninstall. (b) The running driver host also loads a new driver at once; uninstall still needs the restart. The host can do this today only for the start from a USB disk, so it would be opened to programs and tried again with every kind of driver. **Recommended: (a)** for 1.8. **Decided: (a)** (maintainers: "One restart (Recommended)").

<!-- question 1092 -->
1092. **Drivers that Info did not install** (tasks 7.11 and 7.24; design record 0197, section 8). They were installed by hand with 1.7, or by another program such as the RDC USB drivers. Info cannot tell the two apart. (a) Uninstall is offered with the warning of its section 7.3 and No as the default, and the files stay. (b) Uninstall is refused for them. **Recommended: (a),** since a sound driver installed with 1.7 could otherwise be removed only by typing. **Decided: (a)** (maintainers: "Yes, with a warning (Recommended)").
