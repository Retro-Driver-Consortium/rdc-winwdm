/* Every text of Info's Drivers page and of the converter's Install step, in
 * one place (design record 0197, section 7). The maintainers
 * approved them. "|" is where a name goes.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_DRV_TEXT_H
#define WK_DRV_TEXT_H

/* The page */
/* Alt letters: D is the menu's, U, A, R and C the window's, V, M, G, E, S and P the audio page's. */
#define WKT_TAB "Dr&ivers"
#define WKT_TAB_HIDDEN "Drivers"       /* behind the page before an install, whose Install has the letter I */
#define WKT_LIST "Drivers that use RDC WinWDM:"
#define WKT_EMPTY "No driver uses RDC WinWDM."
#define WKT_LIST_FAILED "There is not enough memory for the driver list."
#define WKT_INSTALL_BUTTON "I&nstall..."
#define WKT_UNINSTALL_BUTTON "Unins&tall..."
#define WKT_NO_RIGHTS "Administrator rights are required to install or uninstall a driver."
/* The state of a driver in the list */
#define WKT_RUNNING "Running"
#define WKT_RESTART "Restart Windows"
#define WKT_NO_DEVICE "No device found"
#define WKT_FAILED "Failed"
#define WKT_UNFINISHED "Not finished"
#define WKT_OFF "Turned off"
#define WKT_NO_FILE "File missing"

/* Installing */
#define WKT_PICK_TITLE "Choose the driver's INF file"
#define WKT_PICK_KIND "Setup information (*.inf)"
#define WKT_CHECKING "Checking the driver..."
#define WKT_PAGE "Install a driver"
#define WKT_NO_PAGE "The driver cannot be installed because Info could not open its Drivers page."
#define WKT_CHOOSE "This package has more than one driver. Choose one:"
#define WKT_DRIVER "Driver:  "
#define WKT_FILES "Files:  "
#define WKT_DEVICE "Device:  "
#define WKT_DEVICE_YES "found on this computer"
#define WKT_DEVICE_NO "not found on this computer"
#define WKT_DEVICE_UNKNOWN "not known until Windows restarts"
#define WKT_WARN_MISSING "This driver needs functions that are missing here, so it may not work. Missing: |."
#define WKT_WARN_KMDF "This driver needs the KMDF framework, which is not installed. Run RDC WinWDM Setup again and tick KMDF framework first."
#define WKT_WARN_NET "Network drivers are not supported and are not expected to work."
#define WKT_GOOD "The driver will start with Windows. If Windows does not start afterwards, press the space bar when " \
    "Windows NT offers it during the start, and choose Last Known Good."
#define WKT_INSTALL "&Install"
#define WKT_CANCEL "Cancel"
#define WKT_INSTALLING "Installing the driver..."
#define WKT_DONE_RESTART "The driver is installed. Restart Windows to start it."
#define WKT_DONE_RUNNING "The driver is installed and running."
#define WKT_DONE_SOUND "The driver is installed and running. Close programs that play sound and open them again."
#define WKT_DONE_NO_DEVICE "The driver is installed, but it found no device."
#define WKT_DONE_NOT_STARTED "The driver is installed, but it could not start (error |)."
#define WKT_OTHER_SOUND "Another sound driver (|) is already set up. Use the new driver instead? Uninstall puts the other one back."
#define WKT_OTHER_KEPT "Windows programs go on using the other sound driver."
#define WKT_SOUND_FAILED "The driver is installed, but it could not be connected to Windows programs. Uninstall it and install it again to retry."
#define WKT_NOT_INSTALLED "The driver was not installed. |"
#define WKT_NOT_FINISHED "The installation did not finish. | The driver is turned off. Install it again or uninstall it."
#define WKT_NOT_SAVED "Windows could not save the change. It is not known whether the driver will start with Windows. " \
    "Choose Uninstall before you restart."
#define WKT_NO_ANSWER "The result is not known. Choose Refresh to see the driver's state."

/* The converter's Install */
#define WKT_CONVERTER_BUTTON "Install..."
#define WKT_CONVERTER_NO_KIT "Install RDC WinWDM on this computer first."
#define WKT_CONVERTER_HELP "/install    install the converted driver on this computer (needs RDC WinWDM)\r\n" \
    "            exit code: 0 installed, 1 not finished, 2 not installed, 3 installed without sound"
#define WKT_CONVERTER_SEVERAL "The package has more than one driver; choose one with /device. Nothing was installed."
#define WKT_CONVERTER_TARGET "/install works only for the Windows that is running. Nothing was installed."
#define WKT_CONVERTER_LISTING "/install cannot be used with /devices. Nothing was installed."
#define WKT_CONVERTER_PATH "The path of the output folder is too long. Choose a shorter one."
#define WKT_CONVERTER_NO_START "RDC WinWDM Info could not be started."

/* Uninstalling */
#define WKT_ASK "Uninstall |?"
#define WKT_ASK_DELETE "Files to delete, unless something else uses them or they were changed: |"
#define WKT_ASK_KEEP "Files that stay, because they were there before: |"
#define WKT_ASK_STOP "The driver stops when Windows restarts."
#define WKT_ASK_FOREIGN "| was not installed with this program. If another program installed it, use that program to uninstall it."
#define WKT_ASK_ANYWAY "Uninstall it here anyway? Its files stay."
#define WKT_UNINSTALLING "Uninstalling the driver..."
#define WKT_GONE "The driver is uninstalled."
#define WKT_GONE_RESTART "The driver is uninstalled. Restart Windows to stop it."
#define WKT_KEPT "These files stay, because something else uses them or they were changed: |"
#define WKT_NOT_UNINSTALLED "The driver was not uninstalled. |"
#define WKT_LEFT "These files could not be deleted: |."
#define WKT_UNINSTALL_UNFINISHED "The uninstallation did not finish. | The driver is turned off. Choose Uninstall again."

#define WKT_UNINSTALL_NOT_SAVED "Windows could not save the change. It is not known whether the driver will start with Windows. " \
    "Choose Uninstall again before you restart."

/* The reasons */
#define WKT_WHY_RIGHTS "Administrator rights are required."
#define WKT_WHY_SETUP "RDC WinWDM Setup or Uninstall is running, or another driver is being installed. Close it and try again."
#define WKT_WHY_BUSY "Another driver is being installed or uninstalled."
#define WKT_WHY_CONVERT "The INF file could not be converted. Open it in RDC INF Converter to see why."
#define WKT_WHY_NO_DRIVER "This INF file has no driver for this Windows."
#define WKT_WHY_MISSING "The file | is missing from the driver's folder."
#define WKT_WHY_CABINET "The driver is inside a cabinet file. Unpack it first."
#define WKT_WHY_INSTALLED "This driver is installed already."
#define WKT_WHY_VERSION "Another version of this driver is installed. Uninstall it, restart Windows, then install this one."
#define WKT_WHY_RESTART "This driver was just uninstalled. Restart Windows first."
#define WKT_WHY_FILE "A different file named | is already in the drivers folder. If nothing else uses it, delete it and try again."
#define WKT_WHY_FILES "The package has too many drivers or files, or a name in it is too long."
#define WKT_WHY_USB "Windows starts from a USB disk. Drivers cannot be changed in this case."
#define WKT_WHY_HOST_OFF "The WDM driver host is turned off on this computer."
#define WKT_WHY_HOST_OTHER "The WDM driver host is not the one of this RDC WinWDM. Run RDC WinWDM Setup again."
#define WKT_WHY_HOST "The WDM driver host could not be installed (error |)."
#define WKT_WHY_COPY "The file | could not be copied. Is the disk full?"
#define WKT_WHY_SOUND "The sound settings of Windows could not be changed."
#define WKT_WHY_WRITE "Windows could not save the change (error |)."
#define WKT_WHY_NO_TOOL "HOSTCTL.EXE or INFCONVC.EXE is missing. Run RDC WinWDM Setup again."
#define WKT_WHY_NO_START "HOSTCTL.EXE or INFCONVC.EXE could not be started (error |)."
#define WKT_WHY_GONE "It is not installed any more."
#define WKT_WHY_OTHER "The report of HOSTCTL.EXE was: |."

#endif
