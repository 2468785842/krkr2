import contextlib
import importlib.util
import io
from pathlib import Path
import unittest
from unittest.mock import Mock


ROOT = Path(__file__).resolve().parents[2]


def load(path):
    spec = importlib.util.spec_from_file_location("policy", ROOT / path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class CachePolicyTest(unittest.TestCase):
    def test_review_protects_new_and_non_vcpkg_packages(self):
        inventory = load("scripts/nuget_inventory.py")
        versions = [dict(name="1-vcpkg" + str(i) * 64,
                         created_at=f"2025-01-0{i}T00:00:00Z") for i in range(1, 7)]
        versions.append(dict(name="1.2.3", created_at="2024-01-01T00:00:00Z"))
        self.assertCountEqual(inventory.review(versions, "2025-01-03"), versions[:2])
        self.assertCountEqual(inventory.review(versions, "2026-01-01"), versions[:3])

    def test_quota_keeps_reads_and_skips_writes(self):
        feed = load(".github/actions/setup-vcpkg/check_feed.py")
        for status, body, expected in [(403, b"billing limit", "read"),
                                       (302, b"", "readwrite")]:
            connection = Mock()
            index = io.BytesIO(b'{"versions":["1.0"]}')
            index.status = 200
            connection.getresponse.side_effect = [index, Mock(status=status, read=lambda n: body)]
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(feed.check(connection, "owner", "auth", "arm64-osx",
                                        "readwrite"), expected)
            self.assertEqual(connection.request.call_count, 2)
