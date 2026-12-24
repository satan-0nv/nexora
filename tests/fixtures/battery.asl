/*
 * A laptop battery for the virtual machine of boot_vm.sh: 57 % and charging, on
 * mains. QEMU has no battery of its own, so Linux gets this one the way it gets
 * the real ones: from the tables of the motherboard.
 */
DefinitionBlock ("", "SSDT", 2, "NEXORA", "TESTBAT", 0x00000001)
{
    Scope (\_SB)
    {
        Device (NXAC)
        {
            Name (_HID, "ACPI0003")
            Name (_PCL, Package () { \_SB })
            Method (_STA) { Return (0x0F) }
            Method (_PSR) { Return (One) }
        }
        Device (BAT0)
        {
            Name (_HID, EisaId ("PNP0C0A"))
            Name (_UID, Zero)
            Name (_PCL, Package () { \_SB })
            Method (_STA) { Return (0x1F) }
            // mA, then: designed for, holds now, rechargeable, mV, warning, low, steps, names
            Method (_BIF) { Return (Package () { One, 5000, 4600, One, 11400, 460, 230, 10, 10, "NX-57", "0001", "LION", "NEXORA" }) }
            // charging, mA, left, mV
            Method (_BST) { Return (Package () { 0x02, 1500, 2622, 11400 }) }
        }
    }
}
