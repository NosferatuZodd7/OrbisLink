# orbislink-transfer/1 test vectors

`transfer-v1.json` is copied unchanged from NOVA-SDK
(`protocol/testvectors/transfer-v1.json`, https://github.com/NosferatuZodd7/NOVA-SDK),
where the protocol's specification (`docs/REGISTRATION_TRANSFER.md`) and the
reference generator (`protocol/testvectors/gen_transfer_v1.py`) live. It is
licensed under the Apache License 2.0, NOVA-SDK's licence.

SHA-256 of the copy:
`e86271c5b517725eb6b1f0825bc1029b78af840da9c17786b601823bd1b52b2b`

Every key, nonce, name, account ID and address in it is invented for the
vectors (addresses from the documentation ranges). `tests/test_transfer.cpp`
runs the sections that apply to the PC (the sender). Update it only by copying
a newer file from NOVA-SDK, never by editing it here.
