#!/usr/bin/env python3
from __future__ import annotations

import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ci_result  # noqa: E402


def needs(docs_only="false", detect_result="success", heavy_result="success"):
    result = {
        "detect": {
            "result": detect_result,
            "outputs": {} if docs_only is None else {"docs_only": docs_only},
        },
        "tests": {"result": heavy_result},
        "linux-packages": {"result": heavy_result},
        "linux-distros": {"result": heavy_result},
    }
    return result


class CIResultTests(unittest.TestCase):
    def test_full_run_success(self):
        self.assertEqual(ci_result.check_needs(needs()), [])

    def test_docs_only_all_skipped(self):
        self.assertEqual(
            ci_result.check_needs(needs("true", heavy_result="skipped")), []
        )

    def test_docs_only_with_running_job_fails(self):
        self.assertTrue(
            ci_result.check_needs(
                needs("true", heavy_result="skipped")
                | {"tests": {"result": "success"}}
            )
        )

    def test_full_run_requires_every_job_success(self):
        for outcome in ("skipped", "failure", "cancelled"):
            with self.subTest(outcome=outcome):
                self.assertTrue(
                    ci_result.check_needs(
                        needs() | {"linux-packages": {"result": outcome}}
                    )
                )

    def test_detection_must_succeed(self):
        self.assertTrue(
            ci_result.check_needs(
                needs(detect_result="failure", heavy_result="skipped")
            )
        )
        self.assertTrue(
            ci_result.check_needs(
                needs(docs_only=None, heavy_result="skipped")
            )
        )
        self.assertTrue(ci_result.check_needs(needs(docs_only="maybe")))
        self.assertTrue(
            ci_result.check_needs(needs(detect_result="cancelled"))
        )

    def test_missing_or_empty_context_fails(self):
        self.assertTrue(ci_result.check_needs([]))
        self.assertTrue(ci_result.check_needs({}))
        self.assertTrue(
            ci_result.check_needs({"detect": {"result": "success", "outputs": {"docs_only": "true"}}})
        )


if __name__ == "__main__":
    unittest.main()
