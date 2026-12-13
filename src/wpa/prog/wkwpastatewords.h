/* Words used by the Wi-Fi window and its read-only diagnostic observer.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WK_WPA_STATE_WORDS_H
#define WK_WPA_STATE_WORDS_H

#define WKUI_DISCONNECTED "Not connected."
#define WKUI_SCANNING "Looking for networks."
#define WKUI_CONNECTING "Connecting to "
#define WKUI_CONNECTED "Connected to "
#define WKUI_CONNECTING_FORMAT WKUI_CONNECTING "%s."
/* Draft wording, for the maintainers' approval: connecting with no name known. */
#define WKUI_CONNECTING_UNNAMED "Connecting."
#define WKUI_CONNECTED_CIPHER_FORMAT WKUI_CONNECTED "%s (%s, %s)."
#define WKUI_CONNECTED_FORMAT WKUI_CONNECTED "%s (%s)."

#define WKUI_SERVICE "The WPA service is not running."
#define WKUI_DENIED "Only administrators can change wireless networks."
#define WKUI_TRANSPORT "The WPA service could not be reached."
#define WKUI_START "The WPA supplicant could not be started."
#define WKUI_WINDOW_CLASS "WkWpaWindow"

#endif
