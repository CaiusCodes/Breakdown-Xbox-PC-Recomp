# Known issues

Split into upstream toolkit gaps and Breakdown-specific problems.

## Upstream (TGP SDK)

- XDK signatures and layouts only for builds 4831 and 5849. Other builds need a new set.
- x87 modelled with 64-bit doubles, not 80-bit extended precision.
- D3D12 only on Windows; no pushbuffer executor for titles that bypass the D3D8 API.
- Movie playback HLE covers Bink only.

## Breakdown-specific

- None yet (no binary inspected).
