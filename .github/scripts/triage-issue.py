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

import argparse
import json
import os
import re
import subprocess
import sys
from pathlib import Path

MARKER = "<!-- tuxblox-triage-bot -->"

BOT_LOGIN = "github-actions[bot]"
NEEDS_INFO_LABEL = "needs-info"
NOT_HELPFUL_LABEL = "not-helpful"
SKIP_ASSOCIATIONS = ("OWNER", "MEMBER", "COLLABORATOR")

HEADING = re.compile(r"^### (.*)$", re.M)
CHECKBOX = re.compile(r"^\s*[-*] \[([ xX])\]\s*(.*)$")
TITLE_TAGS = re.compile(r"^(?:\s*\[[^\]]*\]\s*)+")
TITLE_BREAKS = re.compile(r"[\s\-_/]+")
WHITESPACE = re.compile(r"\s+")
SPACELESS = re.compile(r"[\u3040-\u30ff\u3400-\u4dbf\u4e00-\u9fff\uf900-\ufaff\uac00-\ud7af\u0e00-\u0e7f]")
QUOTED = re.compile("\"[^\"]*\"|\u201c[^\u201d]*\u201d|`[^`]*`")
PLS = re.compile(r"\bpls\b", re.I)
PLACEHOLDER_WORDS = re.compile(r"\b(?:idk|unknown|not sure|none)\b", re.I)
PLACEHOLDERS = ("idk", "unknown", "not sure", "none")

MIN_FIELD_WORDS = 10
MIN_DISTRO_LETTERS = 3

CLOSE_TITLE = "Issue title too short or isn't helpful"
CLOSE_VERSION = "Issue isn't based on the latest version of TuxBlox"
CLOSE_CHECKLIST = "Checklist has every box checked off and was not read"

INFO_HAPPENED = 'The "What happened" field is too short'
INFO_EXPECTED = 'The "What you expected to happen" field is too short'
INFO_DISTRO = "The Linux distribution and version provided is invalid"
INFO_KERNEL = "The Kernel version provided is invalid"

CLOSE_INTRO = "This issue has been closed because of the following violations:"
CLOSE_OUTRO = "Please read the template and write properly next time, then create an issue again. If you think this is a mistake, you don't have to do anything, maintainers will re-open this issue in case this was a mistake."

INFO_INTRO = 'The "needs-info" label has been assigned to this issue because of the following reasons:'
INFO_OUTRO = "Please put as much information as possible in this issue, as it will be easier for contributors and maintainers to fix the issue. Contributors may not respond until all of these problems are fixed. If you think this is a mistake, you don't need to do anything, a maintainer will remove the label in case this was a mistake."


# github delivers issue bodies with CRLF
def normalizeNewlines(text):
    return text.replace("\r\n", "\n").replace("\r", "\n")


def parseSections(body):
    text = normalizeNewlines(body)
    headings = list(HEADING.finditer(text))
    sections = {}
    for index, heading in enumerate(headings):
        end = headings[index + 1].start() if index + 1 < len(headings) else len(text)
        name = heading.group(1).strip()
        if name not in sections:
            sections[name] = text[heading.end():end].strip()
    return sections


def checkboxState(body, needle):
    target = needle.lower()
    for line in normalizeNewlines(body).split("\n"):
        box = CHECKBOX.match(line)
        if box and target in box.group(2).lower():
            return box.group(1).lower() == "x"
    return None


def countTokens(text, breaks):
    total = 0
    for token in breaks.split(text):
        if not token:
            continue
        total += len(SPACELESS.findall(token))
        if SPACELESS.sub("", token).strip():
            total += 1
    return total


def countWords(text):
    return countTokens(text, WHITESPACE)


def countTitleWords(title):
    return countTokens(TITLE_TAGS.sub("", title), TITLE_BREAKS)


def stripQuoted(text):
    return QUOTED.sub(" ", text)


def normalizeValue(text):
    return " ".join(text.lower().split())


def evaluate(title, body):
    sections = parseSections(body)

    closing = []
    if countTitleWords(title) < 2 or PLS.search(stripQuoted(title)):
        closing.append(CLOSE_TITLE)
    if checkboxState(body, "latest version") is False:
        closing.append(CLOSE_VERSION)
    if checkboxState(body, "without reading them") is True:
        closing.append(CLOSE_CHECKLIST)
    if closing:
        return ("close", closing)

    info = []
    if countWords(sections.get("What happened", "")) < MIN_FIELD_WORDS:
        info.append(INFO_HAPPENED)
    if countWords(sections.get("What you expected to happen", "")) < MIN_FIELD_WORDS:
        info.append(INFO_EXPECTED)

    distro = sections.get("Linux distribution and version", "")
    letters = sum(1 for char in distro if char.isalpha())
    if letters < MIN_DISTRO_LETTERS or normalizeValue(distro) in PLACEHOLDERS:
        info.append(INFO_DISTRO)

    kernel = sections.get("Kernel version", "")
    if "." not in kernel or PLACEHOLDER_WORDS.search(kernel):
        info.append(INFO_KERNEL)

    return ("needs-info", info) if info else ("clean", [])


def renderComment(verdict, bullets):
    intro, outro = (CLOSE_INTRO, CLOSE_OUTRO) if verdict == "close" else (INFO_INTRO, INFO_OUTRO)
    listed = "\n".join(f"- {bullet}" for bullet in bullets)
    return f"{intro}\n{listed}\n\n{outro}\n\n{MARKER}"


def shouldSkip(state, association, body, labels):
    if state == "closed":
        return True
    if association.upper() in SKIP_ASSOCIATIONS:
        return True
    return not HEADING.search(normalizeNewlines(body)) and "bug" not in labels


def runGh(args, check=True):
    done = subprocess.run(["gh", *args], capture_output=True, text=True)
    if check and done.returncode != 0:
        raise RuntimeError(f"gh {args[0]} failed: {done.stderr.strip()}")
    return done.stdout


def botCommentQuery():
    return f'.[] | select(.user.login == "{BOT_LOGIN}" and .body != null and (.body | contains("{MARKER}"))) | .id'


def findBotComment(repo, number):
    found = runGh(["api", f"repos/{repo}/issues/{number}/comments", "--paginate", "--jq", botCommentQuery()]).split()
    return found[0] if found else None


def writeComment(repo, number, text, commentId):
    if commentId:
        runGh(["api", "--method", "PATCH", f"repos/{repo}/issues/comments/{commentId}", "-f", f"body={text}"])
    else:
        runGh(["issue", "comment", str(number), "--repo", repo, "--body", text])


def live():
    repo = os.environ["TRIAGE_REPO"]
    number = os.environ["TRIAGE_ISSUE"]
    title = os.environ.get("TRIAGE_TITLE", "")
    body = os.environ.get("TRIAGE_BODY", "")
    labels = [name.strip() for name in os.environ.get("TRIAGE_LABELS", "").split(",") if name.strip()]

    if shouldSkip(os.environ.get("TRIAGE_STATE", "open"), os.environ.get("TRIAGE_ASSOCIATION", "NONE"), body, labels):
        print("skipped")
        return 0

    verdict, bullets = evaluate(title, body)
    commentId = findBotComment(repo, number)

    if verdict == "clean":
        runGh(["issue", "edit", str(number), "--repo", repo, "--remove-label", NEEDS_INFO_LABEL], check=False)
        if commentId:
            runGh(["api", "--method", "DELETE", f"repos/{repo}/issues/comments/{commentId}"])
        print("clean")
        return 0

    writeComment(repo, number, renderComment(verdict, bullets), commentId)

    if verdict == "needs-info":
        runGh(["issue", "edit", str(number), "--repo", repo, "--add-label", NEEDS_INFO_LABEL])
        print("needs-info")
        return 0

    runGh(["issue", "edit", str(number), "--repo", repo, "--add-label", NOT_HELPFUL_LABEL])
    runGh(["issue", "edit", str(number), "--repo", repo, "--remove-label", NEEDS_INFO_LABEL], check=False)
    runGh(["issue", "close", str(number), "--repo", repo])
    print("close")
    return 0


def main(argv=None):
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", metavar="BODYFILE")
    parser.add_argument("--title", default="")
    args = parser.parse_args(argv)

    if args.check:
        verdict, bullets = evaluate(args.title, Path(args.check).read_text(encoding="utf-8"))
        print(json.dumps({"verdict": verdict, "bullets": bullets}))
        return 0

    return live()


if __name__ == "__main__":
    sys.exit(main())
