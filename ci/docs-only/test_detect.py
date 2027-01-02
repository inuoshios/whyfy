#!/usr/bin/env python3
from __future__ import annotations

import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import detect  # noqa: E402

ZERO = "0" * 40


class Repo:
    def __init__(self, root: Path):
        self.root = root
        self.env = os.environ.copy()
        self.env.update(
            {
                "GIT_CONFIG_GLOBAL": os.devnull,
                "GIT_CONFIG_NOSYSTEM": "1",
                "GIT_AUTHOR_NAME": "Test",
                "GIT_AUTHOR_EMAIL": "test@example.invalid",
                "GIT_COMMITTER_NAME": "Test",
                "GIT_COMMITTER_EMAIL": "test@example.invalid",
            }
        )
        self.git("init", "-q")

    def git(self, *args) -> str:
        proc = subprocess.run(
            ["git", *args],
            cwd=self.root,
            env=self.env,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            check=True,
        )
        return proc.stdout.decode().strip()

    def write(self, path: str, content: str = "x\n") -> None:
        target = self.root / path
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(content)

    def commit(self, message: str = "commit") -> str:
        self.git("add", "-A")
        self.git("commit", "-q", "-m", message)
        return self.git("rev-parse", "HEAD")


def make_repo(tmp: str, files=None) -> Repo:
    repo = Repo(Path(tmp))
    files = files or {
        "code.blood": "code\n",
        "README.md": "readme\n",
        "docs/guide.md": "guide\n",
        ".github/CODEOWNERS": "* @owner\n",
    }
    for path, content in files.items():
        repo.write(path, content)
    repo.commit("base")
    return repo


class DetectTests(unittest.TestCase):
    def test_docs_only_allow_list(self):
        with tempfile.TemporaryDirectory() as tmp:
            repo = make_repo(tmp)
            base = repo.git("rev-parse", "HEAD")
            repo.write("README.md", "updated\n")
            repo.write("INSTALL.md", "install\n")
            repo.write("docs/guide.md", "updated\n")
            repo.write(".github/CODEOWNERS", "* @other\n")
            head = repo.commit("docs")
            self.assertTrue(
                detect.detect_docs_only("pull_request", base, head, "", "", repo.root)
            )

    def test_docs_plus_code(self):
        with tempfile.TemporaryDirectory() as tmp:
            repo = make_repo(tmp)
            base = repo.git("rev-parse", "HEAD")
            repo.write("README.md", "updated\n")
            repo.write("code.blood", "changed\n")
            head = repo.commit("mixed")
            self.assertFalse(
                detect.detect_docs_only("pull_request", base, head, "", "", repo.root)
            )

    def test_code_renamed_to_docs(self):
        with tempfile.TemporaryDirectory() as tmp:
            repo = make_repo(tmp)
            base = repo.git("rev-parse", "HEAD")
            repo.git("mv", "code.blood", "docs/code.md")
            head = repo.commit("rename")
            self.assertFalse(
                detect.detect_docs_only("pull_request", base, head, "", "", repo.root)
            )

    def test_deleted_code_file(self):
        with tempfile.TemporaryDirectory() as tmp:
            repo = make_repo(tmp)
            base = repo.git("rev-parse", "HEAD")
            repo.git("rm", "-q", "code.blood")
            head = repo.commit("delete")
            self.assertFalse(
                detect.detect_docs_only("pull_request", base, head, "", "", repo.root)
            )

    def test_deleted_docs_file_still_runs_full_ci(self):
        with tempfile.TemporaryDirectory() as tmp:
            repo = make_repo(tmp)
            base = repo.git("rev-parse", "HEAD")
            repo.git("rm", "-q", "docs/guide.md")
            head = repo.commit("delete docs")
            self.assertFalse(
                detect.detect_docs_only("pull_request", base, head, "", "", repo.root)
            )

    def test_license_only(self):
        with tempfile.TemporaryDirectory() as tmp:
            repo = make_repo(tmp)
            base = repo.git("rev-parse", "HEAD")
            repo.write("LICENSE", "license\n")
            head = repo.commit("license")
            self.assertFalse(
                detect.detect_docs_only("pull_request", base, head, "", "", repo.root)
            )

    def test_workflow_only(self):
        with tempfile.TemporaryDirectory() as tmp:
            repo = make_repo(tmp)
            base = repo.git("rev-parse", "HEAD")
            repo.write(".github/workflows/ci.yml", "name: CI\n")
            head = repo.commit("workflow")
            self.assertFalse(
                detect.detect_docs_only("pull_request", base, head, "", "", repo.root)
            )

    def test_explicitly_not_docs(self):
        paths = [
            "packaging/linux/control",
            "install/install.sh",
            "scripts/build.sh",
            "sub/README.md",
            "docs.txt",
            ".github/actions/setup-blood/action.yml",
        ]
        for path in paths:
            with self.subTest(path=path), tempfile.TemporaryDirectory() as tmp:
                repo = make_repo(tmp)
                base = repo.git("rev-parse", "HEAD")
                repo.write(path, "changed\n")
                head = repo.commit("non-docs")
                self.assertFalse(
                    detect.detect_docs_only(
                        "pull_request", base, head, "", "", repo.root
                    )
                )

    def test_filenames_with_spaces_and_newlines(self):
        with tempfile.TemporaryDirectory() as tmp:
            repo = make_repo(tmp)
            base = repo.git("rev-parse", "HEAD")
            repo.write("docs/with space.md", "space\n")
            repo.write("docs/line\nbreak.md", "newline\n")
            head = repo.commit("weird docs")
            self.assertTrue(
                detect.detect_docs_only("pull_request", base, head, "", "", repo.root)
            )
            repo.write("code\nbreak.blood", "code\n")
            head2 = repo.commit("weird code")
            self.assertFalse(
                detect.detect_docs_only("pull_request", head, head2, "", "", repo.root)
            )

    def test_empty_diff(self):
        with tempfile.TemporaryDirectory() as tmp:
            repo = make_repo(tmp)
            base = repo.git("rev-parse", "HEAD")
            repo.git("commit", "-q", "--allow-empty", "-m", "empty")
            empty_head = repo.git("rev-parse", "HEAD")
            self.assertFalse(
                detect.detect_docs_only(
                    "pull_request", base, empty_head, "", "", repo.root
                )
            )
            self.assertFalse(
                detect.detect_docs_only("push", "", "", base, base, repo.root)
            )

    def test_missing_base(self):
        with tempfile.TemporaryDirectory() as tmp:
            repo = make_repo(tmp)
            head = repo.git("rev-parse", "HEAD")
            for base in ("", ZERO, "a" * 40, "not-a-sha"):
                with self.subTest(base=base):
                    self.assertFalse(
                        detect.detect_docs_only(
                            "pull_request", base, head, "", "", repo.root
                        )
                    )
            self.assertFalse(
                detect.detect_docs_only(
                    "pull_request", "", head, "", "", Path(tmp) / "missing"
                )
            )
            self.assertFalse(
                detect.detect_docs_only("push", "", "", ZERO, head, repo.root)
            )

    def test_push_range_docs_only(self):
        with tempfile.TemporaryDirectory() as tmp:
            repo = make_repo(tmp)
            before = repo.git("rev-parse", "HEAD")
            repo.write("docs/guide.md", "updated\n")
            after = repo.commit("docs")
            self.assertTrue(
                detect.detect_docs_only("push", "", "", before, after, repo.root)
            )

    def test_push_merge_commit(self):
        with tempfile.TemporaryDirectory() as tmp:
            repo = make_repo(tmp)
            before = repo.git("rev-parse", "HEAD")
            default = repo.git("symbolic-ref", "--short", "HEAD")
            repo.git("checkout", "-q", "-b", "feature")
            repo.write("docs/merged.md", "merged\n")
            repo.commit("feature docs")
            repo.git("checkout", "-q", default)
            repo.git("merge", "-q", "--no-ff", "--no-edit", "feature")
            merge_docs = repo.git("rev-parse", "HEAD")
            self.assertTrue(
                detect.detect_docs_only("push", "", "", before, merge_docs, repo.root)
            )

            repo.git("checkout", "-q", "-b", "code-feature")
            repo.write("code.blood", "merged code\n")
            repo.commit("feature code")
            repo.git("checkout", "-q", default)
            repo.git("merge", "-q", "--no-ff", "--no-edit", "code-feature")
            merge_code = repo.git("rev-parse", "HEAD")
            self.assertFalse(
                detect.detect_docs_only(
                    "push", "", "", merge_docs, merge_code, repo.root
                )
            )

    def test_push_new_branch_and_zero_before(self):
        with tempfile.TemporaryDirectory() as tmp:
            repo = make_repo(tmp)
            before = repo.git("rev-parse", "HEAD")
            repo.write("docs/new.md", "new\n")
            after = repo.commit("new branch docs")
            self.assertFalse(
                detect.detect_docs_only("push", "", "", ZERO, after, repo.root)
            )
            self.assertFalse(
                detect.detect_docs_only("push", "", "", before, ZERO, repo.root)
            )

    def test_workflow_dispatch_runs_full_ci(self):
        with tempfile.TemporaryDirectory() as tmp:
            repo = make_repo(tmp)
            base = repo.git("rev-parse", "HEAD")
            repo.write("docs/guide.md", "updated\n")
            head = repo.commit("docs")
            self.assertFalse(
                detect.detect_docs_only(
                    "workflow_dispatch", base, head, base, head, repo.root
                )
            )

    def test_other_event_or_failed_detection(self):
        with tempfile.TemporaryDirectory() as tmp:
            repo = make_repo(tmp)
            base = repo.git("rev-parse", "HEAD")
            repo.write("docs/guide.md", "updated\n")
            head = repo.commit("docs")
            for event in ("schedule", "", "pull_request_target"):
                with self.subTest(event=event):
                    self.assertFalse(
                        detect.detect_docs_only(
                            event, base, head, base, head, repo.root
                        )
                    )
        with tempfile.TemporaryDirectory() as not_repo:
            self.assertFalse(
                detect.detect_docs_only(
                    "pull_request", "a" * 40, "b" * 40, "", "", not_repo
                )
            )


if __name__ == "__main__":
    unittest.main()
