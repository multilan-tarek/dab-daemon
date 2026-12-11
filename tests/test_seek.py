import asyncio
import os
import unittest
from unittest.mock import AsyncMock, patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from tools import dabctl


@unittest.skipUnless(dabctl.QT_AVAILABLE, "PyQt6 is required")
class SeekDisplayTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = dabctl.QApplication.instance() or dabctl.QApplication([])

    def setUp(self):
        with patch.object(dabctl.DABWorker, "start"):
            self.window = dabctl.DABWindow()
        self.window.audio_auto_play.setChecked(False)
        self.window.on_interfaces_changed(dabctl.TUNER_INTERFACES)

    def tearDown(self):
        self.window.close()
        self.app.processEvents()

    def test_seek_buttons_in_tuning_dispatch_correct_actions(self):
        self.window._update_tuning(dabctl.status_from_properties({"ScanModes": ["seek_up", "seek_down"]}))
        self.assertEqual(self.window.seek_up_button.parent().title(), "Tuning")
        with patch.object(self.window.worker, "invoke") as invoke:
            self.window.seek_up_button.click()
            self.window.seek_down_button.click()
            self.assertEqual(invoke.call_args_list[0].args, ("seek", "up"))
            self.assertEqual(invoke.call_args_list[1].args, ("seek", "down"))

    def test_active_seek_disables_tuning_and_can_be_cancelled(self):
        status = dabctl.status_from_properties({"ScanModes": ["seek_up", "seek_down"], "ScanState": "Scanning", "ScanMode": "seek_up", "ScanProgress": [1, 41, "5B", 176640]})
        self.window._update_tuning(status)
        self.assertFalse(self.window.seek_up_button.isEnabled())
        self.assertFalse(self.window.seek_down_button.isEnabled())
        self.assertFalse(self.window.tune_channel_button.isEnabled())
        self.assertTrue(self.window.seek_stop_button.isEnabled())
        self.assertIn("5B", self.window.seek_state.text())
        with patch.object(self.window.worker, "invoke") as invoke:
            self.window.seek_stop_button.click()
            invoke.assert_called_once_with("stop_seek")
        status["scan_state"] = "Completed"
        self.window._update_tuning(status)
        self.assertTrue(self.window.seek_up_button.isEnabled())
        self.assertFalse(self.window.seek_stop_button.isEnabled())

    def test_scan_and_missing_tuner_cannot_start_seek(self):
        self.window._update_tuning(dabctl.status_from_properties({"ScanState": "Scanning", "ScanMode": "full"}))
        self.assertFalse(self.window.seek_up_button.isEnabled())
        self.assertFalse(self.window.seek_stop_button.isEnabled())
        self.window._update_tuning(None)
        self.assertFalse(self.window.seek_up_button.isEnabled())
        self.assertEqual(self.window.seek_state.text(), "No tuner")

    def test_seek_only_build_hides_autostore_and_old_daemon_disables_seek(self):
        self.window._update_tuning(dabctl.status_from_properties({"ScanModes": ["seek_up", "seek_down"]}))
        self.assertTrue(self.window.seek_up_button.isEnabled())
        self.assertFalse(self.window.tabs.isTabVisible(self.window.tabs.indexOf(self.window.scan_tab)))
        self.window._update_tuning(dabctl.status_from_properties({}))
        self.assertFalse(self.window.seek_up_button.isEnabled())
        self.assertTrue(self.window.tabs.isTabVisible(self.window.tabs.indexOf(self.window.scan_tab)))

    def test_worker_calls_native_seek_methods_and_handles_old_daemon(self):
        scan = type("Scan", (), {})()
        scan.call_seek_up = AsyncMock(return_value=True)
        scan.call_seek_down = AsyncMock(return_value=True)
        scan.call_stop_seek = AsyncMock(return_value=True)
        worker = self.window.worker
        with patch.object(worker, "_feature_interface", return_value=scan):
            asyncio.run(worker._action_seek("up"))
            asyncio.run(worker._action_seek("down"))
            asyncio.run(worker._action_stop_seek())
        scan.call_seek_up.assert_awaited_once()
        scan.call_seek_down.assert_awaited_once()
        scan.call_stop_seek.assert_awaited_once()
        with patch.object(worker, "_feature_interface", return_value=object()):
            asyncio.run(worker._action_seek("up"))


if __name__ == "__main__":
    unittest.main()
