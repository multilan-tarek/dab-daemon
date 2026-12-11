import argparse
import asyncio
import os
import subprocess
import tempfile
from pathlib import Path

from dbus_next.aio import MessageBus


SERVICE = 'de.multilan.dabdaemon'
ROOT = '/de/multilan/dabdaemon'
TUNER_INTERFACE = SERVICE + '.Tuner1'
PROPERTIES_INTERFACE = 'org.freedesktop.DBus.Properties'
DIAGNOSTICS_INTERFACE = SERVICE + '.Diagnostics1'
AUDIO_INTERFACE = SERVICE + '.Audio1'


def fib(data):
    data = data.ljust(30, b'\xff')
    crc = 65535
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            crc = (((crc << 1) ^ 0x1021) if crc & 0x8000 else crc << 1) & 65535
    return data + (crc ^ 65535).to_bytes(2, 'big')


async def wait_until(condition, message):
    try:
        async with asyncio.timeout(5):
            while not condition():
                await asyncio.sleep(0.01)
    except TimeoutError as error:
        raise AssertionError(message) from error


async def check(directory, binary, usb_mock):
    label = bytes([0, 0x10, 0xBC]) + b'DBus test'.ljust(16, b' ') + bytes([0, 0])
    data = bytes([5, 0, 0x10, 0xBC, 0, 0, 0x20 | len(label)]) + label
    (directory / 'fic.bin').write_bytes(fib(data) + fib(b'') * 11)
    pause = directory / 'pause-fic'
    pause.touch()
    log_path = directory / 'daemon.log'
    env = dict(os.environ, LD_PRELOAD=str(usb_mock), DAB_TEST_DATA_DIRECTORY=str(directory), XDG_CACHE_HOME=str(directory / 'cache'))
    output = log_path.open('w')
    process = subprocess.Popen([str(binary), '--debug'], env=env, stdout=output, stderr=output)
    bus = None
    pending = None
    following = None
    try:
        bus = await MessageBus().connect()
        await wait_until(lambda: 'Tuner 0 registered' in log_path.read_text(), 'Tuner was not registered')
        await wait_until(lambda: (directory / 'fic-paused').exists(), 'FIC read did not reach the barrier')
        info = await asyncio.wait_for(bus.introspect(SERVICE, ROOT + '/tuner0'), 2)
        obj = bus.get_proxy_object(SERVICE, ROOT + '/tuner0', info)
        tuner = obj.get_interface(TUNER_INTERFACE)
        props = obj.get_interface(PROPERTIES_INTERFACE)
        changes = []
        props.on_properties_changed(lambda interface, values, invalidated: changes.append((interface, values, invalidated)))

        # Hold the receive mutex until a D-Bus method is waiting for that same mutex.
        pending = asyncio.create_task(tuner.call_set_frequency(178352))
        await wait_until(lambda: 'SetFrequency(178352)' in log_path.read_text(), 'D-Bus method did not reach the barrier')
        await asyncio.wait_for(props.call_get(TUNER_INTERFACE, 'State'), 0.5)
        assert not pending.done(), 'Tuning unexpectedly finished while FIC still held the receiver lock'
        pause.unlink()
        assert await asyncio.wait_for(pending, 3), 'Tuning failed after the concurrent FIC update'
        pending = None

        await wait_until(lambda: any('Frequency' in values for _, values, _ in changes), 'Frequency change signal was lost')
        assert (await asyncio.wait_for(props.call_get(TUNER_INTERFACE, 'Frequency'), 2)).value == 178352

        diagnostics = None
        first_generation = None
        first_revision = None
        if any(interface.name == DIAGNOSTICS_INTERFACE for interface in info.interfaces):
            diagnostics = obj.get_interface(DIAGNOSTICS_INTERFACE)
            for _ in range(100):
                first_generation, oldest, first_revision, figures = await asyncio.wait_for(diagnostics.call_get_fic_figures(0, 512), 0.5)
                if len(figures) >= 2:
                    break
                await asyncio.sleep(0.02)
            else:
                raise AssertionError('Inspector did not capture FIGs over D-Bus')
            assert figures[0][0] >= oldest and figures[-1][0] <= first_revision, figures
            ensemble = next(figure for figure in figures if figure[2:4] == [0, 0])
            assert ensemble[1] > 0 and ensemble[5:7] == ['Ensemble information', 'Decoded'], ensemble
            assert bytes(ensemble[7]) == bytes([5, 0, 0x10, 0xBC, 0, 0]), ensemble
            assert dict(ensemble[8])['Ensemble ID'] == '0x10BC', ensemble
            metadata = await asyncio.wait_for(diagnostics.call_get_fic_figures(0, 0), 0.5)
            assert metadata[0] == first_generation and metadata[2] >= first_revision and metadata[3] == [], metadata
            page = await asyncio.wait_for(diagnostics.call_get_fic_figures(figures[0][0], 1), 0.5)
            assert len(page[3]) == 1 and page[3][0][0] == figures[0][0] + 1, page

        tune_pause = directory / 'pause-tune'
        tune_pause.touch()
        pending = asyncio.create_task(tuner.call_set_frequency(180064))
        await wait_until(lambda: (directory / 'tune-paused').exists(), 'Tuning did not reach the USB barrier')
        following = asyncio.create_task(tuner.call_set_ensemble('6A'))
        await wait_until(lambda: 'SetEnsemble(6A)' in log_path.read_text(), 'The following command was not queued')
        await asyncio.wait_for(props.call_get_all(TUNER_INTERFACE), 0.5)
        audio = next((interface for interface in info.interfaces if interface.name == AUDIO_INTERFACE), None)
        if audio and any(prop.name == 'AudioStatistics' for prop in audio.properties):
            statistics = (await asyncio.wait_for(props.call_get(AUDIO_INTERFACE, 'AudioStatistics'), 0.5)).value
            assert statistics == [0, 0, False, 0, 0, 0, 0, 0, 0, 0, 0, False, False], statistics
        assert not pending.done(), 'Tuning unexpectedly finished while USB was still blocked'
        assert not following.done(), 'A following command overtook the blocked tuning operation'
        tune_pause.unlink()
        assert await asyncio.wait_for(pending, 3), 'Tuning failed after releasing USB'
        pending = None
        assert await asyncio.wait_for(following, 3), 'The queued ensemble selection failed'
        following = None

        assert (await asyncio.wait_for(props.call_get(TUNER_INTERFACE, 'Frequency'), 2)).value == 181936
        if diagnostics:
            generation, oldest, revision, figures = await asyncio.wait_for(diagnostics.call_get_fic_figures(first_revision, 65535), 0.5)
            assert generation > first_generation and revision > first_revision and len(figures) <= 512, (generation, revision)
            assert all(figure[0] >= oldest and figure[0] > first_revision for figure in figures), figures
        for _ in range(20):
            assert await asyncio.wait_for(tuner.call_close_service(), 2)
            await asyncio.wait_for(props.call_get_all(TUNER_INTERFACE), 2)

        if any(interface.name == DIAGNOSTICS_INTERFACE for interface in info.interfaces):
            (directory / 'usb-errors-left').write_text('3')
            (directory / 'usb-error').write_text('-7')
            for _ in range(100):
                hardware = (await asyncio.wait_for(props.call_get(DIAGNOSTICS_INTERFACE, 'HardwareStatus'), 0.5)).value
                if hardware[7] > 0:
                    break
                await asyncio.sleep(0.02)
            else:
                raise AssertionError(f'USB recovery did not complete: {hardware}')
            assert hardware[:2] == [-7, 'LIBUSB_ERROR_TIMEOUT'], hardware
            assert hardware[2] > 0 and hardware[3:5] == [3, 3] and hardware[5] > 0, hardware
            assert hardware[6:8] == [1, 1] and hardware[8] and not hardware[9], hardware
            await wait_until(lambda: any('HardwareStatus' in values for _, values, _ in changes), 'Hardware diagnostic signal was lost')

        tune_pause.touch()
        pending = asyncio.create_task(tuner.call_set_frequency(183648))
        await wait_until(lambda: (directory / 'tune-paused').exists(), 'Shutdown test did not reach the USB barrier')
        following = asyncio.create_task(tuner.call_set_service(0))
        await wait_until(lambda: 'SetService(0x0000)' in log_path.read_text(), 'Shutdown test did not queue a command')
        process.terminate()
        process.wait(timeout=2)
        assert not await asyncio.wait_for(pending, 1), 'Cancelled tuning reported success'
        pending = None
        assert not await asyncio.wait_for(following, 1), 'A command queued during shutdown reported success'
        following = None
        print('Hardware deadlines, responsive ordered D-Bus tuning, USB recovery diagnostics and bounded shutdown passed.', flush=True)
    except Exception:
        print(log_path.read_text(), flush=True)
        raise
    finally:
        pause.unlink(missing_ok=True)
        (directory / 'pause-tune').unlink(missing_ok=True)
        if pending:
            pending.cancel()
        if following:
            following.cancel()
        if bus:
            bus.disconnect()
        process.terminate()
        try:
            process.wait(timeout=3)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
        output.close()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--binary', type=Path, required=True)
    parser.add_argument('--usb-mock', type=Path, required=True)
    arguments = parser.parse_args()

    # Audio, SlideShow and SPI files use shared paths under /tmp/dab-daemon.
    for process in Path('/proc').iterdir():
        if not process.name.isdigit():
            continue
        try:
            if (process / 'comm').read_text().strip() == 'dab_deamon':
                print('Skipping receiver integration while a daemon is already running.')
                return 77
        except (OSError, UnicodeError):
            continue

    with tempfile.TemporaryDirectory(prefix='dab-dbus-test-') as name:
        asyncio.run(check(Path(name), arguments.binary.resolve(), arguments.usb_mock.resolve()))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
