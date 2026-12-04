# CVP key provisioning (Ed25519)

The wire protocol authenticates trajectory packets with **Ed25519** (RFC 8032)
signatures via Monocypher. Signatures are 64 bytes (`R || S`); public keys are
32 bytes.

> This project uses Ed25519, not ECDSA P-256. Ed25519 was chosen for fixed-size
> signatures, small keys, and ESP32-C6 / host-test friendliness.

## Quick start (lab)

Committed **DEV-ONLY** keys are available for lab builds only when
`CVP_ALLOW_DEV_KEYS=1` (CMake `-DCVP_ALLOW_DEV_KEYS=ON`, or the default for
`scripts/build_firmware.sh`).

- `dev_only_tx_private.h` — transmitter signing key (lab only)
- `dev_only_rx_trusted.h` — matching public key for the receiver

**Production builds must not set `CVP_ALLOW_DEV_KEYS`.** Without that flag the
build fails unless `local_tx_private.h` / `local_rx_trusted.h` are present, so
DEV keys cannot be linked silently.

**Do not use DEV-ONLY keys outside a controlled lab.**

## Generate a local key pair

```bash
cd communication/keys
./generate_keys.sh
```

This writes (gitignored):

- `local_tx_private.h` — private signing key for the transmitter
- `local_rx_trusted.h` — public verification key for the receiver

Rebuild both firmware images after generating keys so TX and RX stay matched.

## Who gets which key

| Device       | Material                         |
|--------------|----------------------------------|
| Transmitter  | Private key only (`*_tx_private.h`) |
| Receiver     | Trusted public key(s) only       |

The receiver never needs the private key.

## Future: multiple trusted transmitters

`trusted_keys.c` holds a table of `{sender_id, public_key}`. To add another
parked vehicle:

1. Generate a distinct key pair per transmitter.
2. Assign a unique `sender_id`.
3. Append a row to the trusted table (or load from NVS / a provisioning file).
4. Flash each transmitter with **only** its own private key.

## Session epochs and replay

Transmitters allocate a monotonic `session_id` from NVS on boot
(`cvp_session_next_id`). Receivers reject non-increasing sessions and stale
sequences. See comments in `common/replay.h` for guarantees and limitations.
