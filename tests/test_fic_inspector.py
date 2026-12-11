import asyncio
import os
import unittest
from unittest.mock import AsyncMock, patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from tools import dabctl


def figure(sequence, value="64", subchannel=10, fig_type=0, extension=1):
    return dabctl.format_fic_figure([
        sequence, 1792100000000 + sequence, fig_type, extension, 0, "Subchannels", "Decoded",
        [5, 1, subchannel << 2, 0, 0x84, int(value)],
        [["Type", str(fig_type)], [f"SubCh[{subchannel}].Bitrate kbit/s", value]],
    ])


class FICFormatTests(unittest.TestCase):
    def test_wire_data_and_subject_identity(self):
        first = figure(1)
        self.assertEqual(first["data"], bytes([5, 1, 40, 0, 0x84, 64]))
        self.assertEqual(dabctl.fic_figure_key(first), dabctl.fic_figure_key(figure(2, "96")))
        self.assertNotEqual(dabctl.fic_figure_key(first), dabctl.fic_figure_key(figure(2, subchannel=11)))
        other_scope = dict(first, flags=0x80)
        self.assertNotEqual(dabctl.fic_figure_key(first), dabctl.fic_figure_key(other_scope))
        self.assertIn("0000  05 01 28 00 84 40", dabctl.fic_hex_dump(first["data"]))
        self.assertIn("0000", dabctl.fic_hex_dump(b"a\x00"))
        self.assertTrue(dabctl.fic_hex_dump(b"a\x00").endswith("a."))

    def test_revision_is_additive_and_absent_for_older_daemons(self):
        self.assertIsNone(dabctl.status_from_properties({})["fic_revision"])
        status = dabctl.status_from_properties({"FICRevision": 20})
        updated = dabctl.update_status_from_properties({"FICRevision": 23}, status, ["FICRevision"])
        self.assertEqual(updated["fic_revision"], 23)
        self.assertEqual(status["fic_revision"], 20)


@unittest.skipUnless(dabctl.QT_AVAILABLE, "PyQt6 is required")
class FICDisplayTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = dabctl.QApplication.instance() or dabctl.QApplication([])

    def setUp(self):
        with patch.object(dabctl.DABWorker, "start"):
            self.window = dabctl.DABWindow()
        self.window.fic_timer.stop()
        self.window.audio_auto_play.setChecked(False)
        self.window.on_tuner_changed("/tuner0")
        self.window.on_interfaces_changed(dabctl.TUNER_INTERFACES)
        self.window.on_status_changed(dabctl.status_from_properties({"FICRevision": 0}), [])
        self.window.tabs.setCurrentWidget(self.window.fic_tab)

    def tearDown(self):
        self.window.close()
        self.app.processEvents()

    def load(self, figures, generation=1, oldest=1, revision=None, **overrides):
        if revision is None:
            revision = figures[-1]["sequence"] if figures else oldest - 1
        data = dict(path="/tuner0", view_epoch=self.window.fic_view_epoch, generation=generation,
                    oldest=oldest, revision=revision, figures=figures)
        data.update(overrides)
        self.window.on_fic_loaded(data)

    def test_filters_fields_raw_and_same_subject_comparison(self):
        self.load([figure(1), figure(2, subchannel=11), figure(3, "96")])
        self.assertEqual(self.window.fic_history_table.model().rowCount(), 3)
        self.assertEqual(self.window.fic_previous[3]["sequence"], 1)
        rows = self.window.fic_fields_table.model().rows
        self.assertIn(["SubCh[10].Bitrate kbit/s", "64", "96", "Changed"], rows)
        self.assertIn("compared with #1", self.window.fic_comparison.text())
        self.assertIn("Changed offsets: 0005", self.window.fic_raw.toPlainText())
        self.window.fic_search.setText("SubCh[11]")
        self.assertEqual(self.window.fic_history_table.model().rowCount(), 1)
        self.window.fic_search.clear()
        self.window.fic_extension_filter.setCurrentIndex(self.window.fic_extension_filter.findData(2))
        self.assertEqual(self.window.fic_history_table.model().rowCount(), 0)
        self.assertEqual(self.window.fic_raw.toPlainText(), "")
        self.window.fic_extension_filter.setCurrentIndex(0)
        self.window.fic_type_filter.setCurrentIndex(self.window.fic_type_filter.findData(255))
        self.assertEqual(self.window.fic_history_table.model().rowCount(), 0)

    def test_pause_clear_and_old_in_flight_response(self):
        self.load([figure(1), figure(2)], revision=10)
        epoch = self.window.fic_view_epoch
        self.window.fic_pause_button.setChecked(True)
        self.load([figure(3)])
        self.assertEqual(self.window.fic_sequence, 2)
        with patch.object(self.window.worker, "invoke") as invoke:
            self.window.fic_pause_button.setChecked(False)
            invoke.assert_called_with("load_fic", 2, epoch)
        self.window.clear_fic_view()
        self.assertEqual(self.window.fic_sequence, 10)
        self.assertEqual(self.window.fic_figures, [])
        self.load([figure(3)], view_epoch=epoch)
        self.assertEqual(self.window.fic_figures, [])
        self.load([figure(11)], oldest=4)
        self.assertEqual([item["sequence"] for item in self.window.fic_figures], [11])
        self.assertEqual(self.window.fic_missed, 0)

    def test_generation_tuner_and_frequency_changes(self):
        self.load([figure(1), figure(2)])
        self.load([figure(20)], generation=2, oldest=20)
        self.assertEqual([item["sequence"] for item in self.window.fic_figures], [20])
        self.assertIsNone(self.window.fic_previous[20])
        self.load([figure(21)], path="/tuner1")
        self.assertEqual(self.window.fic_sequence, 20)
        self.window.on_status_changed(dabctl.status_from_properties({"Frequency": 178352, "FICRevision": 21}), ["Frequency"])
        self.assertEqual(self.window.fic_figures, [])
        self.load([figure(22)], generation=3, oldest=22)
        self.window.on_tuner_changed("/tuner1")
        self.assertEqual(self.window.fic_figures, [])
        self.assertEqual(self.window.fic_sequence, 0)

    def test_duplicate_page_does_not_skip_unfetched_records(self):
        self.load([figure(1), figure(2)], revision=10)
        self.load([figure(1), figure(2)], revision=12)
        self.assertEqual(self.window.fic_sequence, 2)
        self.load([figure(3), figure(4)], revision=12)
        self.assertEqual([item["sequence"] for item in self.window.fic_figures], [1, 2, 3, 4])
        self.assertEqual(self.window.fic_sequence, 4)

    def test_buffer_gap_bounds_and_selection_preserved(self):
        self.load([figure(1), figure(2)])
        self.window.fic_history_table.selectRow(0)
        self.load([figure(3)])
        self.assertEqual(self.window._selected_table_data(self.window.fic_history_table)["sequence"], 1)
        self.load([figure(10)], oldest=10)
        self.assertEqual(self.window.fic_missed, 6)
        self.assertIn("6 missed", self.window.fic_count.text())
        self.load([figure(index) for index in range(11, 2111)], oldest=10)
        self.assertEqual(len(self.window.fic_figures), 2048)
        self.assertFalse(any(item["sequence"] == 1 for item in self.window.fic_figures))
        self.assertIsNone(self.window.fic_previous[self.window.fic_figures[0]["sequence"]])

    def test_older_daemon_hides_inspector(self):
        index = self.window.tabs.indexOf(self.window.fic_tab)
        self.assertTrue(self.window.tabs.isTabVisible(index))
        self.window.on_status_changed(dabctl.status_from_properties({}), [])
        self.assertFalse(self.window.tabs.isTabVisible(index))
        with patch.object(self.window.worker, "invoke") as invoke:
            self.window._request_fic_load()
            invoke.assert_not_called()

    def test_worker_discards_result_after_tuner_change(self):
        async def check():
            worker = self.window.worker
            diagnostics = AsyncMock()
            worker.cache = {"FICRevision": 2}
            worker.tuner_path = "/tuner0"

            async def fetch(since, limit):
                worker.tuner_path = "/tuner1"
                return [1, 1, 2, []]

            diagnostics.call_get_fic_figures.side_effect = fetch
            with patch.object(worker, "_feature_interface", return_value=diagnostics), patch.object(worker, "fic_loaded") as loaded:
                await worker._action_load_fic(0, 1)
                loaded.emit.assert_not_called()
                diagnostics.call_get_fic_figures.assert_awaited_once_with(0, 512)
        asyncio.run(check())


if __name__ == "__main__":
    unittest.main()
