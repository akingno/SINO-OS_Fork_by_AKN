# Private test volume isolation

10.2 C removed the transitional fixed vfs/test_fixture backend and its private protection-header format. Production has a single ext2 namespace. The old test-volume-isolation entry is retired.

`tests/host/ext2-system/matrix.js` verifies missing, non-ext2, corrupt, unsupported, dirty and ambiguous volumes, creation of user, and a partition in IDE3. Private input copies and complete hashes establish that rejected volumes remain unchanged. `faults.js cleanup` verifies resource ownership and progress during exit/cancel; `io.js` verifies confirmed prefixes on real device errors. The block and selection host suites retain range, overlap, identity and rollback coverage.

Tests use explicitly mapped private images and QMP identity checks. A fixture is never substituted for the developer data disk. Logs, exact source/build identities and private output disks remain with the run report. Stable entry points and counts are listed in [TESTING](../tests/TESTING.md); current evidence is in [C implementation](ext2-c-implementation.md).
