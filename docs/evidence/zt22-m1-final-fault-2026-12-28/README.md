# SR139 / ZT-22 M1 final marker fault qualification — FAIL / HOLD

2026-12-28 11:52:20 Human approval: strict M1 qualification only, design addendum bd5b128be1b8d3efef4083f52ae12c4669e5f187. No production integration, source merge, release, M2 or M3 authority. This evidence branch is not a new design candidate. Original candidate PR1286 head 66a34b3bcc16bb23e1d8bd1ae1038a365678f766 tree 21886a0e37192ba248d27a12de2c015fca355fb2 unchanged; exact matching local compilation commit 6591b23c87d46a35ba129fef8535bde9f44b7b51. Qt 6.8.3 GCC 14.2 Linux, transport security ON, prior test object used, not full CTest rerun.

## Environment and actual method

Isolated protected mode 0700 own scratch directory, actual /workspace ext4 mounted rw. Device identity is only observed via findmnt, no block-device access or mount/administrative state change. Two separate protected directories. First establish a valid control generation with private select/replace, verify from independent fresh process. Then actual final pending unlink followed by test-only GNU linker `--wrap=unlinkat,fsync,openat` returning EIO for that exact directory sync; second fixture additionally returns EIO for the attempted exclusive pending restore. In both cases release the scope lock, exit, execute a separate new process acquiring the lock and test actual managedCredentialState/loadManagedCredential. Test-only synthetic literals, no real credentials or secret values output. Real ext4 file operations, not real disk failure, power loss, reboot or media destruction. Injection exists only in dedicated executable.

Compiled the source included here with the exact existing CTest implementation objects; command shape (variables refer to actual build root):
```sh
c++ -std=c++17 -O2 -fPIC -I"$repo/src/runtime/src" -I"$qt/include" \
-I"$qt/include/QtCore" -I"$qt/include/QtNetwork" \
hytest-m1-final-fault.cpp "$obj/hymanagedcredentialstore.cpp.o" "$obj/hysecuritydescriptor.cpp.o" \
-Wl,--wrap=fsync,--wrap=unlinkat,--wrap=openat -L"$rt" -L"$qt/lib" \
-Wl,-rpath,"$rt:$qt/lib" -lHyRemoteRemoteAccess -lQt6Network -lQt6Core -o hytest-m1-final-fault
```
The object paths were under `build/zt22-posix-component/runtime/tests/CMakeFiles/hyremote-security-descriptor-test.dir/__/src/detail/`. For each separate own 0700 test dir: run `setup`, `probe`, `fault-single` or `fault-double`, then `probe` as four independent process invocations. No production hook or API change.

## Results (see exact log)

- Single injected error: actual final unlink succeeds, simulated directory sync EIO, result Indeterminate; restoration succeeds, marker exists, new process refuses load. Pass only this specific case.
- Dual injected error: actual unlink succeeds; simulated directory sync and subsequent exclusive marker recreation both fail with EIO; private writer returns Indeterminate yet marker is absent; separate new process recognizes Selected and accepts **new** generation. **FAIL strict M1 fail-closed criterion**. This is private storage acceptance, not a real listener or authentication event, since the component is not wired to public API.
- Therefore current M1 candidate cannot be admitted; PR1286 remains Draft/HOLD, no source integration or merge. Do not treat this as full M1 qualification, or actual persistent device failure / power loss validation. Do not silently substitute M2/M3 or weaken no-auto-selection contract.

## SHA256

- Test executable: d25d0d127051d2f4d9fcfd208e6d8bee7c8efbaf77f4178972be38dade5d6c11
- Test fixture source: a94567a1819cbbd3624a1bd43a74bdf205c26375423ad7c6499cae57c2f0479b
- Raw text log: 06cf77b00dc32e600c163b6b647447fe19a62ff7625c4bc167cdc2c3956d5f38
- Actual candidate managed store compiled object: 7726e411c54cd0a1c0055d5f93b93bd298f1e342e04c77b27d7d04b6ec676dd8

No production build targets, CI or other task state modified.
