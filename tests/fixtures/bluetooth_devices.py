"""Bluetooth devices that only exist in this computer: the kernel sees a real
adapter, and around it a mouse, a keyboard and a sensor that ask for a code.

    bluetooth_devices.py FOLDER

What a device shows is written in FOLDER/NAME.shown. What a person would type on
it is read from FOLDER/NAME.typed.
"""
import asyncio
import sys
from pathlib import Path

from bumble import hci
from bumble.controller import Controller
from bumble.core import AdvertisingData, PhysicalTransport
from bumble.device import Device, DeviceConfiguration
from bumble.host import Host
from bumble.link import LocalLink
from bumble.pairing import PairingConfig, PairingDelegate
from bumble.profiles.battery_service import BatteryService
from bumble.transport import open_transport
from bumble.transport.common import AsyncPipeSink

can = PairingDelegate.IoCapability
# Name, address, look (an official number), what it can do, battery.
DEVICES = (
    ("Souris NEXORA", "F0:F1:F2:F3:F4:01", 0x03C2, can.DISPLAY_OUTPUT_AND_YES_NO_INPUT, 87),
    ("Clavier NEXORA", "F0:F1:F2:F3:F4:02", 0x03C1, can.KEYBOARD_INPUT_ONLY, 42),
    ("Capteur NEXORA", "F0:F1:F2:F3:F4:03", 0x0540, can.DISPLAY_OUTPUT_ONLY, 63),
)


class Radio(LocalLink):
    """The kernel connects with the public address of its adapter, where Bumble
    expects a random one: without this, nothing that the PC says would arrive."""

    def send_acl_data(self, sender_controller, destination_address, transport, data):
        connection = sender_controller.le_connections.get(destination_address)
        receiver = self.find_le_controller(destination_address)
        if transport != PhysicalTransport.LE or connection is None or receiver is None:
            super().send_acl_data(sender_controller, destination_address, transport, data)
        else:
            asyncio.get_running_loop().call_soon(receiver.on_link_acl_data, connection.self_address, transport, data)


class Person(PairingDelegate):
    """Somebody who looks at the device, and types on it."""

    def __init__(self, folder, name, capability):
        super().__init__(io_capability=capability)
        self.shown = folder / f"{name}.shown"
        self.typed = folder / f"{name}.typed"

    async def compare_numbers(self, number, digits):
        self.shown.write_text(f"{number:06}")
        return True

    async def display_number(self, number, digits):
        self.shown.write_text(f"{number:06}")

    async def get_number(self):
        for _ in range(300):
            if self.typed.exists():
                number = int(self.typed.read_text())
                self.typed.unlink()
                return number
            await asyncio.sleep(0.1)
        return None


async def make(link, folder):
    devices = []
    for name, address, look, capability, level in DEVICES:
        controller = Controller(name, link=link)
        config = DeviceConfiguration(name=name, address=hci.Address(address))
        config.advertising_data = bytes(AdvertisingData([
            (AdvertisingData.FLAGS, bytes([0x06])),
            (AdvertisingData.COMPLETE_LOCAL_NAME, name.encode()),
            (AdvertisingData.APPEARANCE, look.to_bytes(2, "little")),
        ]))
        device = Device(config=config, host=Host(controller, AsyncPipeSink(controller)))
        device.add_service(BatteryService(lambda _, level=level: level))
        person = Person(folder, name, capability)
        device.pairing_config_factory = lambda _, person=person: PairingConfig(sc=True, mitm=True, bonding=True, delegate=person)
        await device.power_on()
        await device.start_advertising(auto_restart=True)
        devices.append(device)
    return devices


async def main():
    folder = Path(sys.argv[1])
    folder.mkdir(parents=True, exist_ok=True)
    link = Radio()
    async with await open_transport("vhci") as transport:
        # The adapter of the PC: everything the kernel says to it stays in here.
        adapter = Controller("PC", host_source=transport.source, host_sink=transport.sink, link=link, public_address="E0:E1:E2:E3:E4:E5")
        # Bumble's adapter says that it knows private addresses, then answers like an
        # adapter that does not: the kernel would wait 20 seconds at every connection.
        adapter.le_features &= ~(hci.LeFeatureMask.LL_PRIVACY | hci.LeFeatureMask.LE_EXTENDED_ADVERTISING | hci.LeFeatureMask.LE_PERIODIC_ADVERTISING)
        devices = await make(link, folder)
        print("ready", adapter.name, len(devices), flush=True)
        await transport.source.wait_for_termination()


if __name__ == "__main__":
    asyncio.run(main())
