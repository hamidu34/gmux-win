---
name: Test report
about: How a start on Intel went on your MacBookPro16,1
title: "Test: "
---

**Do not post serial numbers, names, or photos that show private things.**

- Model (must be MacBookPro16,1) and AMD GPU (5300M or 5500M):
- Windows version, Intel driver version, AMD driver version:
- Started from: USB stick / internal partition

| | Works, fails or not tried |
|---|---|
| Built-in screen | |
| Brightness keys | |
| Sleep, and for how long | |
| Closing the lid | |
| External screen | |
| A game, and on which GPU it ran | |

What happened, in order:

The report from the setup program ("Copy the report"). Without it: the output of `out\gpuinfo.exe`, and of
`out\panel.exe status` as administrator:

```

```

If something failed, you can attach `GPUREPORT.BIN` from the loader's partition or stick (put it in a
.zip). It holds the PCI settings, display registers, and panel description of the Intel GPU and the
state of the gmux.
