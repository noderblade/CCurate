# Third-party code

Raven's source snapshot is preserved under `vendor/Raven`:

- Repository: https://github.com/oscar-soirey/Raven
- Revision: `ede33eb15f986766f063aadb109f3c379cd8f6ea`
- CMake project version: 0.2.1
- Main license: Apache-2.0, see `vendor/Raven/LICENSE`.

Keep Raven's bundled dependency notices/licenses with its source. Its existing
third-party assets and libraries retain their respective original terms.

Raven is preserved for evaluation only and is excluded from all build targets.
The nextgen application links the system versions of OpenSSL libcrypto,
libzstd and GTK 4 with its platform dependencies. The media reader uses
GdkPixbuf, Poppler GLib, FFmpeg and libarchive. Their licenses apply when redistributing
software built with them. The repository does not contain copies of these libraries. The Windows CI
artifact stages the UCRT64 runtime beside the executables. It includes
the toolchain notices in share/licenses and the UCRT64 package versions
in build-packages.txt.

The macOS package contains a resolved set of Homebrew libraries in
Contents/Frameworks. Contents/Resources/build-packages.txt lists the
corresponding package versions. The licenses directory includes notices
shipped at the top level of those Homebrew packages. Review redistribution
requirements for the precise build before distributing binaries externally.
