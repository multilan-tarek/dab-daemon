import os
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from tools import dabctl


def make_service(service_id, name, subchannel):
    return [service_id, name, name, 224, subchannel, True, 104, "EEP 2-A", "", "Information", [], []]


@unittest.skipUnless(dabctl.QT_AVAILABLE, "PyQt6 is required")
class ServiceLogoTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = dabctl.QApplication.instance() or dabctl.QApplication([])

    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.square_path = str(Path(self.directory.name) / "square.png")
        self.rectangle_path = str(Path(self.directory.name) / "rectangle.png")
        square = dabctl.QPixmap(128, 128)
        square.fill(dabctl.Qt.GlobalColor.darkBlue)
        square.save(self.square_path)
        rectangle = dabctl.QPixmap(320, 240)
        rectangle.fill(dabctl.Qt.GlobalColor.darkRed)
        rectangle.save(self.rectangle_path)

        with patch.object(dabctl.DABWorker, "start"):
            self.window = dabctl.DABWindow()

        self.window.audio_auto_play.setChecked(False)
        self.services = [make_service(53776, "Dlf", 10), make_service(53792, "Dlf Kultur", 11)]
        self.properties = {
            "Frequency": 178352,
            "Service": self.services[0],
            "Services": self.services,
            "EnsembleStatus": [4284, 2, 2, 0, False, False, False, 0, 0, 224, 0, False, 0],
            "ServiceLogos": [[53776, 224, 4284, [["square.png", self.square_path, "image/png", "logo_unrestricted", 128, 128]]]],
        }
        self.window.status = dabctl.status_from_properties(self.properties)

    def tearDown(self):
        self.window.close()
        self.app.processEvents()
        self.directory.cleanup()

    def test_square_logo_in_overview_and_services(self):
        self.window._update_overview(self.window.status)
        self.window._update_services(self.window.status)
        pixmap = self.window.service_logo.pixmap()
        self.assertFalse(pixmap.isNull())
        self.assertEqual(pixmap.width(), pixmap.height())

        model = self.window.services_table.model()
        decoration = dabctl.Qt.ItemDataRole.DecorationRole
        self.assertIsNotNone(model.data(model.index(0, 0), decoration))
        self.assertIsNone(model.data(model.index(1, 0), decoration))
        self.assertEqual(model.row_user_data(0), 53776)
        self.assertEqual(model.data(model.index(0, 1)), "Dlf")

    def test_wrong_service_and_ensemble_are_excluded(self):
        logos = self.window.status["service_logos"]
        self.assertEqual(dabctl.square_logo_candidates(logos, 53792, 4284, 224), [])
        self.assertEqual(dabctl.square_logo_candidates(logos, 53776, 4285, 224), [])
        self.assertEqual(dabctl.square_logo_candidates(logos, 53776, 4284, 225), [])

    def test_square_resolution_and_rectangle_filter(self):
        logos = self.window.status["service_logos"]
        logos[0]["multimedia"].extend([
            {"url": "small.png", "path": "", "mime_type": "image/png", "type": "logo_colour_square", "width": 0, "height": 0},
            {"url": "wide.png", "path": "", "mime_type": "image/png", "type": "logo_colour_rectangle", "width": 112, "height": 32},
        ])
        candidates = dabctl.square_logo_candidates(logos, 53776, 4284, 224)
        self.assertEqual([item["url"] for item in candidates], ["square.png", "small.png"])

    def test_rectangle_pixels_are_rejected(self):
        self.assertTrue(self.window._read_logo(self.rectangle_path).isNull())

    def test_missing_file_and_service_switch_clear_logo(self):
        self.window._update_overview(self.window.status)
        self.window.status["service"] = self.services[1]
        self.window._refresh_service_logos()
        self.assertEqual(self.window.service_logo.text(), "No logo")
        Path(self.square_path).unlink()
        self.window.status["service"] = self.services[0]
        self.window._refresh_service_logos()
        self.assertEqual(self.window.service_logo.text(), "No logo")

    def test_property_updates_replace_logo_catalog(self):
        updated = dabctl.update_status_from_properties({"ServiceLogos": []}, self.window.status, {"ServiceLogos"})
        self.assertEqual(updated["service_logos"], [])
        self.assertEqual(self.window.status["service_logos"][0]["service_id"], 53776)

    def test_broadcast_asset_fallback_requires_sid_and_name(self):
        assets = [
            [1, "d210_Dlf_128x128.png", self.square_path, "image/png"],
            [2, "d210_Nachrichten_128x128.png", self.square_path, "image/png"],
            [3, "d220_Dlf_128x128.png", self.square_path, "image/png"],
            [4, "d210_Dlf_320x240.png", self.rectangle_path, "image/png"],
        ]
        candidates = dabctl.asset_logo_candidates(assets, self.services[0])
        self.assertEqual([item["url"] for item in candidates], ["d210_Dlf_128x128.png"])
        self.window.status["service_logos"] = []
        self.window.status["spi_assets"] = assets
        self.window._refresh_service_logos()
        self.assertFalse(self.window.service_logo.pixmap().isNull())

    def test_daemon_logo_path_in_overview_and_services(self):
        self.properties["Service"] = self.services[0] + [self.square_path]
        self.properties["Services"] = [self.services[0] + [self.square_path], self.services[1] + [""]]
        self.properties["ServiceLogos"] = []
        status = dabctl.status_from_properties(self.properties)
        self.window.status = status
        self.window._update_overview(status)
        self.window._update_services(status)
        self.assertFalse(self.window.service_logo.pixmap().isNull())
        self.assertEqual(self.window.logo_path_value.text(), self.square_path)
        self.assertEqual(self.window.service_logo.toolTip(), self.square_path)
        model = self.window.services_table.model()
        self.assertEqual(model.data(model.index(0, 0), dabctl.Qt.ItemDataRole.ToolTipRole), self.square_path)
        self.assertEqual(dabctl.format_service(status["service"])["logo_path"], self.square_path)
        updated = dabctl.update_status_from_properties({"Services": self.services, "Service": self.services[0]}, status, {"Services", "Service"})
        self.assertEqual(updated["logo_paths"], {})
        self.assertEqual(status["logo_paths"], {53776: self.square_path})


if __name__ == "__main__":
    unittest.main()
