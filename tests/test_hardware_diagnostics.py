import os
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from tools import dabctl


def hardware_status():
    return [-7, "LIBUSB_ERROR_TIMEOUT", 1792100000000, 3, 2, 1792100001000, 2, 1, "repeated USB error (LIBUSB_ERROR_TIMEOUT)", True]


class HardwareStatusTests(unittest.TestCase):
    def test_status_preserves_errors_times_and_recovery_counters(self):
        properties = {"HardwareStatus": hardware_status()}
        status = dabctl.status_from_properties(properties)
        hardware = status["hardware_status"]
        self.assertEqual(hardware["last_usb_error"], -7)
        self.assertEqual(hardware["last_usb_error_time"], 1792100000000)
        self.assertEqual(hardware["last_data_time"], 1792100001000)
        self.assertEqual(hardware["usb_errors"], 3)
        self.assertEqual(hardware["usb_timeouts"], 2)
        self.assertTrue(hardware["recovering"])
        properties["HardwareStatus"] = hardware_status()[:-3] + [2, "recovered", False]
        updated = dabctl.update_status_from_properties(properties, status, ["HardwareStatus"])
        self.assertEqual(updated["hardware_status"]["recovery_successes"], 2)
        self.assertFalse(updated["hardware_status"]["recovering"])
        self.assertEqual(status["hardware_status"]["recovery_successes"], 1)

    def test_old_daemons_report_diagnostics_as_unavailable(self):
        self.assertIsNone(dabctl.status_from_properties({})["hardware_status"])
        self.assertEqual(dabctl.format_hardware_time(0), "-")


@unittest.skipUnless(dabctl.QT_AVAILABLE, "PyQt6 is required")
class HardwareDisplayTests(unittest.TestCase):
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

    def test_hardware_diagnostics_show_failures_and_active_recovery(self):
        self.window._update_diagnostics(dabctl.status_from_properties({"HardwareStatus": hardware_status()}))
        self.assertFalse(self.window.diagnostics_hardware_box.isHidden())
        self.assertEqual(self.window.diag_usb_error.text(), "LIBUSB_ERROR_TIMEOUT (-7)")
        self.assertEqual(self.window.diag_usb_errors.text(), "3 / 2")
        self.assertIn("Active", self.window.diag_recovery.text())
        self.assertIn("1/2", self.window.diag_recovery.text())
        self.assertNotEqual(self.window.diag_last_data.text(), "-")

    def test_unavailable_diagnostics_are_hidden(self):
        self.window._update_diagnostics(dabctl.status_from_properties({}))
        self.assertTrue(self.window.diagnostics_hardware_box.isHidden())


if __name__ == "__main__":
    unittest.main()
