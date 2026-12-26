# gmux-win

Run the built-in screen of a **MacBookPro16,1** (16-inch, 2019, T2) on its Intel GPU in Windows,
while the AMD GPU stays there for games.

It is a small EFI loader that you pick in Apple's Option boot menu. It makes the Intel GPU visible,
gives it the screen, and starts Windows. No kernel driver, no Windows test mode, no OpenCore. Nothing
is changed for good: a normal start is on AMD as before.

> **Experimental.** It has run on one Mac only. The screen can stay black, and you do this at your own
> risk. Have a backup. How to get back is under [If the screen stays black](#if-the-screen-stays-black).

## What works

| On a start on Intel | State |
|---|---|
| Built-in screen at 3072x1920, 60 Hz | Works |
| Changing the resolution | Works; six sizes from 2560x1600 to 1024x768 were tried. 60 Hz only |
| Video, scrolling, a game that runs on AMD | Works |
| Brightness keys | Work, with `panelwatch.exe` |
| Sleep and wake | Works; 7 sleeps in one start, the longest about 1 hour 40 minutes |
| AMD GPU goes to sleep by itself when nothing uses it | Works |
| Closing the lid | Not tested |
| Hibernation | Worked 4 out of 4 times, each time through the loader again; see [Before you start](#before-you-start) |
| **Safe Mode** | **No picture. Use a start on AMD, see [Safe Mode](#safe-mode)** |
| External screens (they are wired to AMD) | Not tested |
| Longer battery life | Not shown: at rest a start on Intel used about as much as a start on AMD |
| Changing the GPU without a restart | Not possible |

## Which Macs

Only the MacBookPro16,1 with Windows 11. The loader compares the ID of the Intel GPU (8086:3E9B,
subsystem 106B:019C) and leaves the screen alone if it is another one. Whether another model has the
same ID is not known, so please do not try it elsewhere: the panel description inside is made for this
screen. The setup program and the setup scripts also check the model name.

Tested with the Radeon Pro 5500M, Intel driver 31.0.101.2141 and AMD driver 24.10.1. AMD 26.12.1 works in
first starts too; sleep and games are not tested with it yet.

## The easy way: the setup program

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/setup-dark.png">
  <img src="docs/setup-light.png" width="700" alt="First page of the setup program, with its nine steps in a list on the left">
</picture>

Download `gmux-win-setup.exe` from [Releases](../../releases). It guides you through everything: it checks
the Mac, helps you to make the partition or to use a USB stick, waits for the Intel driver, and moves the
screen only when the driver works. Unless you confirm that you can see the screen, it restarts the Mac
after five minutes. You can go back to look at finished steps, and it can remove everything again. You
need no other tools.

On the author's Mac, which was set up by hand before, the program ran without a problem. **A complete
first setup with it has only been tested with a pretend Mac so far.**

It is not signed, so Windows warns about an unknown publisher. If you do not want to trust a file from
the internet with administrator rights, build it yourself (below).

## Before you start

- In macOS Recovery, Startup Security Utility: "No Security", and for a USB stick also "Allow booting
  from external or removable media". The loader is not signed by Apple or Microsoft. **This lowers the
  protection of the whole Mac.**
- Turn off Fast Startup and automatic hibernation; the setup program offers it. If the Mac hibernates in
  a start on Intel, pick "EFI Boot" again when you turn it on; that worked all 4 times on the author's Mac.
  Without the loader, Windows would still expect the Intel GPU. That is not tested, and you could lose
  unsaved work.

## Build

You need Visual Studio Build Tools (C++, x64) and the Windows Driver Kit, which has Microsoft's ACPI
compiler. The kit is used only to build. The order matters: the setup program contains the results of the
other two.

```powershell
powershell -ExecutionPolicy Bypass -File .\loader\build.ps1
powershell -ExecutionPolicy Bypass -File .\build.ps1
powershell -ExecutionPolicy Bypass -File .\setup\build.ps1
```

All three run their tests against a simulated Mac and install nothing. The results are in `out`. For work on
the setup program there is also `gmux-win-setup-preview.exe`: the same pages with a pretend Mac. It changes
nothing and needs no administrator rights.

## By hand

There are two loaders. **Start with `gpuselect.efi`.** It makes the Intel GPU visible and leaves the screen
on AMD, so that you can install the Intel driver. With `gpuselect-intel.efi` and no driver the screen
stays black.

1. Make a place for the loader. Either a USB stick, formatted as FAT32, or a partition: in macOS Disk
   Utility add one of 500 MB with the name `GPUINTEL` and the format "MS-DOS (FAT)".
2. Copy the first loader there, in an administrator PowerShell. For a stick add `-Drive E`:

```powershell
powershell -ExecutionPolicy Bypass -File .\intelpart.ps1 on -Screen amd
```

3. Restart, hold Option, and pick "EFI Boot". **Do not hold Control while you pick**: that makes the
   choice permanent.
4. Install the [Intel driver](https://www.intel.com/content/www/us/en/download/776137/intel-7th-10th-gen-processor-graphics-windows.html),
   and look in Device Manager whether the Intel GPU works without an error.
5. Copy the second loader, and prepare a restart in case the screen stays black:

```powershell
powershell -ExecutionPolicy Bypass -File .\inteltest.ps1 arm -Seconds 300
powershell -ExecutionPolicy Bypass -File .\intelpart.ps1 on
```

6. Restart and pick "EFI Boot" again. The screen is dark until the sign-in screen; the Windows logo is
   not seen. If you can see it, stop the restart with `shutdown /a`.
7. For the brightness keys:

```powershell
powershell -ExecutionPolicy Bypass -File .\panelsetup.ps1 on
```

That copies two programs to `C:\Program Files\gmux-win` and makes a task that starts `panelwatch.exe`
at sign-in. In a start on AMD the program ends by itself. `out\panel.exe status` shows who has the
screen.

## If the screen stays black

Wait five minutes, then hold the power button for 10 seconds, take the stick out, and turn the Mac on
without holding a key. It starts on AMD. If you made the loader the default with Control, hold Option
and pick Windows.

`inteltest.ps1 disarm` removes what `arm` has prepared. `sleeptest.ps1` tries one sleep and restarts the
Mac if nobody can see the screen afterwards.

## Safe Mode

In a start on Intel, Safe Mode has no picture: only the Intel driver turns the panel on, and Safe Mode does
not load it. Hold Option at power-on and pick Windows, so that you are on AMD.

We expect the same in Windows' recovery screen, after the Intel driver was removed, and in parts of a big
Windows update. That is not tested, so better do these in a start on AMD too.

## Updating the AMD driver

gmux-win does not need a newer AMD driver. If you want one, look at
[Project Falcon](https://github.com/icywire/project-falcon): it adapts AMD's current drivers to Macs with
Navi, Polaris or Vega cards. With two of its files (the `.inf` and `amdgcf.dat`) in AMD's own package, AMD
26.12.1 (32.0.21045.35002) runs on the author's Mac, and both GPUs work in a start on Intel.

- Do it in a start on AMD, because it goes through Safe Mode.
- Remove only the old AMD driver. The Intel driver has to stay, or a start on Intel stays black.
- Project Falcon's install script adds the project's own certificate to the root certificates that Windows
  trusts. We did not use the script: we installed the driver in Device Manager ("Have Disk"), with driver
  signature enforcement turned off for that one start.

## Remove it

"Remove everything" in the setup program, or by hand (for a stick with `-Drive E`):

```powershell
powershell -ExecutionPolicy Bypass -File .\panelsetup.ps1 off
powershell -ExecutionPolicy Bypass -File .\intelpart.ps1 off
```

Then delete the partition `GPUINTEL` in Disk Utility.

## Tell us how it went

Please open an issue with the "Test report" form, also if everything worked. Most useful now: the lid,
external screens, other AMD GPUs of this model, and battery life with video.

## How it works

1. It tells the firmware that macOS is starting, as Linux does, so the Intel GPU stays on.
2. It fills in the panel description (VBT) that the firmware leaves blank for the Intel driver.
3. It gives the port of the panel 4 lanes, puts a boot picture in the Intel GPU's memory, and moves the
   panel with the gmux. Windows accepts a built-in screen only on the GPU that has the boot picture.
4. It adds an ACPI table for this one start. The table moves the panel back to Intel after sleep, and
   gives `panelwatch.exe` a way to set the brightness.

All of this is in memory, and gone after a restart. The loader writes no firmware variables. It saves
one file next to itself, `GPUREPORT.BIN`, with the state of the graphics hardware.
[docs/NOTES.md](docs/NOTES.md) has the measurements and the details.

| Path | What it is |
|---|---|
| `setup/` | The setup program (C#, compiled with the compiler that is part of Windows) |
| `loader/` | The EFI loader, its ACPI table and their tests |
| `app/` | `panel.exe`, `panelwatch.exe`, and small programs that show the state |
| `panelsetup.ps1`, `intelpart.ps1` | Set up the brightness keys and the partition |
| `inteltest.ps1`, `sleeptest.ps1`, `batterylog.ps1` | For testing |
| `amdsleep.ps1` | Turns AMD's `EnableUlps` on or off; no effect was shown, not needed |
| `driver/` | An older idea, a kernel driver for test mode. **Not needed.** `gmuxctl` never ran on a real Mac |

## License

GPL-2.0-only, see [LICENSE](LICENSE). No warranty.

- The registers of the gmux and the order of the steps come from Linux's
  [apple-gmux](https://github.com/torvalds/linux/blob/master/drivers/platform/x86/apple-gmux.c), and the
  call to Apple's firmware from its
  [EFI stub](https://github.com/torvalds/linux/blob/master/drivers/firmware/efi/libstub/x86-stub.c).
  Both are GPL-2.0-only.
- `loader/panel/addw1.vbt` is the VBT of a System76 laptop from
  [coreboot](https://github.com/coreboot/coreboot/tree/main/src/mainboard/system76/addw1/variants/addw1).
  It carries an Intel copyright line and is not covered by this license. coreboot's
  [README](https://github.com/coreboot/coreboot/blob/main/README.md) treats such files as configuration
  data in the public domain.

Not connected with Apple, AMD, Intel or Microsoft.

## Acknowledgements

This project would not exist without the work of these people and projects. Thank you!

- **[apple-gmux](https://github.com/torvalds/linux/blob/master/drivers/platform/x86/apple-gmux.c) in Linux**:
  Seth Forshee (Canonical), Andreas Heider, Lukas Wunner and Orlando Chamberlain. What we know about the
  gmux and its registers comes from this driver. Orlando Chamberlain added the support for T2 Macs.
- **Apple's `set_os` call**, which keeps the Intel GPU visible: Andreas Heider, who discovered it according
  to [apple_set_os.efi](https://github.com/0xbb/apple_set_os.efi), and Aditya Garg, who brought it to
  Linux's [EFI stub](https://github.com/torvalds/linux/blob/master/drivers/firmware/efi/libstub/x86-stub.c)
  for Intel Macs with two GPUs.
- **[t2linux](https://t2linux.org/)**: the [wiki](https://wiki.t2linux.org/) about these Macs, and the
  [patches](https://github.com/t2linux/linux-t2-patches). Orlando Chamberlain's 4 lane patch for the
  MacBookPro15,1 showed us what this panel needs too.
- **[System76](https://system76.com/) and [coreboot](https://www.coreboot.org/)**: Tim Crawford added the
  Adder Workstation, whose VBT was the starting point for our panel description.
- **[i915](https://github.com/torvalds/linux/tree/master/drivers/gpu/drm/i915)**, Linux's Intel graphics
  driver, by Intel and many others: the names of the display registers and the layout of the VBT.

Thanks also to [icywire](https://github.com/icywire) for
**[Project Falcon](https://github.com/icywire/project-falcon)**, which brought a current AMD driver to this Mac.

They did not take part in this project and are not responsible for it.
