# macOS application package

Build on the target architecture using the [Homebrew build instructions](../../README.md#other-platforms). Run `gmake package` from the repository root. Packaging never downloads dependencies. The archive is specific to the build host's architecture and compatible macOS versions.

The three executables live under `Contents/MacOS`. The build traverses Mach-O load commands for the applications, Homebrew libraries and GdkPixbuf modules. It stages the resolved binaries in `Contents/Frameworks`, replaces non-system references with paths relative to their loaders and removes build-time search paths. Packaging stops on conflicting names, unresolved libraries or dependencies outside Homebrew and the Apple system library directories. The build host still needs Homebrew. The installed application should not require it.

`Contents/Resources` holds the compiled GTK settings schemas, the bundled Roboto Mono font, Fontconfig configuration, available themes, MIME and Poppler data, a loader template and notices. At startup the desktop and media helper select the installed resources relative to their own executable. Each process instantiates GdkPixbuf's absolute loader list in a private temporary file, loads the list and unlinks the temporary file. The signed application is never edited at startup.

## Signature and notarization

The default build creates an ad hoc signature and makes no notarization request. To sign locally with a Developer ID Application certificate already installed in the build user's keychain, set `CCURATE_SIGN_IDENTITY` to the certificate's name or fingerprint. This enables hardened runtime signing and timestamping. An authorized release can also set `CCURATE_NOTARY_PROFILE` to a previously configured notarytool keychain profile. Only this second setting requests a submission to Apple. The packager waits for the response and staples and validates the ticket before creating the archive. Keep credentials outside the repository.

## Verification

Run the following command on macOS after packaging.

```sh
bash tests/macos_bundle.sh dist/ccurate-Darwin-*.tar.gz
```

The check extracts into a path with spaces, verifies the complete signature and dependency graph, overrides host data paths, runs the CLI, exercises preview and manual analysis and launches the GTK smoke test. A second signature verification detects accidental writes to the installed application. The package check cannot establish hardware compatibility or confer a distribution identity.
