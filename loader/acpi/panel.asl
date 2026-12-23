/*
 * What the firmware lacks while the built-in panel runs on Intel. The loader adds this table
 * to the ACPI tables in memory, for that one start of Windows: see ../acpi.c.
 *
 * _WAK    Windows calls it first at every wake from sleep. The firmware's own _WAK, which
 *         the loader renamed to XWAK, still runs; around it, the panel goes back to Intel.
 * GMXW    A device for Windows' own ACPI-WMI driver. Through it, an ordinary program can set
 *         the brightness (method 1) and read what happened at the last wake (method 2).
 *
 * The addresses are those of the MacBookPro16,1; the loader checks that it is one. In the
 * old ASL syntax, because Microsoft's compiler knows no other.
 */
DefinitionBlock("panel.aml", "SSDT", 0x02, "GMUXWN", "IntelPnl", 0x00000001)
{
    External(\XWAK, MethodObj)

    Scope(\_SB)
    {
        Device(GMXW)
        {
            Name(_HID, EISAID("PNP0C14"))
            Name(_UID, "GMUX")

            /* {5d9c1a52-7e0f-4b6b-8c7e-9f3a2b61d04e}, handled by WMGM, one instance, methods */
            Name(_WDG, Buffer(20)
            {
                0x52, 0x1a, 0x9c, 0x5d, 0x0f, 0x7e, 0x6b, 0x4b,
                0x8c, 0x7e, 0x9f, 0x3a, 0x2b, 0x61, 0xd0, 0x4e,
                0x47, 0x4d, 0x01, 0x02
            })

            /* The answer of method 2, struct PANEL_STATUS in inc/panel_wmi.h. */
            Name(STAT, Buffer(60) { 0x01 })
            CreateDWordField(STAT, 0x04, SWAK)      /* wakes so far */
            CreateDWordField(STAT, 0x08, SDA0)      /* display port at the wake ... */
            CreateDWordField(STAT, 0x0c, SDA1)      /* ... after the repair */
            CreateDWordField(STAT, 0x10, SDB0)      /* the same, after the firmware's _WAK */
            CreateDWordField(STAT, 0x14, SDB1)
            CreateDWordField(STAT, 0x18, SCMD)      /* Intel GPU at the wake: PCI command, ... */
            CreateDWordField(STAT, 0x1c, SBAR)      /* ... memory address, ... */
            CreateDWordField(STAT, 0x20, SDD0)      /* ... port A, ... */
            CreateDWordField(STAT, 0x24, SDD1)      /* ... port A after the repair */
            CreateDWordField(STAT, 0x28, SDIS)      /* now: display port, */
            CreateDWordField(STAT, 0x2c, SDDI)      /* port A, */
            CreateDWordField(STAT, 0x30, SPPS)      /* panel power, */
            CreateDWordField(STAT, 0x34, STRN)      /* eDP transcoder */
            CreateDWordField(STAT, 0x38, SBRI)      /* last brightness asked for, 0: none */

            Name(BOOT, Zero)                        /* the GPU's memory address at the start */
            Mutex(GLCK, 0x00)

            /* The gmux mailbox: inc/gmux_protocol.h */
            OperationRegion(MBOX, SystemMemory, 0xfe0b0200, 0x10)
            Field(MBOX, ByteAcc, NoLock, Preserve)
            {
                DAT0, 8,
                DAT1, 8,
                DAT2, 8,
                DAT3, 8,
                Offset(0x0e),
                PORT, 8,
                CMND, 8
            }

            /* PCI settings of the Intel GPU, device 0:2.0 */
            OperationRegion(IPCI, SystemMemory, 0xe0010000, 0x40)
            Field(IPCI, DWordAcc, NoLock, Preserve)
            {
                VDID, 32,
                Offset(0x10),
                BARL, 32,
                BARH, 32
            }
            Field(IPCI, WordAcc, NoLock, Preserve)
            {
                Offset(0x04),
                PCMD, 16
            }

            Method(_INI, 0, NotSerialized)
            {
                If(LAnd(LEqual(VDID, 0x3e9b8086), LEqual(BARH, Zero)))
                {
                    Store(And(BARL, 0xfffffff0), BOOT)
                }
            }

            /* 1 when the mailbox is free, 0 if it stays busy (or is absent). */
            Method(IDLE, 0, NotSerialized)
            {
                Store(Zero, Local0)
                While(LLess(Local0, 60))
                {
                    If(LEqual(CMND, Zero))
                    {
                        Return(One)
                    }
                    If(LLess(Local0, 40))
                    {
                        Stall(10)
                    }
                    Else
                    {
                        Sleep(1)
                    }
                    Increment(Local0)
                }
                Return(Zero)
            }

            /* Read a port: 0 to 0xff, or 0x100 if the gmux does not answer. */
            Method(GGET, 1, NotSerialized)
            {
                If(LNot(IDLE()))
                {
                    Return(0x0100)
                }
                Store(Arg0, PORT)
                Store(0x01, CMND)
                If(LNot(IDLE()))
                {
                    Return(0x0100)
                }
                Store(DAT0, Local0)
                Return(Local0)
            }

            /* Write one byte to a port. */
            Method(GSET, 2, NotSerialized)
            {
                If(LNot(IDLE()))
                {
                    Return(Zero)
                }
                Store(Arg1, DAT0)
                Store(Arg0, PORT)
                Store(0x41, CMND)
                Return(IDLE())
            }

            /* Write SBRI to the brightness port. */
            Method(BSET, 0, NotSerialized)
            {
                If(LNot(IDLE()))
                {
                    Return(Zero)
                }
                Store(Zero, DAT0)
                Store(Zero, DAT1)
                Store(And(ShiftRight(SBRI, 8), 0xff), DAT2)
                Store(And(SBRI, 0xff), DAT3)
                Store(0x74, PORT)
                Store(0x44, CMND)
                Return(IDLE())
            }

            /* Give the panel to Intel if it is on AMD (odd port value). Returns what it was. */
            Method(MOVE, 0, NotSerialized)
            {
                Store(GGET(0x10), Local0)
                If(And(Local0, One))
                {
                    If(GSET(0x28, 0x01))
                    {
                        GSET(0x10, 0x02)
                    }
                }
                Return(Local0)
            }

            /* Read and write a register of the Intel GPU: address in Arg0. */
            Method(IGET, 1, Serialized)
            {
                OperationRegion(IREG, SystemMemory, Arg0, 0x04)
                Field(IREG, DWordAcc, NoLock, Preserve)
                {
                    IVAL, 32
                }
                Store(IVAL, Local0)
                Return(Local0)
            }
            Method(ISET, 2, Serialized)
            {
                OperationRegion(IREG, SystemMemory, Arg0, 0x04)
                Field(IREG, DWordAcc, NoLock, Preserve)
                {
                    IVAL, 32
                }
                Store(Arg1, IVAL)
            }

            /* The panel needs 4 lanes, and sleep may reset port A to 2 (see ../lanes.c). No
             * driver uses the GPU yet, and its memory may still be switched off, so it is
             * switched on for a moment and then left as it was found. */
            Method(LANE, 0, NotSerialized)
            {
                Store(PCMD, Local0)
                Store(BARL, Local1)
                Store(Local0, SCMD)
                Store(Local1, SBAR)
                If(LOr(LEqual(BOOT, Zero), LOr(LNot(LEqual(VDID, 0x3e9b8086)), LNot(LEqual(BARH, Zero)))))
                {
                    Return(Zero)
                }
                If(LNot(LEqual(And(Local1, 0xfffffff0), BOOT)))
                {
                    If(And(Local1, 0xfffffff0))
                    {
                        Return(Zero)
                    }
                    Store(BOOT, BARL)
                }
                Store(Or(Local0, 0x02), PCMD)
                Store(Add(BOOT, 0x00064000), Local2)
                Store(IGET(Local2), Local3)
                Store(Local3, SDD0)
                /* Not while the port is on (bit 31), and not if it has 4 lanes already. */
                If(LEqual(And(Local3, 0x80000010), Zero))
                {
                    ISET(Local2, Or(Local3, 0x10))
                }
                Store(IGET(Local2), SDD1)
                Store(Local0, PCMD)
                Store(Local1, BARL)
                Return(One)
            }

            /* Before and after the firmware's own _WAK. */
            Method(WAKA, 0, NotSerialized)
            {
                Acquire(GLCK, 0xffff)
                Increment(SWAK)
                Store(MOVE(), SDA0)
                Store(GGET(0x10), SDA1)
                LANE()
                Release(GLCK)
            }
            Method(WAKB, 0, NotSerialized)
            {
                Acquire(GLCK, 0xffff)
                Store(MOVE(), SDB0)
                Store(GGET(0x10), SDB1)
                If(SBRI)
                {
                    BSET()
                }
                Release(GLCK)
            }

            /* Arg0 instance, Arg1 method, Arg2 input */
            Method(WMGM, 3, Serialized)
            {
                If(LEqual(Arg1, 0x01))
                {
                    If(LLess(SizeOf(Arg2), 0x04))
                    {
                        Return(Zero)
                    }
                    CreateDWordField(Arg2, Zero, WANT)
                    Store(WANT, Local0)
                    /* Never dark, and never more than the gmux's maximum. */
                    If(LLess(Local0, 0x051e))
                    {
                        Store(0x051e, Local0)
                    }
                    If(LGreater(Local0, 0xffff))
                    {
                        Store(0xffff, Local0)
                    }
                    Acquire(GLCK, 0xffff)
                    Store(Local0, SBRI)
                    Store(BSET(), Local1)
                    Release(GLCK)
                    Return(Local1)
                }
                If(LEqual(Arg1, 0x02))
                {
                    Acquire(GLCK, 0xffff)
                    Store(GGET(0x10), SDIS)
                    Store(Ones, SDDI)
                    Store(Ones, SPPS)
                    Store(Ones, STRN)
                    If(LAnd(BOOT, LAnd(LEqual(And(BARL, 0xfffffff0), BOOT), And(PCMD, 0x02))))
                    {
                        Store(IGET(Add(BOOT, 0x00064000)), SDDI)
                        Store(IGET(Add(BOOT, 0x000c7200)), SPPS)
                        Store(IGET(Add(BOOT, 0x0006f400)), STRN)
                    }
                    Release(GLCK)
                    Return(STAT)
                }
                Return(Zero)
            }
        }
    }

    Method(\_WAK, 1, NotSerialized)
    {
        If(LEqual(Arg0, 0x03))
        {
            \_SB.GMXW.WAKA()
        }
        Store(\XWAK(Arg0), Local0)
        If(LEqual(Arg0, 0x03))
        {
            \_SB.GMXW.WAKB()
        }
        Return(Local0)
    }
}
