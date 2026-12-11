import os
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from tools import dabctl


def unicode_properties():
    names = ["\u2067ABC שלום\u2069", "Bär & 🎵", "Cafe\u0301 東京", "<b>Radio</b>"]
    services = [[0xD210 + index * 16, name, "Short", 0xE0, 10 + index, True, 104, "EEP 2-A", "", "", [], [], ""] for index, name in enumerate(names)]
    return {
        "Services": services,
        "Service": services[0],
        "Frequency": 178352,
        "Ensemble": ["5C", "Réseau 東京", "Réseau"],
        "EnsembleStatus": [0x10BC, 4, 4, 0, False, False, False, 0, 0, 0xE0, 0, False, 0],
        "ScanResults": [["5C", 178352, 0x10BC, 0xE0, "Réseau 東京", "Réseau", services]],
    }


class UnicodeStatusTests(unittest.TestCase):
    def test_direction_markers_do_not_change_service_sort_order(self):
        properties = unicode_properties()
        status = dabctl.status_from_properties(properties)
        self.assertEqual([service[0] for service in status["services"]], [0xD240, 0xD210, 0xD220, 0xD230])
        self.assertEqual(status["service"][1], "\u2067ABC שלום\u2069")
        self.assertEqual(status["scan_results"][0]["services"][2]["label"], "Cafe\u0301 東京")
        updated = dabctl.update_status_from_properties(properties, status, ["Services"])
        self.assertEqual(updated["services"], status["services"])


@unittest.skipUnless(dabctl.QT_AVAILABLE, "PyQt6 is required")
class UnicodeDisplayTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = dabctl.QApplication.instance() or dabctl.QApplication([])

    def setUp(self):
        with patch.object(dabctl.DABWorker, "start"):
            self.window = dabctl.DABWindow()

        self.window.audio_auto_play.setChecked(False)
        self.window.status = dabctl.status_from_properties(unicode_properties())

    def tearDown(self):
        self.window.close()
        self.app.processEvents()

    def test_overview_services_details_and_epg_keep_complete_unicode_names(self):
        status = self.window.status
        self.window._update_overview(status)
        self.window._update_services(status)
        self.window._update_epg_service_filter(status["services"])
        self.assertIn("\u2067ABC שלום\u2069", self.window.service_value.text())
        self.assertIn("Réseau 東京", self.window.ensemble_value.text())
        self.assertEqual(self.window.service_value.textFormat(), dabctl.Qt.TextFormat.PlainText)
        self.assertEqual(self.window.ensemble_value.textFormat(), dabctl.Qt.TextFormat.PlainText)
        model = self.window.services_table.model()
        self.assertEqual(model.data(model.index(3, 1)), "Cafe\u0301 東京")
        self.assertEqual(model.data(model.index(3, 1), dabctl.Qt.ItemDataRole.ToolTipRole), "Cafe\u0301 東京")
        self.window.services_table.selectRow(1)
        self.window.show_service_details()
        self.assertEqual(self.window.service_details_name.text(), "\u2067ABC שלום\u2069")
        index = self.window.epg_service_combo.findData(0xD210)
        self.assertIn("\u2067ABC שלום\u2069", self.window.epg_service_combo.itemText(index))

    def test_label_markup_is_literal_and_scan_names_are_preserved(self):
        status = self.window.status
        status["service"] = next(service for service in status["services"] if service[0] == 0xD240)
        self.window._update_overview(status)
        self.assertIn("<b>Radio</b>", self.window.service_value.text())
        self.assertEqual(self.window.service_value.textFormat(), dabctl.Qt.TextFormat.PlainText)
        self.window._update_scan(status)
        ensemble = self.window.scan_results.topLevelItem(0)
        self.assertEqual(ensemble.text(0), "Réseau 東京")
        self.assertEqual(ensemble.child(2).text(0), "Cafe\u0301 東京")


if __name__ == "__main__":
    unittest.main()
