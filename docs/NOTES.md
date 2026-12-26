# Notes

What was measured on one MacBookPro16,1 (i9-9880H, Radeon Pro 5500M, UHD 630, Windows 11) in December
2026, and why the loader does what it does. Other Macs may differ.

## The gmux

The T2 gmux is a mailbox in memory at 0xfe0b0200 (from the ACPI tables of this model): data at 0x00,
port number at 0x0e, command at 0x0f. Register names and values are from Linux's `apple-gmux`.

| Port | Read in a start on AMD | Meaning |
|---|---|---|
| Version | 5.0.0 | |
| Display (0x10) | 5 | Odd: the panel is on AMD. 4: on Intel. Write 3 for AMD, 2 for Intel |
| Discrete power (0x50) | 3 | The value that Linux writes to turn the AMD GPU on |
| Brightness (0x74) | 29490 of 65535 | 45%; Windows showed 50%, the firmware scales 0-100 to 0-90 |
| DDC (0x28), external (0x40) | 0, 1 | Not known on T2 |

Reading a port also writes: its number and a read command. The firmware uses the same mailbox when
Windows changes the brightness in a start on AMD, and the two cannot lock each other out. So do not
change the brightness while something else reads the gmux.

## Why the Intel driver sees no panel

The firmware turns the Intel GPU off unless the operating system says that it is macOS (`set_os`).
With that solved, the driver still offered only an HDMI connector:

| What | Value | Meaning |
|---|---|---|
| OpRegion | 2.0, valid | The firmware does talk to the Intel driver |
| VBT in it, and pointer to one outside | All zero | **The firmware describes no panel** |
| `DDI_BUF_CTL_A` 0x64000 | 0x81 | A panel is wired to port A, set up for 2 lanes |
| `SDEISR` 0xc4000 | 0x01000000 | Port A reports a panel, even while the mux is on AMD |
| `PP_ON/OFF_DELAYS` | 0x007d0834, 0x02e409c4 | Panel power: 12.5, 210, 74 and 250 ms |
| `BLC_PWM_*` | 0 | The backlight is not on the Intel GPU; the gmux drives it |

`loader/panel/make_vbt.c` makes a VBT for this panel from the one of a System76 laptop with the same
kind of processor. The panel needs 3072x1920 at 60 Hz, 373.51 MHz: 9.0 Gbit/s, so 4 lanes at
5.4 Gbit/s. 2 lanes carry only 8.6, so the loader also sets bit 4 of `DDI_BUF_CTL_A`.

## Why the Intel driver failed with the panel on it (code 43)

A graphics boot trace (`app/etldump.c` reads it) showed that the driver starts without an error and
reports the built-in panel. Windows then stops the adapter at once: `DpiFdoStartAdapterFailed`,
`StartAdapter_DpiFdoEnumChildDevicesFailed`, 0xC00000BB.

Windows takes a built-in panel only from the start-up GPU, or if it knows of a mux between the GPUs.
The start-up GPU is the one whose PCI memory holds the boot picture, and that was AMD.

So the loader puts a boot picture of 3072 x 1920 in the memory that the firmware reserves for the Intel
GPU, makes it visible at the GPU's aperture, and answers for the firmware when Windows' boot programs ask
where the picture is (GOP). With that Windows accepts the panel and the driver lights it.

## Order of steps

`gpuselect-intel.efi`, before it starts Windows:

1. `set_os`, then load `bootmgfw.efi` from its own partition or, if it is not there, from another one.
   If the loader lies next to Windows it does not move the panel.
2. Fill in the VBT if the GPU is that of this model and the VBT is blank. Save `GPUREPORT.BIN`.
3. Port A to 4 lanes. Prepare the boot picture and try it out.
4. Move DDC and display to Intel, and check it. If it did not work, tell the gmux to go back.
5. Offer Windows the new picture, add the ACPI table, save the report again, start Windows.

If step 3 fails, the panel stays on AMD and Windows starts as usual. If Windows does not start, the
picture and the ACPI tables are put back.

The loader does not use `BootNext`: Linux users report that writing firmware variables during boot
freezes this model.

`gpuselect.efi` leaves the panel on AMD, and `gpuselect-lanes.efi` only sets the lanes too. Both were
steps on the way and are useful to find an error.

## Sleep and brightness

During sleep the gmux goes back to AMD, and port A goes back to 2 lanes. So the screen stayed black
after waking, although Windows ran.

`loader/acpi/panel.asl` is added to the firmware's tables in memory. The loader renames the firmware's
method `_WAK` to `XWAK` (one byte); the new `_WAK` calls it, and puts the panel, the lanes and the last
brightness back before and after. After hibernation it does nothing.

In a start on Intel, Windows gives the brightness to the Intel driver, but the backlight hangs on the
gmux. The table has a `PNP0C14` device, so Windows' own ACPI-WMI driver makes it available to
programs. `panelwatch.exe` hears every change of the brightness (power setting
`aded5e82-b909-4619-9949-f5d71dac0bcb`) and passes it on. Windows lets only administrators use the
device. The table never goes below 2%.

If anything about the firmware's tables is not as expected, the loader leaves them alone, and Windows
starts without brightness keys and without a repair at waking. `AcpiResult` in the report says why
(`loader/acpi.h`). `test_loader.exe` takes a real DSDT as second argument, to try it beforehand.

## Battery

| On battery, 20% brightness, almost no work | Whole Mac |
|---|---|
| Start on Intel, AMD kept awake by reading its sensors | 21.9 W |
| Start on Intel, AMD asleep (D3) | 17.9 W |
| Start on AMD | 17 W |

One comparison of about a minute each. The AMD GPU sleeps by itself in a start on Intel, which saves
about 4 W, but the start on Intel uses about as much more elsewhere. Where is not known. Video has not
been compared.

Programs that read the AMD chip's power or temperature through AMD's library wake it for about
5 seconds. So a monitor can report 7 W for a chip that would sleep without it.
`batterylog.ps1` does not wake it, unless you ask for `-AmdWatts`.

## Turning the AMD GPU off

Not done. The firmware's own methods bring the PCIe link down and up again (`PWRD` in the table of the
AMD GPU) but never write gmux port 0x50, and they do not restore the GPU's PCI settings. A driver would
have to do both.

## The driver in `driver/`

`gmuxro` only reads the gmux and has run once on the Mac. `gmuxctl` was meant to do what the ACPI table
does now, and was never installed. Both need Windows test mode, in which Windows also loads other drivers
that Microsoft has not signed, and which games with an anti-cheat may refuse. If you still want to work on it:
`build.ps1`, `driver\sign.ps1`, `driver\install.ps1`, and `driver\undo.ps1` to go back.
If Windows does not start with it, run `bcdedit /set {default} testsigning off` in the recovery
screen's command prompt.

## Known limits

- The loader's check of the model is the ID of the Intel GPU. It does not read the model name.
- After hibernation the loader may be missing, while Windows expects the Intel GPU.
- Safe Mode has no picture in a start on Intel. The loader does not turn the panel on, only the Intel driver
  does, and Safe Mode does not load it.
- A macOS upgrade can reset the default that was chosen with Control in Apple's menu.
- The Windows installer fails if there are two partitions of the type "EFI system"
  ([t2linux](https://wiki.t2linux.org/guides/windows)). Disk Utility's "MS-DOS (FAT)" makes an ordinary one.
