#!/usr/bin/env python3
# TuxBlox - Linux Compatibility Layer for the Roblox Engine
# Copyright (C) 2026 TuxBlox Developers
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program. If not, see <https://www.gnu.org/licenses/>.

import importlib.util
import json
import subprocess
import sys
import tempfile
from pathlib import Path

SCRIPT = Path(__file__).resolve().parent / "triage-issue.py"


# hyphenated filename, so load it by path
def loadTriage():
    spec = importlib.util.spec_from_file_location("triage", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


triage = loadTriage()
parseSections = triage.parseSections
checkboxState = triage.checkboxState
countWords = triage.countWords
countTitleWords = triage.countTitleWords
stripQuoted = triage.stripQuoted
evaluate = triage.evaluate
renderComment = triage.renderComment
shouldSkip = triage.shouldSkip
MARKER = triage.MARKER

CHECKLIST = (
    "- [x] I am on the latest version of TuxBlox, and the bug still happens.\n"
    "- [x] I have searched for existing open issues and I confirm this hasn't already been reported.\n"
    "- [ ] I agree I checked off every box without reading them.\n"
    "- [ ] I used help from Generative AI to create this issue."
)

LONG_PROSE = "The launcher window opens and then closes again after about two seconds, every single time."

GOOD_TITLE = "Launcher closes itself a few seconds after opening"

FIELDS = [
    ("Checklist", CHECKLIST),
    ("What happened", LONG_PROSE),
    ("What you expected to happen", LONG_PROSE),
    ("Steps to reproduce", "1. Open the launcher\n2. Watch it close"),
    ("TuxBlox version and channel", "3.12.15.4-stable"),
    ("How do you use TuxBlox?", "Native binary"),
    ("Linux distribution and version", "Arch Linux (rolling)"),
    ("Kernel version", "6.10.4-arch1-1"),
    ("GPU and driver version", "AMD Radeon RX 6700 XT, Mesa 24.2"),
    ("Desktop environment and version", "KDE Plasma 6.8"),
    ("Display server", "Wayland"),
    ("Logs", "the launcher wrote no log at all"),
    ("Screenshots or video", "_No response_"),
    ("Additional context", "_No response_"),
]

GOOD_BODY = "\n\n".join(f"### {name}\n\n{value}" for name, value in FIELDS) + "\n"


def withField(body, heading, value):
    out = []
    skipping = False
    for line in body.split("\n"):
        if line.startswith("### "):
            skipping = line[4:].strip() == heading
            out.append(line)
            if skipping:
                out.extend(["", value])
            continue
        if not skipping:
            out.append(line)
    return "\n".join(out)


def testParsing():
    body = "### What happened\r\n\r\nit broke\r\n\r\n### Kernel version\r\n\r\n6.1.0\r\n"
    s = parseSections(body)
    assert s["What happened"] == "it broke", s
    assert s["Kernel version"] == "6.1.0", s

    assert parseSections("### GPU and driver version \n\nnvidia\n")["GPU and driver version"] == "nvidia"
    assert parseSections("no headings at all") == {}
    assert parseSections("### Additional context\n\n_No response_\n")["Additional context"] == "_No response_"


def testCheckboxState():
    body = "### Checklist\r\n\r\n- [x] I am on the latest version of TuxBlox, and the bug still happens.\r\n- [ ] I agree I checked off every box without reading them.\r\n"
    assert checkboxState(body, "latest version") is True
    assert checkboxState(body, "without reading them") is False
    assert checkboxState(body, "wording that no longer exists") is None
    assert checkboxState("", "latest version") is None


def testWordCounts():
    assert countWords("one two three") == 3
    assert countWords("") == 0
    assert countWords("_No response_") == 2

    assert countTitleWords("bug") == 1
    assert countTitleWords("camera issue") == 2
    assert countTitleWords("camera-issue") == 2
    assert countTitleWords("[BUG] crash") == 1
    assert countTitleWords("[BUG][Studio] crash") == 1
    assert countTitleWords("Cannot log in to studio") == 5


def testStripQuoted():
    assert "pls" not in stripQuoted('Launcher logs "pls fix" on startup')
    assert "pls" not in stripQuoted("Launcher logs `pls fix` on startup")
    assert "pls" in stripQuoted("doesn't work pls")
    assert "pls" in stripQuoted("annoying bug pls fix")


def testCleanIssue():
    assert evaluate(GOOD_TITLE, GOOD_BODY) == ("clean", [])


def testCloseTier():
    v, b = evaluate("bug", GOOD_BODY)
    assert v == "close" and b == ["Issue title too short or isn't helpful"], (v, b)

    assert evaluate("annoying bug pls fix", GOOD_BODY)[0] == "close"
    assert evaluate('Launcher logs "pls fix" on startup', GOOD_BODY) == ("clean", [])
    assert evaluate("[BUG] crash", GOOD_BODY)[0] == "close"

    v, b = evaluate(GOOD_TITLE, GOOD_BODY.replace("- [x] I am on the latest", "- [ ] I am on the latest"))
    assert b == ["Issue isn't based on the latest version of TuxBlox"], b

    v, b = evaluate(GOOD_TITLE, GOOD_BODY.replace("- [ ] I agree", "- [x] I agree"))
    assert b == ["Checklist has every box checked off and was not read"], b


def testCheckboxFailsOpen():
    stripped = GOOD_BODY.replace("I am on the latest version of TuxBlox, and the bug still happens.", "Some future rewording")
    assert evaluate(GOOD_TITLE, stripped) == ("clean", [])


def testNeedsInfoTier():
    v, b = evaluate(GOOD_TITLE, GOOD_BODY.replace(LONG_PROSE, "it broke", 1))
    assert v == "needs-info" and b == ['The "What happened" field is too short'], (v, b)

    for bad in ("idk", "IDK", "unknown", "not sure", "none", "ab", ""):
        v, b = evaluate(GOOD_TITLE, withField(GOOD_BODY, "Linux distribution and version", bad))
        assert "The Linux distribution and version provided is invalid" in b, bad

    for bad in ("idk", "unknown", "not sure", "none", "610", ""):
        v, b = evaluate(GOOD_TITLE, withField(GOOD_BODY, "Kernel version", bad))
        assert "The Kernel version provided is invalid" in b, bad

    assert evaluate(GOOD_TITLE, withField(GOOD_BODY, "Kernel version", "6.10.4-arch1-1"))[0] == "clean"


def testCloseBeatsNeedsInfo():
    v, b = evaluate("bug", withField(GOOD_BODY, "Kernel version", "idk"))
    assert v == "close"
    assert b == ["Issue title too short or isn't helpful"], b


def testMissingSections():
    v, b = evaluate(GOOD_TITLE, "### Checklist\n\n- [x] I am on the latest version of TuxBlox, and the bug still happens.\n")
    assert v == "needs-info" and len(b) == 4, (v, b)


def testRenderComment():
    c = renderComment("close", ["Issue title too short or isn't helpful"])
    assert c.startswith("This issue has been closed because of the following violations:\n- Issue title too short or isn't helpful\n\nPlease read the template"), repr(c)
    assert c.rstrip().endswith(MARKER)
    assert "\u2014" not in c

    n = renderComment("needs-info", ['The "What happened" field is too short', "The Kernel version provided is invalid"])
    assert '- The "What happened" field is too short\n- The Kernel version provided is invalid\n\nPlease put as much' in n, repr(n)
    assert n.startswith('The "needs-info" label has been assigned to this issue because of the following reasons:')


def testCheckMode():
    with tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False) as handle:
        handle.write(GOOD_BODY)
        fixturePath = handle.name
    try:
        out = subprocess.run([str(SCRIPT), "--check", fixturePath, "--title", "bug"], capture_output=True, text=True, check=True)
        assert json.loads(out.stdout)["verdict"] == "close", out.stdout

        out = subprocess.run([str(SCRIPT), "--check", fixturePath, "--title", GOOD_TITLE], capture_output=True, text=True, check=True)
        assert json.loads(out.stdout)["verdict"] == "clean", out.stdout
    finally:
        Path(fixturePath).unlink()


def testShouldSkip():
    assert shouldSkip("closed", "NONE", GOOD_BODY, ["bug"]) is True
    assert shouldSkip("open", "OWNER", GOOD_BODY, ["bug"]) is True
    assert shouldSkip("open", "MEMBER", GOOD_BODY, ["bug"]) is True
    assert shouldSkip("open", "COLLABORATOR", GOOD_BODY, ["bug"]) is True
    assert shouldSkip("open", "NONE", GOOD_BODY, ["bug"]) is False
    assert shouldSkip("open", "CONTRIBUTOR", GOOD_BODY, ["bug"]) is False

    assert shouldSkip("open", "NONE", "just a plain sentence", []) is True
    assert shouldSkip("open", "NONE", "just a plain sentence", ["bug"]) is False


def testNonLatinScripts():
    chinese = "启动器打开后立刻自己关闭"
    assert countTitleWords(chinese) > 1, countTitleWords(chinese)
    assert evaluate(chinese, GOOD_BODY) == ("clean", []), evaluate(chinese, GOOD_BODY)

    assert evaluate("スタジオが起動しない", GOOD_BODY)[0] == "clean"
    assert evaluate("ตัวเปิดใช้งานขัดข้อง", GOOD_BODY)[0] == "clean"
    assert evaluate("런처가 바로 닫힙니다", GOOD_BODY)[0] == "clean"

    prose = "启动器在我点击播放按钮之后立刻关闭并且没有任何错误消息出现这个问题每次都会发生"
    assert countWords(prose) > 10, countWords(prose)
    assert evaluate(GOOD_TITLE, withField(GOOD_BODY, "What happened", prose))[0] == "clean"


def testBotCommentQueryChecksAuthor():
    query = triage.botCommentQuery()
    assert triage.BOT_LOGIN in query, query
    assert MARKER in query, query


def testTemplateParity():
    template = (Path(__file__).resolve().parents[1] / "ISSUE_TEMPLATE" / "bug_report.yml").read_text(encoding="utf-8")
    for heading in ("What happened", "What you expected to happen", "Linux distribution and version", "Kernel version"):
        assert f"label: {heading}" in template, heading
    for needle in ("latest version", "without reading them"):
        assert needle in template, needle


def testOnlyTheIssueBodyIsJudged():
    workflow = (Path(__file__).resolve().parents[1] / "workflows" / "issue-triage.yml").read_text(encoding="utf-8")
    assert "issue_comment" not in workflow, "a comment must never start a run"
    assert "types: [opened, edited]" in workflow, workflow
    assert "TRIAGE_BODY: ${{ github.event.issue.body }}" in workflow, workflow


def testTenWordsIsEnough():
    ten = "one two three four five six seven eight nine ten"
    assert countWords(ten) == 10
    assert evaluate(GOOD_TITLE, withField(GOOD_BODY, "What happened", ten))[0] == "clean"

    nine = "one two three four five six seven eight nine"
    assert evaluate(GOOD_TITLE, withField(GOOD_BODY, "What happened", nine))[0] == "needs-info"


def testDuplicateHeadingKeepsTheFirst():
    body = GOOD_BODY + "\n### What happened\n\n(see above)\n"
    assert parseSections(body)["What happened"] == LONG_PROSE
    assert evaluate(GOOD_TITLE, body) == ("clean", [])


TESTS = [
    testParsing,
    testCheckboxState,
    testWordCounts,
    testStripQuoted,
    testCleanIssue,
    testCloseTier,
    testCheckboxFailsOpen,
    testNeedsInfoTier,
    testCloseBeatsNeedsInfo,
    testMissingSections,
    testRenderComment,
    testCheckMode,
    testShouldSkip,
    testNonLatinScripts,
    testBotCommentQueryChecksAuthor,
    testTemplateParity,
    testOnlyTheIssueBodyIsJudged,
    testTenWordsIsEnough,
    testDuplicateHeadingKeepsTheFirst,
]


def main():
    failed = 0
    for test in TESTS:
        try:
            test()
        except Exception as error:
            print(f"FAIL {test.__name__}: {type(error).__name__}: {error}")
            failed += 1
    print(f"{len(TESTS) - failed}/{len(TESTS)} passed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
