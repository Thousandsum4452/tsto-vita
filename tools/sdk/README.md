# Building the VitaSDK from source

Only needed where the ready-made VitaSDK (vitasdk.org, `vdpm`) can't be downloaded. The builds from 0.1.6 on were made
with this one, in a sandbox that reaches GitHub and Ubuntu's package archive but not the GNU mirrors: VitaSDK at the
versions vitasdk/buildscripts names, then the libraries this project links at vitasdk/packages' versions. It takes a few
hours of computing. All of it happens in `$WORK` (`~/vita-build` without it); clone https://github.com/vitasdk/buildscripts and
https://github.com/vitasdk/packages into that folder first (their patches are used).

1. `fetch.sh`: newlib, vita-headers, vita-toolchain (with its psp2rela submodule), pthread-embedded; GCC 15.2.0 from
   gcc-mirror; binutils from Ubuntu's source package (2.42, not 2.46.1).
2. `build_sdk.sh`: libelf 0.8.13 (Distrotech/libelf mirror; vita-toolchain needs `libelf/` to resolve to the header
   folder itself: a `libelf -> .` link), binutils with the Vita patches (0001's two lines placed by hand for 2.42's
   elf.sc), vita-toolchain, GCC (all-gcc), vita-headers stubs, newlib, pthread-embedded, GCC's target libraries.
3. `fetch_libs.sh` + `build_libs.sh`: zlib, taiHEN stubs, math-neon, SceShaccCgExt, vitaShaRK, vitaGL (`NO_DEBUG=1`; the
   app doesn't use this one since 0.2.5, it builds its own from `libs/vitaGL`),
   kubridge, openal-soft 1.19.1 with isage's Vita patch. taiHEN's stubs come from `taihen_stubs.py` (its exports.yml;
   NIDs = first 4 bytes of SHA-256 of the name, vita-toolchain's rule), because its release was out of reach.
4. `check_imports.py build/tsto-vita.elf SEGMENTS`: compares the system functions a build imports with those of a
   build known to run on a Vita (SEGMENTS: the decrypted eboot of that build). 0.2.4 against 0.1.4, which was built with
   the official stubs: 239 of 241 are the same; new are sceDisplayGetFrameBuf and sceKernelPowerTick.

`bench_zlib.sh FOLDER` makes the zlib for the PC bench (bench/build.sh calls it by itself).
