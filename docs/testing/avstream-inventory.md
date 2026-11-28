# AVStream imports and native KS exports

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

A single build-host reading for [design record 0050](../design/0050-avstream.md), task 5.5. The reading compares PE names and the tree's two KS export declarations. No driver was loaded and no device was started.

## 1. Inputs

The XP set is the 617 `.sys` files from `I386/DRIVER.CAB` followed by `I386/SP3.CAB` on Windows XP Professional SP3 x86 volume-license media, `winxp-pro-sp3-vl-x86.iso` (SHA-256 `fd8c8d42c1581e8767217fe800bfc0d5649c0ad20d754c927d6c763e446d1927`). A fresh expansion of both cabinets matched the supplied directory by filename and bytes. Their SHA-256 values are `9f0aec7a42679bcb9fc8a6006d48df8fc8a923803ec37d5a1d832add4769ab9c` and `0342bd87770400b214003e18abb6026adec6d28943cb6e10582557377415256a`. The media are the publisher's commercial releases, supplied by the tester. The native media filenames and ISO hashes are in [the NDIS 5.1 media inventory](ndis-51-catalogs.md), section 1. The host source baseline is commit `5fdab381c2e003f052440b178ccdd0a9b1ace308`.

| Source | Cabinet used for `ks.sys` | File version | SHA-256 of `ks.sys` |
|---|---|---|---|
| Windows 98 first edition retail | `WIN98/BASE4.CAB` (cabinet set) | 4.10.1998 | `ee3656eed9045f0aa7b6de402e0c180922265f12be2342e7379e042e976fdb3b` |
| Windows 98 Second Edition | `WIN98/BASE4.CAB` (cabinet set) | 4.10.2222 | `3548733a21060b88d6cab8df822d0f68c0b98f6b9c207a8ec63bdca76f67a35c` |
| Windows Millennium Edition OEM | `WIN9X/BASE2.CAB` (cabinet set) | 4.90.3000.1 | `22cd9ed3044f276f2277904d7198233e62cc7eb3468939eda2be191571d1e49b` |
| Windows 2000 RTM, SP1, SP3 | `I386/DRIVER.CAB` (SP1 and SP3 cabinet sets carry no newer member) | 5.00.2189.1 | `18a35e27b1b0830d0646925c0f4fed7a2fc8acb91fe27e054120a8208d49c9cc` |
| Windows 2000 SP4 | `I386/SP4.CAB` | 5.00.2195.6655 | `e795aaffd93295f3bd348b3b9b6d582d7c9e89cf232e4231aec5fa99fcd095a3` |
| Windows XP SP3 (reference) | `I386/SP3.CAB` | 5.3.2600.5512 | `a8d600cd0c592dfb875de2d4f1aedb207b80a43cf724051b6552bb6e539e9afc` |

## 2. How to repeat the reading

Use 7-Zip outside this repository. For the XP set, `7z e <XP-ISO> I386/DRIVER.CAB I386/SP3.CAB` then `7z e -y DRIVER.CAB '*.sys'` and `7z e -y SP3.CAB '*.sys'` into one directory. For each Windows 98 family release, use `7z x <ISO> 'win98/*.cab'` (on Me, `win9x/*.cab`) to retain the cabinet set together, then `7z e <cabinet from the table> ks.sys`. For 2000 extract the named `I386` cabinet from its ISO, then `7z e <cabinet> ks.sys`. Check the expanded files against section 1.

From the repository root, this prints module/name pairs with the ordinary and delay import reader. Comparing with `check_nt_imports.imports(path, kit_image=False)` gave identical sets for all 617 images. No covered image had a delay-only import or a KS ordinal import.

```text
python -B -c "import runpy,sys; from pathlib import Path; read=runpy.run_path('scripts/check-imports.py')['imports']; [print(p.name,m,n) for p in sorted(Path(sys.argv[1]).glob('*.sys')) for m,n in sorted(read(p.read_bytes()))]" <XP-driver-directory>
```

Read the system images' named exports with the same reader used for the 2000 catalogs. No recorded KS name was a forwarder. Join exact spellings with the names under `WhKsExports[]` in `src/host/hksusb.c` and `EXPORTS` in `src/kernel/ks.def` (remove each definition's trailing `@` and argument byte count, which the MSVC export builder removes). The two local lists both declare five names: `KsCreatePin`, `KsPinDataIntersection`, `KsPinPropertyHandler`, `KsTopologyPropertyHandler`, `KsValidateConnectRequest`. The package's `AUDIO/KS.SYS` is built from that definition. The NT host resolves its table directly. Windows 95's current PortCls library also compiles the legacy helpers in for itself.

```text
python -B -c "import sys; from pathlib import Path; sys.path.insert(0,'src/qa'); from check_nt_imports import exports; print('\n'.join(sorted(n for n in exports(Path(sys.argv[1])) if not n.startswith('#'))))" <expanded-ks.sys>
```

For the secondary scan, retain an image when its KS imports include `KsInitializeDriver`, `KsCreateFilterFactory`, or a documented AVStream object, process-pin or stream-pointer routine. Compare with the AVStream declarations in the XP DDK's `inc/crt/ks.h` and use the image's version-resource description to identify its role. Legacy KS pin creation, properties, clock or worker imports alone do not identify an AVStream minidriver. Check video capture candidates' other modules as well. The output for the selected images is [demand.csv](avstream-surface/demand.csv), with every import of `usbvideo.sys` and every KS import of each secondary match. [ks-coverage.csv](avstream-surface/ks-coverage.csv) compares the union by name against each provider.

## 3. Results

`usbvideo.sys` imports 90 names across four modules: 35 from `ks.sys`, 50 from `ntoskrnl.exe`, 2 from `hal.dll`, and 3 from `usbd.sys`. Both local KS surfaces lack all 35. The table counts missing named exports in the baseline system images. DirectX or other system updates can change the installed `ks.sys`, so release admission needs the running loader's result. See the publisher's [AVStream overview](https://learn.microsoft.com/en-us/windows-hardware/drivers/stream/avstream-overview).

| Names counted | Total | NT host KS | WINWDM KS image | 98 FE | 98 SE | Me | 2000 RTM / SP1 / SP3 / SP4 (each) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| `usbvideo.sys` KS imports absent | 35 | 35 | 35 | 33 | 17 | 0 | 5 |
| All recorded KS imports absent | 63 | 63 | 63 | 56 | 33 | 7 | 13 |

Windows 98 first edition has `KsGenerateEvent` and `KsUnregisterWorker` of the camera's 35. Windows 98 Second Edition has `KsInitializeDriver` and `KsCreateFilterFactory` but lacks the camera's leading-edge, clone, delete, unlock and advance-and-unlock stream-pointer imports, among others. Me has the full camera set. All four 2000 media lack precisely `KsGetFirstChild`, `KsGetNextSibling`, `KsGetObjectFromFileObject`, `KsGetParent` and `KsPinGetAvailableByteCount` for the camera. These results describe linkage. A routine present by name still needs an ABI and behavior reading before the camera can depend on it.

| XP image | File version | Reported role | KS imports | SHA-256 |
|---|---|---|---:|---|
| `usbvideo.sys` | 5.1.2600.5512 | USB Video Class driver | 35 | `aeb89cf43376709cdd715d844e8cbb8f2be24d39795f45f7c84f21962f3a52ab` |
| `aec.sys` | 5.1.2601.3142 | Acoustic echo canceller | 21 | `1b5796e56b0927360ce0759641b1151828bc0a9e45620d2b2d880491f5ce33d0` |
| `avcaudio.sys` | 5.1.2600.0 | 1394 audio class driver | 29 | `5fb67678748c68af78b6700bad892096733060542250aaba35d3a31d368e2680` |
| `bdasup.sys` | 5.3.2600.5512 | BDA support library | 13 | `62a7150c475d1c8d734f88b5bcac2ff7192fe22a3cdbee02ea191ef5b357bf7f` |
| `drmk.sys` | 5.1.2600.5512 | Kernel DRM descrambler filter | 13 | `0518a1fc540c036e6864da8c01cade043d4f897d7fcf8c61352865131deb7414` |
| `drmkaud.sys` | 5.1.2600.5512 | Kernel DRM audio descrambler filter | 1 | `c8c6fb97ab0871c8c88a2201525a5cf10d5131cb6980d32692ed7a8f58399ad5` |
| `msfsio.sys` | 5.1.2600.0 | File-system I/O filter | 9 | `471f08037df1e3bb88045dcab54826549b1cb69c95b3d3d40ea71fe227ce414d` |
| `mstee.sys` | 5.3.2600.5512 | Tee and communication transform filter | 7 | `38602f280bf69eba3706ad175afc1aeb561a8302b4b61e3fecb3c27d7a9bdb41` |
| `philtune.sys` | 5.1.2600.0 | Philips tuner/demodulator, also imports `bdasup.sys` | 4 | `1c4fa5827dcd3a08c5951f146147203af4e202a6842a0d6140b5101db0979a0f` |
| `splitter.sys` | 5.1.2600.5512 | Kernel audio splitter | 16 | `dd17733cbb370fca08f0296704d7cbeaca3c8f76d0abe4761c3b1ffdf7481d9e` |
| `usbaudio.sys` | 5.1.2600.5512 | USB audio class driver | 32 | `226d032912d396117213fc29cd0bb5a8b2f872dd91d92f254f2f1fe392481b61` |

`usbvideo.sys` is the only identified AVStream minidriver for video-frame capture in the set. `philtune.sys` is part of a tuner path and its imports do not establish a video-frame output. `tsbvcap.sys`, `atirtcap.sys`, `sonydcam.sys`, `usbcamd.sys` and `usbcamd2.sys` import `stream.sys` and have no direct `ks.sys` imports. `usbaudio.sys` and `avcaudio.sys` are audio capture candidates. The remaining secondary matches establish AVStream API use only.
