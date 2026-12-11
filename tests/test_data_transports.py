import copy
import os
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from tools import dabctl


def packet_component():
    return {"subchannel": 30, "packet_address": 20, "data_groups": True, "fec_scheme": 1, "type": 5, "conditional_access": False}


def packet_application(application_type):
    return {"type": application_type, "xpad": False, "conditional_access": False, "parameters": [1, 0]}


def transport(packet=True, service_id=0xE0D20001):
    return {
        "service_id": service_id,
        "data_service": True,
        "component_id": 0,
        "subchannel": 30,
        "packet_address": 20 if packet else 0xFFFF,
        "transport": "Packet" if packet else "X-PAD",
        "application_types": [] if packet else [12],
        "openable": packet,
        "application_type": 0x44A,
        "fec_scheme": 1,
    }


class PacketTransportTests(unittest.TestCase):
    def test_journaline_requires_usable_packet_parameters(self):
        component = packet_component()
        application = packet_application(0x44A)
        self.assertTrue(dabctl.packet_transport_openable(component, application))

        for field, value in (("subchannel", 0xFF), ("packet_address", 0xFFFF), ("data_groups", False), ("fec_scheme", 2), ("conditional_access", True)):
            invalid = dict(component, **{field: value})
            self.assertFalse(dabctl.packet_transport_openable(invalid, application), field)

        for field, value in (("xpad", True), ("conditional_access", True), ("parameters", [])):
            invalid = dict(application, **{field: value})
            self.assertFalse(dabctl.packet_transport_openable(component, invalid), field)

    def test_tpeg_requires_tdc_and_packet_fec(self):
        component = packet_component()
        application = packet_application(4)
        self.assertTrue(dabctl.packet_transport_openable(component, application))
        self.assertFalse(dabctl.packet_transport_openable(dict(component, type=60), application))
        self.assertFalse(dabctl.packet_transport_openable(dict(component, fec_scheme=0), application))


@unittest.skipUnless(dabctl.QT_AVAILABLE, "PyQt6 is required")
class DataTransportDisplayTests(unittest.TestCase):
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

    def journaline_data(self, transports):
        return {"path": self.window.tuner_path, "view_epoch": self.window.journaline_view_epoch, "status": dabctl.format_journaline_status([False, 0, 0, 0, False, 0, 0, 0]), "revision": 0, "transports": transports, "index": []}

    def test_journaline_xpad_has_no_open_button_or_packet_action(self):
        self.window.on_journaline_loaded(self.journaline_data([transport(False)]))
        self.assertTrue(self.window.journaline_open_button.isHidden())
        self.window.journaline_transport_table.selectRow(0)

        with patch.object(self.window.worker, "invoke") as invoke:
            self.window.open_data_transport(self.window.journaline_transport_table)
            invoke.assert_not_called()

    def test_packet_journaline_button_tracks_selected_transport_and_refreshes(self):
        data = self.journaline_data([transport(False), transport(True)])
        self.window.on_journaline_loaded(data)
        self.assertFalse(self.window.journaline_open_button.isHidden())

        with patch.object(self.window.worker, "invoke") as invoke:
            self.window.journaline_open_button.click()
            invoke.assert_called_once_with("set_data_service", 0xE0D20001, True, 0, 0x44A)

        data["view_epoch"] = self.window.journaline_view_epoch
        self.window.on_journaline_loaded(copy.deepcopy(data))
        self.window.journaline_transport_table.selectRow(0)
        self.assertTrue(self.window.journaline_open_button.isHidden())
        self.window.on_journaline_loaded(copy.deepcopy(data))
        self.assertEqual(self.window.journaline_transport_table.currentIndex().row(), 0)
        self.assertTrue(self.window.journaline_open_button.isHidden())
        self.window.journaline_transport_table.selectRow(1)
        self.assertFalse(self.window.journaline_open_button.isHidden())

    def test_tpeg_button_only_exists_for_a_usable_source(self):
        source = dict(transport(), application_type=4)
        data = {"status": dabctl.format_tpeg_status([0] * 9), "revision": 0, "services": [], "transports": [source], "frames": []}
        self.window.on_tpeg_loaded(data)
        self.assertFalse(self.window.tpeg_open_button.isHidden())

        with patch.object(self.window.worker, "invoke") as invoke:
            self.window.tpeg_open_button.click()
            invoke.assert_called_once_with("set_data_service", 0xE0D20001, True, 0, 4)

        data["transports"] = []
        self.window.on_tpeg_loaded(data)
        self.assertTrue(self.window.tpeg_open_button.isHidden())

    def test_tpeg_stop_button_tracks_receiving_and_supports_old_daemons(self):
        self.window.on_status_changed(dabctl.status_from_properties({"TPEGReceiving": True}), [])
        self.assertFalse(self.window.tpeg_stop_button.isHidden())
        self.assertTrue(self.window.tpeg_stop_button.isEnabled())
        with patch.object(self.window.worker, "invoke") as invoke:
            self.window.tpeg_stop_button.click()
            invoke.assert_called_once_with("stop_tpeg")
        self.window.on_status_changed(dabctl.status_from_properties({"TPEGReceiving": False}), [])
        self.assertFalse(self.window.tpeg_stop_button.isEnabled())
        self.window.on_status_changed(dabctl.status_from_properties({}), [])
        self.assertTrue(self.window.tpeg_stop_button.isHidden())


if __name__ == "__main__":
    unittest.main()
