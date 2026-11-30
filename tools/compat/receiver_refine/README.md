# Exact-build receiver refinement payload

These are the complete source and fixtures for the compact payload embedded in
`BTLEAdvFixup/BTLEAdvReceiverPayload.hpp`. No proprietary executable or SDK is
redistributed here. The pinned x86_64 sharingd UUID is
`2D79DBE0-3E36-339E-8AED-00F95667B17D`; do not retarget offsets by hand.

On an Intel Mac with Xcode command-line tools and Swift/Foundation, run:

```
python3 tools/build_receiver_payload.py
```

The builder uses a temporary directory. It compiles the Foundation factory,
extracts relocation-free text, assembles the relative-call wrapper, and runs real
Swift ABI/ownership and mapped-image fixtures under ASan/UBSan. It checks the
resulting bytes against the checked-in kernel header. It does not load code into
sharingd, install a Kext, change EFI, or modify any system/security setting.
`--write-header` explicitly updates the generated header after all fixtures pass.

The wrapper first calls the original helper through the copied six-byte prologue.
Only two precise return PCs with matching original call instructions may use
`UUID16 || original-key8`. Authentication/contact callers retain the original
owned result. Unsupported Data encodings/lengths and invalid identifiers fall
back. The inline Data ABI and all imported runtime slots are specific to the
pinned build. Page delivery and integrity handling are separate kernel code;
these fixtures cannot establish its hardware safety or lasting visibility.

`python3 tools/build_receiver_payload.py --identity-payload` checks the separate
UUID16-only presence-key candidate. Add `--write-header` to regenerate its header
after all owned fixtures pass. Original hash updates on one identifier remain one
presence entry; another identifier with the same hash remains distinct. All-zero
UUIDs are refused. The same mapped payload fixture confirms the unchanged contact
caller and original owned fallback results. This mode is selected separately at
runtime and does not modify existing generated payloads or install a Kext.

`python3 tools/build_receiver_payload.py --text-tail-fixture` tests the same
adapter at the audited trailing-`__TEXT` offset `0x7698d0` in an anonymous owned
image. This adjusts every relative import, original-helper branch and caller
whitelist displacement. It cannot update the generated Kext header and does not
enable a delivery path. In particular it establishes neither that this page is
faulted before the helper is used nor that a shared-page patch is safe to load.
Keep the withdrawn kernel receiver experiment disabled. This fixture is only a
step toward a delivery design that leaves the initial header range unchanged.
