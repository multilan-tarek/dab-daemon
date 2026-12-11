import copy
import os
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from tools import dabctl


def make_service(service_id, name, ecc=0xE0):
    return [service_id, name, name, ecc, 10, True, 104, "EEP 2-A", "German", "Information", [], [], ""]


def following_properties():
    services = [make_service(0xD210, "Dlf"), make_service(0xD220, "Dlf Kultur")]
    return {
        "Service": services[0],
        "Services": services,
        "Frequency": 178352,
        "Ensemble": ["5C", "DR Deutschland", "DR D"],
        "EnsembleStatus": [0x10BC, 2, 2, 0, False, False, False, 0, 0, 0xE0, 0, False, 0],
        "BandIIIChannels": [["5C", 178352], ["7A", 188928], ["12B", 225648]],
        "OtherEnsembleServices": [
            [0xD210, False, 0, [0x11AB, 0x12AB]],
            [0xD210, False, 0, [0x11AB]],
            [0xD230, False, 0, [0xD210]],
            [0xD210, True, 0, [0xDEAD]],
        ],
        "FrequencyInformation": [
            [False, 0x10BC, "DAB", True, 178352, 0],
            [False, 0x10BC, "DAB", True, 188928, 2],
            [True, 0x11AB, "DAB", False, 225648, 1],
            [True, 0x11AB, "DAB", False, 225648, 1],
            [True, 0xD210, "DAB", True, 220352, 0],
            [False, 0xD211, "FM-RDS", True, 100100, 0],
            [False, 0xD212, "FM-RDS", True, 100200, 0],
            [False, 0xB234, "DRM", False, 11000, 0xA1],
            [False, 0xB234, "DRM", False, 12000, 0xA2],
            [False, 0xB234, "AMSS", False, 1200, 0xA1],
        ],
        "ServiceLinks": [
            [1, True, True, False, False, "DAB", 0xD210, 0],
            [1, True, True, False, False, "DAB", 0xD220, 0],
            [1, True, True, False, False, "FM-RDS", 0xD211, 0],
            [1, True, True, False, False, "FM-RDS", 0xD211, 0],
            [2, False, False, False, True, "DAB", 0xD210, 0xE0],
            [2, False, False, False, True, "DRM/AMSS", 0xA1B234, 0],
            [1, True, False, False, False, "DAB", 0xD230, 0],
            [1, True, False, False, False, "DAB", 0xD240, 0],
            [1, True, True, False, True, "DAB", 0xD210, 0xE1],
            [1, True, True, False, True, "DAB", 0xD250, 0xE1],
            [8, True, True, False, False, "DAB", 0xD230, 0],
            [8, True, True, False, False, "FM-RDS", 0xD210, 0],
        ],
        "ScanResults": [["12B", 225648, 0x11AB, 0xE0, "Other multiplex", "Other", [services[0]]]],
    }


class ServiceFollowingTests(unittest.TestCase):
    def setUp(self):
        self.properties = following_properties()
        self.status = dabctl.status_from_properties(self.properties)

    def test_frequencies_belong_to_selected_service_and_ensemble(self):
        before = copy.deepcopy(self.status)
        frequencies = dabctl.service_following_details(self.status, 0xD210)["frequencies"]
        self.assertEqual([(item["ensemble_id"], item["frequency"]) for item in frequencies], [
            (0x10BC, 188928), (0x11AB, 225648), (0x12AB, 0),
        ])
        self.assertEqual(frequencies[1]["label"], "Other multiplex")
        self.assertTrue(frequencies[0]["continuous"])
        self.assertFalse(frequencies[1]["adjacent"])
        self.assertEqual(self.status, before)

    def test_links_require_matching_dab_member_country_and_database(self):
        links = dabctl.service_following_details(self.status, 0xD210)["links"]
        self.assertEqual([(item["type"], item["id"]) for item in links], [
            ("DAB", 0xD220), ("FM-RDS", 0xD211), ("DRM/AMSS", 0xA1B234),
        ])
        self.assertEqual(links[0]["label"], "Dlf Kultur")
        self.assertEqual(links[0]["ecc"], 0xE0)
        self.assertEqual(links[0]["frequencies"], [178352, 188928])
        self.assertEqual(links[1]["frequencies"], [100100])
        self.assertEqual(links[2]["frequencies"], [1200, 11000])
        self.assertFalse(links[2]["active"])
        self.assertFalse(links[2]["hard"])

    def test_foreign_service_uses_explicit_country(self):
        self.status["services"][0][3] = 0xE1
        details = dabctl.service_following_details(self.status, 0xD210)
        self.assertEqual([item["id"] for item in details["links"]], [0xD250])
        self.assertEqual([item["ensemble_id"] for item in details["frequencies"]], [0x10BC])

    def test_empty_and_removed_references_do_not_produce_alternatives(self):
        self.status["service_links"] = []
        self.status["frequency_information"] = []
        self.status["other_ensemble_services"] = []
        self.assertEqual(dabctl.service_following_details(self.status, 0xD210), {"frequencies": [], "links": []})


@unittest.skipUnless(dabctl.QT_AVAILABLE, "PyQt6 is required")
class ServiceDetailsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = dabctl.QApplication.instance() or dabctl.QApplication([])

    def setUp(self):
        with patch.object(dabctl.DABWorker, "start"):
            self.window = dabctl.DABWindow()

        self.window.audio_auto_play.setChecked(False)
        self.window.on_interfaces_changed(dabctl.TUNER_INTERFACES)
        self.properties = following_properties()
        self.window.status = dabctl.status_from_properties(self.properties)
        self.window.tabs.setCurrentWidget(self.window.services_tab)
        self.window._update_services(self.window.status)
        self.window.show_service_details()

    def tearDown(self):
        self.window.close()
        self.app.processEvents()

    def test_details_open_without_tuning_and_selection_survives_updates(self):
        with patch.object(self.window.worker, "invoke") as invoke:
            self.window.services_table.selectRow(1)
            self.window.service_details_button.click()
            self.assertEqual(self.window.service_details_name.text(), "Dlf Kultur")
            self.window._update_services(self.window.status)
            self.assertEqual(self.window._selected_table_data(self.window.services_table), 0xD220)
            invoke.assert_not_called()

    def test_live_references_update_even_on_another_tab(self):
        self.assertEqual(self.window.service_frequencies_table.model().rowCount(), 3)
        self.assertEqual(self.window.service_links_table.model().rowCount(), 3)
        self.window.tabs.setCurrentWidget(self.window.overview_tab)
        self.properties["OtherEnsembleServices"] = []
        self.properties["FrequencyInformation"] = []
        self.properties["ServiceLinks"] = []
        status = dabctl.status_from_properties(self.properties)
        self.window.on_status_changed(status, ["FrequencyInformation", "OtherEnsembleServices", "ServiceLinks"])
        self.assertEqual(self.window.service_frequencies_table.model().rowCount(), 0)
        self.assertEqual(self.window.service_links_table.model().rowCount(), 0)
        self.assertIn("No alternative", self.window.service_frequencies_note.text())
        self.assertFalse(self.window.service_frequencies_note.isHidden())

    def test_disconnect_clears_details_and_reused_id_on_new_frequency_closes_them(self):
        self.window.on_status_changed(None, [])
        self.assertEqual(self.window.service_details_name.text(), "Service unavailable")
        self.assertEqual(self.window.service_frequencies_table.model().rowCount(), 0)
        self.assertEqual(self.window.service_links_table.model().rowCount(), 0)
        self.assertFalse(self.window.service_links_note.isHidden())
        self.properties["Frequency"] = 225648
        self.window.on_status_changed(dabctl.status_from_properties(self.properties), ["Frequency", "Services"])
        self.assertTrue(self.window.service_details_dialog.isHidden())

    def test_disabled_optional_interfaces_are_explained(self):
        self.window.on_interfaces_changed([dabctl.TUNER_INTERFACE])
        self.assertTrue(self.window.service_details_logo.isHidden())
        self.assertIn("disabled", self.window.service_frequencies_note.text())
        self.assertIn("disabled", self.window.service_links_note.text())

    def test_logo_update_uses_inspected_service_instead_of_playing_service(self):
        self.window.services_table.selectRow(1)
        self.window.show_service_details()

        with tempfile.TemporaryDirectory() as directory:
            path = str(Path(directory) / "logo.png")
            pixmap = dabctl.QPixmap(128, 128)
            pixmap.fill(dabctl.Qt.GlobalColor.darkBlue)
            self.assertTrue(pixmap.save(path))
            self.properties["Services"][1][12] = path
            self.window.on_status_changed(dabctl.status_from_properties(self.properties), ["Services"])
            self.assertEqual(self.window.service_details_id, 0xD220)
            self.assertFalse(self.window.service_details_logo.pixmap().isNull())
            self.assertEqual(self.window.service_details_logo_path.text(), path)
            self.assertTrue(self.window.service_logo.pixmap().isNull())

    def test_main_window_close_also_closes_details(self):
        self.window.show()
        self.window.close()
        self.assertTrue(self.window.service_details_dialog.isHidden())


if __name__ == "__main__":
    unittest.main()
