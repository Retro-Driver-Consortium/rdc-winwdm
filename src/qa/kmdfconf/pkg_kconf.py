"""Lay out the install packages of the KMDF conformance client and sign their
catalogs with the lane's test certificate.

  python pkg_kconf.py --built <build_kconf.py --out folder> --out <folder>
                      [--kits <folder>] [--keys <folder>]

Writes <out>/pkg9 and <out>/pkg11 (INF, client image, Microsoft's coinstaller
of that KMDF version from the WDK 8.1 redistributable, catalog), <out>/pkgb9
and <out>/pkgb11 (the class bind variant) and <out>/tools (KCONFD.EXE and
the test certificate).

The kits folder (--kits or the environment variable KCONF_KITS) holds
WinDDK71 and wdk81 as build_kconf.py reads them; the key folder (--keys or
KCONF_KEYS) holds rdcutest.pfx, rdcutest.cer and rdcutest.pass. Neither is
tracked.

The coinstaller DLLs are Microsoft's (WDK 8.1, redist\\wdf\\x86, on the
kit's list of redistributable files); they are only copied into the package
and are never tracked. --out may not be inside this repository's tree, with
one exception: the rig's own pkg folder (src/qa/kmdfconf/rig/pkg), which is
in .gitignore.

The test certificate's password is read here, in this process, and is never
printed, stored or put on a command line. The PFX is imported in-process
(PFXImportCertStore) into a store in this process's memory with
PKCS12_NO_PERSIST_KEY, which Microsoft documents as not persisting the key:
its private key is not written to any key store of the system, of the user or
of a provider (no key container, no key file), it is never stored, and it is
gone when the store is closed or the process ends, on every path, a failure or a kill included (on the build host
the user's key containers were the same before and after a whole run and
after an import with a wrong password). There is nothing to clean up, so no
key container is ever listed, opened or deleted. The catalogs are signed in-process with that key through
SignerSignEx (mssign32.dll, the call SignTool makes; SHA-1, the signing
certificate's chain, the individual Authenticode statement, no time stamp:
the catalog came out byte for byte as the WDK 7.1 SignTool signs it with the
same certificate by store and thumbprint). Before signing, every certificate of the import is checked: one
whose key the import did persist anyway (it carries the key provider
information of a stored container) fails the run, naming the certificate,
that container, its provider and key set, and says that it may need removing
by hand once checked to be this import's and of the test key; the signing
certificate must hold an in-memory key and be rdcutest.cer itself, the same
encoded certificate the guests trust. The password file's content is used as it is, only its line
end dropped.

Copyright (c) 2026 Retro Driver Consortium.
Contributors: ages2001 and yeokm1.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import ctypes
import hashlib
import os
import shutil
import subprocess
import sys
import time
from ctypes import wintypes
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
RIG_PKG = HERE / "rig" / "pkg"
SIGNING_REG = (
    "Windows Registry Editor Version 5.00\r\n\r\n"
    "[HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Driver Signing]\r\n\"Policy\"=hex:00\r\n\r\n"
    "[HKEY_CURRENT_USER\\Software\\Microsoft\\Driver Signing]\r\n\"Policy\"=hex:00\r\n")


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def inside(p, root):
    try:
        p.relative_to(root)
        return True
    except ValueError:
        return False


# ------------------------------------------------------------------ the in-memory signing key --

class _Blob(ctypes.Structure):
    _fields_ = [("cbData", wintypes.DWORD), ("pbData", ctypes.POINTER(ctypes.c_ubyte))]


class _KeyProvInfo(ctypes.Structure):
    _fields_ = [("pwszContainerName", wintypes.LPWSTR), ("pwszProvName", wintypes.LPWSTR),
                ("dwProvType", wintypes.DWORD), ("dwFlags", wintypes.DWORD), ("cProvParam", wintypes.DWORD),
                ("rgProvParam", ctypes.c_void_p), ("dwKeySpec", wintypes.DWORD)]


class _Bits(ctypes.Structure):
    _fields_ = [("cbData", wintypes.DWORD), ("pbData", ctypes.c_void_p), ("cUnusedBits", wintypes.DWORD)]


class _AlgId(ctypes.Structure):
    _fields_ = [("pszObjId", ctypes.c_char_p), ("Parameters", _Blob)]


class _PublicKeyInfo(ctypes.Structure):
    _fields_ = [("Algorithm", _AlgId), ("PublicKey", _Bits)]


class _CertInfo(ctypes.Structure):
    # only the members up to the public key are read
    _fields_ = [("dwVersion", wintypes.DWORD), ("SerialNumber", _Blob), ("SignatureAlgorithm", _AlgId),
                ("Issuer", _Blob), ("NotBefore", wintypes.FILETIME), ("NotAfter", wintypes.FILETIME),
                ("Subject", _Blob), ("SubjectPublicKeyInfo", _PublicKeyInfo)]


class _CertContext(ctypes.Structure):
    _fields_ = [("dwCertEncodingType", wintypes.DWORD), ("pbCertEncoded", ctypes.c_void_p),
                ("cbCertEncoded", wintypes.DWORD), ("pCertInfo", ctypes.POINTER(_CertInfo)),
                ("hCertStore", ctypes.c_void_p)]


# mssign32.h
class _SignerFileInfo(ctypes.Structure):
    _fields_ = [("cbSize", wintypes.DWORD), ("pwszFileName", wintypes.LPCWSTR), ("hFile", ctypes.c_void_p)]


class _SignerSubjectInfo(ctypes.Structure):
    _fields_ = [("cbSize", wintypes.DWORD), ("pdwIndex", ctypes.POINTER(wintypes.DWORD)),
                ("dwSubjectChoice", wintypes.DWORD), ("pSignerFileInfo", ctypes.POINTER(_SignerFileInfo))]


class _SignerCertStoreInfo(ctypes.Structure):
    _fields_ = [("cbSize", wintypes.DWORD), ("pSigningCert", ctypes.c_void_p), ("dwCertPolicy", wintypes.DWORD),
                ("hCertStore", ctypes.c_void_p)]


class _SignerCert(ctypes.Structure):
    _fields_ = [("cbSize", wintypes.DWORD), ("dwCertChoice", wintypes.DWORD),
                ("pCertStoreInfo", ctypes.POINTER(_SignerCertStoreInfo)), ("hwnd", ctypes.c_void_p)]


class _SignerAttrAuthcode(ctypes.Structure):
    _fields_ = [("cbSize", wintypes.DWORD), ("fCommercial", wintypes.BOOL), ("fIndividual", wintypes.BOOL),
                ("pwszName", wintypes.LPCWSTR), ("pwszInfo", wintypes.LPCWSTR)]


class _SignerSignatureInfo(ctypes.Structure):
    _fields_ = [("cbSize", wintypes.DWORD), ("algidHash", wintypes.DWORD), ("dwAttrChoice", wintypes.DWORD),
                ("pAttrAuthcode", ctypes.POINTER(_SignerAttrAuthcode)), ("psAuthenticated", ctypes.c_void_p),
                ("psUnauthenticated", ctypes.c_void_p)]


PKCS12_NO_PERSIST_KEY = 0x8000
CERT_KEY_PROV_INFO_PROP_ID = 2
CERT_SHA1_HASH_PROP_ID = 3
CERT_KEY_CONTEXT_PROP_ID = 5
CERT_NCRYPT_KEY_HANDLE_PROP_ID = 78
CRYPT_E_NOT_FOUND = 0x80092004
ERROR_NO_MORE_FILES = 18
CRYPT_MACHINE_KEYSET = 0x20
X509_ASN_ENCODING = 1
PKCS_7_ASN_ENCODING = 0x10000
SIGNER_SUBJECT_FILE = 1
SIGNER_CERT_STORE = 2
SIGNER_CERT_POLICY_CHAIN = 2
SIGNER_AUTHCODE_ATTR = 1
CALG_SHA1 = 0x8004


class InMemorySigner:
    """The PFX imported with PKCS12_NO_PERSIST_KEY into a store in this process's memory; signs files in-process
    with SignerSignEx. Nothing of the key is ever stored outside this process, so nothing is cleaned up."""

    def __init__(self, pfx, password, cer):
        c = self.c = ctypes.WinDLL("crypt32", use_last_error=True)
        m = self.m = ctypes.WinDLL("mssign32", use_last_error=True)
        c.PFXImportCertStore.restype = ctypes.c_void_p
        c.PFXImportCertStore.argtypes = [ctypes.POINTER(_Blob), wintypes.LPCWSTR, wintypes.DWORD]
        c.CertEnumCertificatesInStore.restype = ctypes.c_void_p
        c.CertEnumCertificatesInStore.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
        c.CertDuplicateCertificateContext.restype = ctypes.c_void_p
        c.CertDuplicateCertificateContext.argtypes = [ctypes.c_void_p]
        c.CertGetCertificateContextProperty.restype = wintypes.BOOL
        c.CertGetCertificateContextProperty.argtypes = [ctypes.c_void_p, wintypes.DWORD, ctypes.c_void_p,
                                                        ctypes.POINTER(wintypes.DWORD)]
        c.CertCloseStore.restype = wintypes.BOOL
        c.CertCloseStore.argtypes = [ctypes.c_void_p, wintypes.DWORD]
        c.CertFreeCertificateContext.restype = wintypes.BOOL
        c.CertFreeCertificateContext.argtypes = [ctypes.c_void_p]
        c.CertCreateCertificateContext.restype = ctypes.POINTER(_CertContext)
        c.CertCreateCertificateContext.argtypes = [wintypes.DWORD, ctypes.c_void_p, wintypes.DWORD]
        c.CertComparePublicKeyInfo.restype = wintypes.BOOL
        c.CertComparePublicKeyInfo.argtypes = [wintypes.DWORD, ctypes.POINTER(_PublicKeyInfo),
                                               ctypes.POINTER(_PublicKeyInfo)]
        m.SignerSignEx.restype = ctypes.c_long
        m.SignerSignEx.argtypes = [wintypes.DWORD, ctypes.POINTER(_SignerSubjectInfo), ctypes.POINTER(_SignerCert),
                                   ctypes.POINTER(_SignerSignatureInfo), ctypes.c_void_p, wintypes.LPCWSTR,
                                   ctypes.c_void_p, ctypes.c_void_p, ctypes.POINTER(ctypes.c_void_p)]
        m.SignerFreeSignerContext.restype = ctypes.c_long
        m.SignerFreeSignerContext.argtypes = [ctypes.c_void_p]
        self.mem = None
        self.cert = None
        self.cer = None
        self.thumb = None
        der = Path(cer).read_bytes()
        data = Path(pfx).read_bytes()
        self.cer = c.CertCreateCertificateContext(X509_ASN_ENCODING | PKCS_7_ASN_ENCODING, der, len(der))
        if not self.cer:
            raise SystemExit("test certificate not read (error %d)" % ctypes.get_last_error())
        try:
            buf = (ctypes.c_ubyte * len(data)).from_buffer_copy(data)
            self.mem = c.PFXImportCertStore(ctypes.byref(_Blob(len(data), buf)), password, PKCS12_NO_PERSIST_KEY)
            if not self.mem:
                raise SystemExit("PFX import failed (error %d)" % ctypes.get_last_error())
            self._find_signer()
        except BaseException:
            self.close()
            raise

    def _prop(self, ctx, pid):
        """A property's bytes, None when the certificate has none; raises on any other error."""
        size = wintypes.DWORD(0)
        if not self.c.CertGetCertificateContextProperty(ctx, pid, None, ctypes.byref(size)):
            err = ctypes.get_last_error() & 0xFFFFFFFF
            if err == CRYPT_E_NOT_FOUND:
                return None
            raise SystemExit("certificate property %d unreadable (error %08x)" % (pid, err))
        b = ctypes.create_string_buffer(max(size.value, 1))
        if not self.c.CertGetCertificateContextProperty(ctx, pid, b, ctypes.byref(size)):
            raise SystemExit("certificate property %d unreadable (error %08x)"
                             % (pid, ctypes.get_last_error() & 0xFFFFFFFF))
        return b

    def _find_signer(self):
        """Every certificate of the import: none may name a stored key; the signer is the one with an in-memory key
        that is rdcutest.cer itself (the same encoded certificate, the one the guests trust)."""
        der = ctypes.string_at(self.cer.contents.pbCertEncoded, self.cer.contents.cbCertEncoded)
        persisted = []
        ctx = None
        while True:
            ctx = self.c.CertEnumCertificatesInStore(self.mem, ctx)
            if not ctx:
                err = ctypes.get_last_error() & 0xFFFFFFFF
                if err not in (CRYPT_E_NOT_FOUND, ERROR_NO_MORE_FILES):
                    raise SystemExit("the PFX's certificates not listed whole (error %08x)%s"
                                     % (err, self._persisted_text(persisted)))
                break
            try:
                kp = self._prop(ctx, CERT_KEY_PROV_INFO_PROP_ID)
                th = self._prop(ctx, CERT_SHA1_HASH_PROP_ID)
                thumb = th.raw[:20].hex() if th is not None else "unknown"
                if kp is not None:
                    info = ctypes.cast(kp, ctypes.POINTER(_KeyProvInfo)).contents
                    persisted.append("certificate %s: container %s of %s (type %d, %s key set)"
                                     % (thumb, info.pwszContainerName, info.pwszProvName, info.dwProvType,
                                        "machine" if info.dwFlags & CRYPT_MACHINE_KEYSET else "user"))
                    continue
                if (self._prop(ctx, CERT_KEY_CONTEXT_PROP_ID) is None
                        and self._prop(ctx, CERT_NCRYPT_KEY_HANDLE_PROP_ID) is None):
                    continue
                cc = ctypes.cast(ctypes.c_void_p(ctx), ctypes.POINTER(_CertContext)).contents
                if ctypes.string_at(cc.pbCertEncoded, cc.cbCertEncoded) == der and self.cert is None:
                    if th is None:
                        raise SystemExit("certificate thumbprint missing")
                    self.cert = self.c.CertDuplicateCertificateContext(ctx)
                    if not self.cert:
                        raise SystemExit("certificate not kept (error %d)" % ctypes.get_last_error())
                    self.thumb = thumb
            except BaseException as e:
                self.c.CertFreeCertificateContext(ctx)
                if isinstance(e, SystemExit) and persisted:
                    raise SystemExit(str(e) + self._persisted_text(persisted))
                raise
        if persisted:
            raise SystemExit("the PFX import stored a private key although asked not to" + self._persisted_text(persisted))
        if self.cert is None:
            raise SystemExit("the PFX holds no certificate equal to rdcutest.cer with an in-memory private key")

    @staticmethod
    def _persisted_text(persisted):
        if not persisted:
            return ""
        return ("; " + "; ".join(persisted) + ". Such a container may hold the test key: check that it was made by "
                "this import and that it holds rdcutest.cer's key before removing it by hand")

    def sign(self, path):
        """Signs path (a catalog) in place: SHA-1, the certificate's chain, the individual statement, no time stamp."""
        index = wintypes.DWORD(0)
        fi = _SignerFileInfo(ctypes.sizeof(_SignerFileInfo), str(path), None)
        subject = _SignerSubjectInfo(ctypes.sizeof(_SignerSubjectInfo), ctypes.pointer(index), SIGNER_SUBJECT_FILE,
                                     ctypes.pointer(fi))
        store = _SignerCertStoreInfo(ctypes.sizeof(_SignerCertStoreInfo), self.cert, SIGNER_CERT_POLICY_CHAIN, self.mem)
        cert = _SignerCert(ctypes.sizeof(_SignerCert), SIGNER_CERT_STORE, ctypes.pointer(store), None)
        attr = _SignerAttrAuthcode(ctypes.sizeof(_SignerAttrAuthcode), False, True, None, None)
        sig = _SignerSignatureInfo(ctypes.sizeof(_SignerSignatureInfo), CALG_SHA1, SIGNER_AUTHCODE_ATTR,
                                   ctypes.pointer(attr), None, None)
        out = ctypes.c_void_p()
        hr = 0
        try:
            hr = self.m.SignerSignEx(0, ctypes.byref(subject), ctypes.byref(cert), ctypes.byref(sig), None, None, None,
                                     None, ctypes.byref(out)) & 0xFFFFFFFF
        finally:
            freed = 0
            if out:
                freed = self.m.SignerFreeSignerContext(out) & 0xFFFFFFFF
            if hr:
                raise SystemExit("signing %s failed (%08x)%s" % (Path(path).name, hr,
                                 "; its signer context not freed (%08x)" % freed if freed else ""))
            if freed:
                raise SystemExit("signer context of %s not freed (%08x)" % (Path(path).name, freed))
        print("Successfully signed: %s" % path)

    def close(self):
        problems = []
        for attr in ("cert", "cer"):
            ctx = getattr(self, attr)
            setattr(self, attr, None)
            if ctx and not self.c.CertFreeCertificateContext(ctx):
                problems.append("certificate not freed (error %d)" % ctypes.get_last_error())
        if self.mem:
            mem, self.mem = self.mem, None
            # the in-memory key goes with the store's last reference
            if not self.c.CertCloseStore(mem, 0):
                problems.append("imported store not closed (error %d)" % ctypes.get_last_error())
        if problems:
            raise SystemExit("signing: " + "; ".join(problems))

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()
        return False


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--built", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--kits", default=os.environ.get("KCONF_KITS"), help="kits folder (or KCONF_KITS)")
    ap.add_argument("--keys", default=os.environ.get("KCONF_KEYS"), help="test key folder (or KCONF_KEYS)")
    a = ap.parse_args()
    if not a.kits or not a.keys:
        raise SystemExit("--kits and --keys (or KCONF_KITS and KCONF_KEYS) are needed")
    built, out, kits, keys = Path(a.built), Path(a.out).resolve(), Path(a.kits), Path(a.keys)
    if inside(out, REPO) and not inside(out, RIG_PKG):
        raise SystemExit("--out is inside the repository: Microsoft's coinstallers would be copied there "
                         "(use a folder outside the tree, or the ignored rig/pkg)")
    redist = kits / "wdk81/kit/Windows Kits/8.1/redist/wdf/x86"
    inf2cat = kits / "WinDDK71/bin/selfsign/Inf2Cat.exe"
    ver = time.strftime("%m/%d/%Y", time.gmtime(time.time() - 86400)) + ",1.0.0.0"  # inf2cat refuses a date after UTC today
    template = (HERE / "kconf.inf.in").read_text()
    tools = out / "tools"
    tools.mkdir(parents=True, exist_ok=True)
    shutil.copy(built / "KCONFD.EXE", tools)
    shutil.copy(keys / "rdcutest.cer", tools)
    # driver signing ignored on XP (an unsigned-driver question would stop the install); Vista trusts the test certificate
    (out / "SIGNING.REG").write_bytes(SIGNING_REG.encode("ascii"))
    with InMemorySigner(keys / "rdcutest.pfx", (keys / "rdcutest.pass").read_text().rstrip("\r\n"),
                        keys / "rdcutest.cer") as signer:
        print("signing certificate sha1 %s, private key in this process only" % signer.thumb)
        # pkg9 and pkg11: the client; pkgb9 and pkgb11: the class-bind variant, on its own device ROOT\RDCKCLSB
        for pk, sysname, svc, cat, hwid, minor, mm, disp in (
                ("pkg9", "RDCKC9", "RdcKConf", "rdckc9", "ROOT\\RDCKCONF", 9, "09", "KMDF conformance client"),
                ("pkg11", "RDCKC11", "RdcKConf", "rdckc11", "ROOT\\RDCKCONF", 11, "11", "KMDF conformance client"),
                ("pkgb9", "RDCKB9", "RdcKClsBind", "rdckb9", "ROOT\\RDCKCLSB", 9, "09", "KMDF class bind probe"),
                ("pkgb11", "RDCKB11", "RdcKClsBind", "rdckb11", "ROOT\\RDCKCLSB", 11, "11", "KMDF class bind probe")):
            pkg = out / pk
            if pkg.exists():
                shutil.rmtree(pkg)
            pkg.mkdir(parents=True)
            shutil.copy(built / (sysname + ".SYS"), pkg)
            shutil.copy(redist / ("WdfCoInstaller010%s.dll" % mm), pkg)
            inf = (template.replace("@SYS@", sysname).replace("@CAT@", cat).replace("@SVC@", svc).replace("@HWID@", hwid)
                   .replace("@DISP@", disp).replace("@MINOR@", str(minor)).replace("@MM@", mm).replace("@VER@", ver))
            infname = pkg / (cat + ".inf")
            infname.write_bytes(inf.replace("\n", "\r\n").encode("ascii"))
            r = subprocess.run([str(inf2cat), "/driver:" + str(pkg), "/os:XP_X86,Vista_X86"], capture_output=True, text=True)
            sys.stdout.write(r.stdout + r.stderr)
            if r.returncode:
                raise SystemExit("inf2cat failed")
            signer.sign(pkg / (cat + ".cat"))
            for f in sorted(pkg.iterdir()):
                print(pk, f.name, f.stat().st_size, sha(f))
    for f in sorted(tools.iterdir()):
        print("tools", f.name, f.stat().st_size, sha(f))


if __name__ == "__main__":
    main()
