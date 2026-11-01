# Progress log

## 2026-11-01

- Cloned and read TGP482/XboxXBE-Recomp `f7b13fd`, TGP482/BLACK-XBERecomp `10b8464`, sp00nznet/xboxrecomp `f0f8a46`, apexJCL/blinx2-recomp `f29d16f`, Cxbx-Reloaded/XbSymbolDatabase `20eced5`.
- Built the TGP SDK's `xbe_recomp` and `xbe_symbols` on Linux with clang (Zydis v4.1.1, toml++ v3.4.0). Builds cleanly. **Verified.**
- Wrote framework-comparison.md and feasibility.md. Recommendation: TGP SDK primary, xboxrecomp fallback.
- Building XbSymbolDatabase was blocked by this environment's permission policy; needs your OK.
- Game files not in the workspace; asked for their location.

Milestone level: **none** (no XBE yet).
