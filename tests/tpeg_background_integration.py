import argparse
import asyncio
import json
import os
import subprocess
import tempfile
from pathlib import Path

from dbus_next.aio import MessageBus
from tools import dabctl


def crc(data):
    value = 65535
    for byte in data:
        value ^= byte << 8
        for _ in range(8):
            value = (((value << 1) ^ 0x1021) if value & 0x8000 else value << 1) & 65535
    return (value ^ 65535).to_bytes(2, 'big')


def fig(kind, data):
    return bytes([(kind << 5) | len(data)]) + bytes(data)


def fib(data):
    assert len(data) <= 30
    data += bytes([255]) * (30 - len(data))
    return data + crc(data)


def configuration(spi):
    frames = [
        fig(0, [0, 0x10, 0xBC, 0, 0]) + fig(0, [9, 0, 0xE0, 1]),
        fig(0, [1, 40, 0, 0x84, 96, 44, 96, 0x84, 96, 121, 0, 0x84, 96, 125, 96, 0x84, 96]),
        fig(0, [2, 0xD2, 0x10, 1, 63, 42, 0xD2, 0x20, 1, 63, 46]),
        fig(1, [1, 0xD2, 0x10] + list(b'Dlf'.ljust(16, b'\0')) + [0xE0, 0]),
        fig(1, [1, 0xD2, 0x20] + list(b'Dlf Kultur'.ljust(16, b'\0')) + [0xE0, 0]),
        fig(0, [0x22, 0xE0, 0xD2, 0, 1, 1, 0xC4, 0x8E]),
        fig(0, [3, 0x12, 0x30, 5, 120, 20]) + fig(0, [14, 121, 125]),
        fig(0, [0x2D, 0xE0, 0xD2, 0, 1, 1, 0, 0x80]),
    ]
    if spi:
        frames += [
            fig(0, [0x22, 0xE0, 0xD2, 0, 2, 1, 0xC4, 0x92]),
            fig(0, [3, 0x12, 0x40, 60, 124, 21]),
            fig(0, [0x2D, 0xE0, 0xD2, 0, 2, 1, 0, 0xE0]),
        ]
    return b''.join(map(fib, frames + [b''] * (12 - len(frames))))


exp = [0] * 510
log = [0] * 256
value = 1
for index in range(255):
    exp[index] = value
    log[value] = index
    value <<= 1
    if value & 256:
        value ^= 0x11D
exp[255:] = exp[:255]


def multiply(a, b):
    return exp[log[a] + log[b]] if a and b else 0


generator = [1]
for root in range(16):
    result = [0] * (len(generator) + 1)
    for index, coefficient in enumerate(generator):
        result[index] ^= coefficient
        result[index + 1] ^= multiply(coefficient, exp[root])
    generator = result


def parity(message):
    work = list(message) + [0] * 16
    for index in range(len(message)):
        coefficient = work[index]
        if coefficient:
            for offset in range(1, 17):
                work[index + offset] ^= multiply(generator[offset], coefficient)
    return bytes(work[-16:])


def packet(address, group):
    data = bytes([0x0C | address >> 8, address & 255, len(group)]) + group
    data = data.ljust(22, b'\0')
    return data + crc(data)


def tpeg_fec_frame(continuity):
    directory = bytes([1, 1, 2, 3])
    directory += crc(directory)
    header = bytes([255, 15, 0, len(directory)])
    frame = header + crc(header + bytes([0]) + directory) + bytes([0]) + directory
    group = bytes([0x40, continuity << 4]) + frame
    group += crc(group)
    application = packet(20, group) + packet(1023, b'') * 93
    rows = [parity(application[row::12]) for row in range(12)]
    interleaved = bytes(rows[row][column] for column in range(16) for row in range(12))
    fec_packets = b''
    for counter in range(9):
        fec_packets += ((counter << 10) | 1022).to_bytes(2, 'big') + interleaved[counter * 22:(counter + 1) * 22].ljust(22, b'\0')
    return application + fec_packets


async def check(spi, directory, binary, usb_mock):
    (directory / 'fic.bin').write_bytes(configuration(spi))
    env = dict(os.environ, LD_PRELOAD=str(usb_mock), XDG_CACHE_HOME=str(directory / 'cache'), DAB_TEST_DATA_DIRECTORY=str(directory))
    output = (directory / 'daemon.log').open('w')
    process = subprocess.Popen([str(binary), '--debug'], env=env, stdout=output, stderr=output)
    bus = None
    try:
        bus = await MessageBus().connect()
        for _ in range(100):
            try:
                info = await bus.introspect(dabctl.SERVICE, '/de/multilan/dabdaemon/tuner0')
                obj = bus.get_proxy_object(dabctl.SERVICE, '/de/multilan/dabdaemon/tuner0', info)
                props = obj.get_interface(dabctl.PROPERTIES_INTERFACE)
                tuner = obj.get_interface(dabctl.TUNER_INTERFACE)
                components = [dabctl.format_service_component(item) for item in (await props.call_get(dabctl.TUNER_INTERFACE, 'ServiceComponents')).value]
                if any(item['service_id'] == 0xE0D20001 and item['user_applications'] and item['fec_scheme'] == 1 for item in components):
                    break
            except Exception:
                pass
            await asyncio.sleep(0.05)
        else:
            raise AssertionError('No TPEG component received')

        async def get(interface, name):
            return (await props.call_get(interface, name)).value

        async def wait_application(name):
            for _ in range(100):
                if await get(dabctl.TUNER_INTERFACE, 'DataApplication') == name:
                    return
                await asyncio.sleep(0.02)
            raise AssertionError(f'DataApplication did not become {name}')

        assert await tuner.call_set_service(0xD210)
        await wait_application('SPI' if spi else 'TPEG')
        selected = await get(dabctl.TUNER_INTERFACE, 'Service')
        audio_pipe = await get(dabctl.AUDIO_INTERFACE, 'AudioPipe')
        assert selected[0] == 0xD210
        assert await get(dabctl.AUDIO_INTERFACE, 'AudioCodec') == 'aac'
        before = (directory / 'audio-trace.txt').read_text()
        if spi:
            assert await tuner.call_set_data_service(0xE0D20001, True, 0, 4)
        await wait_application('TPEG')
        for _ in range(100):
            status = await get(dabctl.TPEG_INTERFACE, 'TPEGStatus')
            if status[0] >= 2:
                break
            await asyncio.sleep(0.05)
        else:
            raise AssertionError(f'No decoded TPEG frames: {status}; components={components}')
        assert (await get(dabctl.TUNER_INTERFACE, 'Service'))[0] == 0xD210
        assert await get(dabctl.AUDIO_INTERFACE, 'AudioPipe') == audio_pipe
        assert await get(dabctl.AUDIO_INTERFACE, 'AudioCodec') == 'aac'
        assert (directory / 'audio-trace.txt').read_text() == before
        assert status[2:6] == [0, 0, 0, 0], status
        tpeg = obj.get_interface(dabctl.TPEG_INTERFACE)
        assert await get(dabctl.TPEG_INTERFACE, 'TPEGReceiving')
        assert await tpeg.call_stop_tpeg()
        assert not await get(dabctl.TPEG_INTERFACE, 'TPEGReceiving')
        await wait_application('SPI' if spi else '')
        await asyncio.sleep(0.15)
        assert not await get(dabctl.TPEG_INTERFACE, 'TPEGReceiving'), 'Stopped TPEG restarted automatically'
        assert (await get(dabctl.TUNER_INTERFACE, 'Service'))[0] == 0xD210
        assert (directory / 'audio-trace.txt').read_text() == before, 'Stopping TPEG retuned radio'
        assert (await get(dabctl.TPEG_INTERFACE, 'TPEGStatus'))[0] >= status[0], 'Stopping TPEG cleared messages'
        assert not await tpeg.call_stop_tpeg(), 'Stopping inactive TPEG affected another transport'
        assert await tuner.call_set_service(0xD220)
        await asyncio.sleep(0.15)
        assert not await get(dabctl.TPEG_INTERFACE, 'TPEGReceiving'), 'Radio change restarted stopped TPEG'
        assert await tuner.call_set_service(0xD210)
        assert await tuner.call_set_data_service(0xE0D20001, True, 0, 4)
        assert await get(dabctl.TPEG_INTERFACE, 'TPEGReceiving')
        for _ in range(100):
            status = await get(dabctl.TPEG_INTERFACE, 'TPEGStatus')
            if status[0] >= 2:
                break
            await asyncio.sleep(0.02)
        else:
            raise AssertionError('TPEG did not resume after StopTPEG')
        assert await tuner.call_set_data_service(0xE0D20001, True, 0, 4)
        assert (await get(dabctl.TPEG_INTERFACE, 'TPEGStatus'))[0] >= status[0], 'Repeated selection reset TPEG'
        assert await tuner.call_set_service(0xD220)
        await asyncio.sleep(0.15)
        assert await get(dabctl.TUNER_INTERFACE, 'DataApplication') == 'TPEG'
        assert (await get(dabctl.TUNER_INTERFACE, 'Service'))[0] == 0xD220
        assert (await get(dabctl.TPEG_INTERFACE, 'TPEGStatus'))[0] >= status[0], 'Audio change reset TPEG'
        services = await obj.get_interface(dabctl.TPEG_INTERFACE).call_get_tpeg_services()
        assert services == [[1, 2, 3]], services
        assert not await tuner.call_set_data_service(0xDEADBEEF, True, 0, 4)
        assert (await get(dabctl.TUNER_INTERFACE, 'Service'))[0] == 0xD220
        assert await tuner.call_close_service()
        assert await tuner.call_set_service(0xD210)
        await wait_application('SPI' if spi else 'TPEG')
        assert await tuner.call_close_service()
        assert await tuner.call_set_data_service(0xE0D20001, True, 0, 4)
        await wait_application('TPEG')
        assert await get(dabctl.TPEG_INTERFACE, 'TPEGReceiving')
        assert await tpeg.call_stop_tpeg(), 'Could not stop primary TPEG'
        assert not await get(dabctl.TPEG_INTERFACE, 'TPEGReceiving')
        await wait_application('SPI' if spi else '')
        assert (await get(dabctl.TUNER_INTERFACE, 'Service'))[0] == 0
        print(json.dumps({'spi_available': spi, 'mode': 'manual TPEG' if spi else 'automatic TPEG', 'tpeg_frames': status[0], 'tpeg_crc_errors': sum(status[2:6]), 'radio_preserved': True, 'directory_services': services, 'automatic_reception_restored': True}), flush=True)
    finally:
        if bus:
            bus.disconnect()
        process.terminate()
        process.wait(timeout=5)
        output.close()


async def run_checks(directory, binary, usb_mock, spi_enabled):
    if spi_enabled:
        await check(True, directory, binary, usb_mock)
    await check(False, directory, binary, usb_mock)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--binary', type=Path, required=True)
    parser.add_argument('--usb-mock', type=Path, required=True)
    parser.add_argument('--spi-enabled', action='store_true')
    arguments = parser.parse_args()

    # The daemon's existing audio/SPI paths are shared under /tmp/dab-daemon.
    # Avoid touching them while another receiver process is running.
    for process in Path('/proc').iterdir():
        if not process.name.isdigit():
            continue
        try:
            if (process / 'comm').read_text().strip() == 'dab_deamon':
                print('Skipping receiver integration while a daemon is already running.')
                return 77
        except (OSError, UnicodeError):
            continue

    with tempfile.TemporaryDirectory(prefix='dab-tpeg-test-') as name:
        directory = Path(name)
        (directory / 'packets.bin').write_bytes(b''.join(tpeg_fec_frame(index) for index in range(16)))
        asyncio.run(run_checks(directory, arguments.binary.resolve(), arguments.usb_mock.resolve(), arguments.spi_enabled))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
