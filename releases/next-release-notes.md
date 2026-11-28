# Next WINWDM release notes

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

## Known limitations

- **Windows 95 OSR2 TCP/IP.** With a hosted CDC-ECM adapter, the
  second request in a burst of 100 pings with 8000-byte payloads can
  time out. The maintainers accept this as a Windows 95 TCP/IP stack
  limitation. See the [Windows 95 OSR2 reading](../docs/testing/ndis-final-round-readings.md#windows-95-osr2-62-r-63-r-67).
