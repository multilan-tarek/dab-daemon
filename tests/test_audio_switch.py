import asyncio
import os
import unittest
from unittest.mock import AsyncMock, Mock, patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from tools import dabctl


def audio_properties(service_id=0xD210, frequency=178352):
    return {
        "Service": [service_id, "Station", "Station", 0xE0, 10, True, 104, "EEP 2-A", "German", "", [], [], ""],
        "Frequency": frequency,
        "AudioPipe": "/tmp/test-audio",
        "AudioCodec": "aac",
    }


@unittest.skipUnless(dabctl.QT_AVAILABLE, "PyQt6 is required")
class AudioSwitchTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = dabctl.QApplication.instance() or dabctl.QApplication([])

    def setUp(self):
        with patch.object(dabctl.DABWorker, "start"):
            self.window = dabctl.DABWindow()
        self.window.audio_auto_play.blockSignals(True)
        self.window.audio_auto_play.setChecked(True)
        self.window.audio_auto_play.blockSignals(False)
        self.window.status = dabctl.status_from_properties(audio_properties())
        self.real_process = self.window.audio_process
        self.process = Mock()
        self.process.state.return_value = dabctl.QProcess.ProcessState.Running
        self.window.audio_process = self.process
        self.window.audio_target = self.window._audio_target_from_status()
        self.mpv = patch.object(dabctl.shutil, "which", return_value="/usr/bin/mpv")
        self.mpv.start()

    def tearDown(self):
        self.mpv.stop()
        self.window.audio_process = self.real_process
        self.window.close()
        self.app.processEvents()

    def test_same_codec_service_and_frequency_changes_discard_the_player(self):
        for properties in (audio_properties(0xD220), audio_properties(0xD210, 225648)):
            with self.subTest(properties=properties):
                self.process.reset_mock()
                self.process.state.return_value = dabctl.QProcess.ProcessState.Running
                self.window.audio_stopping = False
                self.window.audio_target = self.window._audio_target_from_status()
                self.window.status = dabctl.status_from_properties(properties)
                self.window._sync_audio_player()
                self.process.kill.assert_called_once()
                self.process.terminate.assert_not_called()
                self.process.start.assert_not_called()
                self.process.state.return_value = dabctl.QProcess.ProcessState.NotRunning
                self.window._sync_audio_player()
                self.process.start.assert_called_once()

    def test_click_mutes_before_queuing_and_old_status_cannot_restart_audio(self):
        worker = self.window.worker
        worker.loop = Mock()
        worker.loop.is_running.return_value = True
        worker.loop.call_soon_threadsafe.side_effect = lambda _: self.process.kill.assert_called_once()
        worker.invoke("set_service", 0xD220)
        self.process.state.return_value = dabctl.QProcess.ProcessState.NotRunning
        self.window._audio_process_finished(0, dabctl.QProcess.ExitStatus.NormalExit)
        self.window.on_status_changed(dabctl.status_from_properties(audio_properties()), ["Service"])
        self.window._sync_audio_player()
        self.process.start.assert_not_called()
        self.window.status = dabctl.status_from_properties(audio_properties(0xD220))
        worker.audio_change_finished.emit(1, True)
        self.process.start.assert_called_once()
        worker.loop = None

    def test_rapid_switches_wait_for_all_requests_and_keep_the_latest_refresh_result(self):
        self.window._begin_audio_change(1)
        self.window._begin_audio_change(2)
        self.process.state.return_value = dabctl.QProcess.ProcessState.NotRunning
        self.window._finish_audio_change(2, False)
        self.window._finish_audio_change(1, True)
        self.window._sync_audio_player()
        self.process.start.assert_not_called()
        self.window.on_status_changed(dabctl.status_from_properties(audio_properties(0xD220)), ["Service"])
        self.process.start.assert_called_once()

    def test_failed_selection_can_resume_the_current_station_after_refresh(self):
        self.window._begin_audio_change(1)
        self.process.state.return_value = dabctl.QProcess.ProcessState.NotRunning
        self.window._finish_audio_change(1, True)
        self.process.start.assert_called_once()

    def test_scan_does_not_restart_the_old_station(self):
        self.window.status["scan_state"] = "Scanning"
        self.window._sync_audio_player()
        self.assertIsNone(self.window._audio_target_from_status())
        self.process.start.assert_not_called()

    def test_background_data_selection_does_not_interrupt_audio(self):
        worker = self.window.worker
        worker.loop = Mock()
        worker.loop.is_running.return_value = True
        worker.invoke("set_data_service", 0xE010, True, 0, 4)
        self.process.kill.assert_not_called()
        self.assertFalse(self.window.audio_pending_changes)
        worker.loop = None


@unittest.skipUnless(dabctl.QT_AVAILABLE, "PyQt6 is required")
class AudioSwitchWorkerTests(unittest.IsolatedAsyncioTestCase):
    async def test_completion_refreshes_status_before_releasing_audio(self):
        worker = dabctl.DABWorker()
        worker.audio_change_sequence = 1
        worker.available_interfaces = {dabctl.TUNER_INTERFACE, dabctl.AUDIO_INTERFACE}
        properties = audio_properties(0xD220)
        worker.properties = Mock()
        worker.properties.call_get_all = AsyncMock(return_value={name: Mock(value=value) for name, value in properties.items()})
        events = []
        worker.status_changed.connect(lambda status, _: events.append(("status", status["service"][0])))
        worker.audio_change_finished.connect(lambda change_id, refreshed: events.append(("finished", change_id, refreshed)))
        await worker._complete_audio_change(1)
        self.assertEqual(events, [("status", 0xD220), ("finished", 1, True)])

    async def test_cancelled_scan_request_still_releases_its_audio_gate(self):
        worker = dabctl.DABWorker()
        worker.loop = asyncio.get_running_loop()
        worker._action_tune_scan_result = AsyncMock()
        finished = []
        worker.audio_change_finished.connect(lambda change_id, _: finished.append(change_id))
        worker.invoke("tune_scan_result", 178352, 0xD210, "tuner0")
        worker.loop.call_soon(worker._cancel_scan_tune)
        for _ in range(6):
            await asyncio.sleep(0)
        self.assertEqual(finished, [1])

    async def test_duplicate_scan_tunes_wait_for_the_original_operation_and_refresh(self):
        worker = dabctl.DABWorker()
        worker.loop = asyncio.get_running_loop()
        worker.available_interfaces = {dabctl.TUNER_INTERFACE, dabctl.AUDIO_INTERFACE}
        worker.properties = Mock()
        worker.properties.call_get_all = AsyncMock(return_value={name: Mock(value=value) for name, value in audio_properties(0xD220).items()})
        release = asyncio.Event()

        async def tune(*_):
            await release.wait()

        worker._action_tune_scan_result = AsyncMock(side_effect=tune)
        finished = []
        worker.audio_change_finished.connect(lambda change_id, refreshed: finished.append((change_id, refreshed)))
        for _ in range(2):
            worker.invoke("tune_scan_result", 178352, 0xD220, "tuner0")
            await asyncio.sleep(0)
        self.assertEqual(finished, [])
        release.set()
        for _ in range(6):
            await asyncio.sleep(0)
        worker._action_tune_scan_result.assert_awaited_once()
        self.assertEqual(finished, [(1, False), (2, True)])
        self.assertEqual(worker.status_cache["service"][0], 0xD220)

    async def test_status_refresh_failure_keeps_audio_closed(self):
        worker = dabctl.DABWorker()
        worker.audio_change_sequence = 1
        worker.available_interfaces = {dabctl.TUNER_INTERFACE}
        worker.properties = Mock()
        worker.properties.call_get_all = AsyncMock(side_effect=RuntimeError("disconnected"))
        finished = []
        worker.audio_change_finished.connect(lambda change_id, refreshed: finished.append((change_id, refreshed)))
        await worker._complete_audio_change(1)
        self.assertEqual(finished, [(1, False)])


if __name__ == "__main__":
    unittest.main()
