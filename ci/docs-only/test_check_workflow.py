#!/usr/bin/env python3
from __future__ import annotations

import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import check_workflow  # noqa: E402


def workflow(
    needs="- detect\n      - tests",
    if_line="    if: always()",
    jobs='  detect:\n    runs-on: ubuntu-24.04\n  tests:\n    runs-on: ubuntu-24.04\n  ci-result:',
    needs_key="    needs:\n      ",
):
    lines = [
        "name: CI",
        "on:",
        "  pull_request:",
        "jobs:",
        jobs,
    ]
    if if_line:
        lines.append(if_line)
    if needs_key == "    needs: ":
        lines.append("    needs: " + needs)
    else:
        lines.append(needs_key + needs)
    lines.extend(
        [
            "    runs-on: ubuntu-24.04",
            "    steps:",
            "      - run: echo ok",
        ]
    )
    return "\n".join(lines) + "\n"


class CheckWorkflowTests(unittest.TestCase):
    def test_valid_workflow(self):
        self.assertEqual(check_workflow.check_workflow(workflow()), [])

    def test_missing_job_in_needs(self):
        errors = check_workflow.check_workflow(workflow(needs="- detect"))
        self.assertTrue(any("missing from CI result needs: tests" in e for e in errors))

    def test_unknown_job_in_needs(self):
        errors = check_workflow.check_workflow(
            workflow(needs="- detect\n      - tests\n      - ghost")
        )
        self.assertTrue(any("unknown jobs: ghost" in e for e in errors))

    def test_duplicate_job_in_needs(self):
        errors = check_workflow.check_workflow(
            workflow(needs="- detect\n      - tests\n      - tests")
        )
        self.assertTrue(any("duplicate jobs" in e for e in errors))

    def test_quoted_job_ids(self):
        text = workflow(
            jobs=(
                '  "detect":\n    runs-on: ubuntu-24.04\n'
                "  'tests':\n    runs-on: ubuntu-24.04\n"
                '  "ci-result":'
            ),
            needs='- "detect"\n      - \'tests\'',
        )
        self.assertEqual(check_workflow.check_workflow(text), [])
        flow = workflow(
            jobs=(
                '  "detect":\n    runs-on: ubuntu-24.04\n'
                "  'tests':\n    runs-on: ubuntu-24.04\n"
                '  "ci-result":'
            ),
            needs='["detect", \'tests\']',
            needs_key="    needs: ",
        )
        self.assertEqual(check_workflow.check_workflow(flow), [])

    def test_missing_or_wrong_always_if(self):
        for if_line in ("", "    if: success()", "    if: ${{ success() }}"):
            with self.subTest(if_line=if_line):
                errors = check_workflow.check_workflow(
                    workflow(if_line=if_line)
                )
                self.assertTrue(any("lacks if: always()" in e for e in errors))
        for if_line in ("    if: ${{ always() }}", "    if: 'always()'"):
            with self.subTest(if_line=if_line):
                self.assertEqual(
                    check_workflow.check_workflow(workflow(if_line=if_line)), []
                )

    def test_rejects_unparseable_or_unquoted_bad_job_lines(self):
        bad_jobs = [
            "  bad job:\n    runs-on: ubuntu-24.04\n  ci-result:",
            "  bad: value\n  ci-result:",
        ]
        for jobs in bad_jobs:
            with self.subTest(jobs=jobs):
                errors = check_workflow.check_workflow(workflow(jobs=jobs))
                self.assertTrue(any("cannot parse job line" in e for e in errors))


if __name__ == "__main__":
    unittest.main()
