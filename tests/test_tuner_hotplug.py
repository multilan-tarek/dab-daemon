import asyncio
import unittest
from unittest.mock import AsyncMock, Mock

from tools import dabctl


@unittest.skipUnless(dabctl.QT_AVAILABLE, "PyQt6 is required")
class TunerHotplugTests(unittest.IsolatedAsyncioTestCase):
    def setUp(self):
        self.worker = dabctl.DABWorker()
        self.path = "/de/multilan/dabdaemon/tuner0"
        self.worker.manager = Mock()
        self.worker.manager.get_tuners = AsyncMock(return_value=[self.path])
        self.worker._select_tuner = AsyncMock()
        self.worker._clear_tuner = AsyncMock()

    async def test_added_tuner_is_selected(self):
        await self.worker._refresh_tuners(select_first=True)
        self.worker._select_tuner.assert_awaited_once_with(self.path)

    async def test_removed_tuner_uses_manager_list(self):
        self.worker.tuner_path = self.path
        self.worker.tuner = Mock()
        self.worker.manager.get_tuners.return_value = []
        await self.worker._refresh_tuners(select_first=True)
        self.worker._clear_tuner.assert_awaited_once()
        self.worker._select_tuner.assert_not_awaited()

    async def test_replug_rebinds_reused_tuner_path(self):
        self.worker.tuner_path = self.path
        self.worker.tuner = Mock()
        self.worker._interfaces_removed_event(self.path, [dabctl.TUNER_INTERFACE])
        self.assertIsNone(self.worker.tuner)
        await asyncio.sleep(0)
        self.worker._select_tuner.assert_awaited_with(self.path)


if __name__ == "__main__":
    unittest.main()
