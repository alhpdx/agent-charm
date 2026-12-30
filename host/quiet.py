"""Quiet mode: spoken on/off commands, and splitting a reply into pages for the small screen."""
import re
import unicodedata

WIDTH, LINES = 18, 8
ON_TEXT = "Quiet mode is on. I'll answer here. Say quiet mode off when you want my voice back."
OFF_TEXT = "Quiet mode is off. I'm speaking out loud again."
_OFF = re.compile(r"\b(?:off|stop|end|exit|leave|disable|cancel|no more)\b", re.I)
_MODE = re.compile(r"\b(?:quiet|quite|silent|text) mode\b", re.I)
_NOT = re.compile(r"^\W*(?:what|how|why|when|who|is|are|does|do(?!n't)|did|tell me about|explain)\b|\b(?:don't|do not)\b", re.I)
_HUSH = re.compile(r"^\W*(?:(?:hey|ok(?:ay)?|please|now)[\s,]+)*(?:be|go|stay) (?:quiet|silent)\W*(?:please|now)?\W*$", re.I)
_LOUD = re.compile(r"^\W*(?:(?:hey|ok(?:ay)?|please|you can|now)[\s,]+)*(?:speak|talk)(?: to me)? (?:out loud|aloud|normally|again|out loud again)\W*(?:please|now|again)?\W*$", re.I)


def command(text: str) -> bool | None:
    """True: turn quiet mode on. False: off. None: not about quiet mode."""
    t = text.replace("\u2019", "'")
    if _LOUD.match(t):
        return False
    if _HUSH.match(t):
        return True
    if not _MODE.search(t) or len(t.split()) > 9 or _NOT.search(t):
        return None
    return not _OFF.search(t)


def plain(text: str) -> str:
    """Only what the screen's font has."""
    for a, b in (("\u2018", "'"), ("\u2019", "'"), ("\u201c", '"'), ("\u201d", '"'), ("\u2013", "-"), ("\u2014", "-"), ("\u2026", "..."), ("\u00b0", " degrees"), ("\u00a3", "GBP "), ("\u20ac", "EUR ")):
        text = text.replace(a, b)
    text = "".join(c for c in unicodedata.normalize("NFKD", text) if " " <= c <= "~" or c == "\n")
    return text.replace("|", "/").replace("^", "").replace("\\", "/")


def pages(text: str) -> list[str]:
    lines: list[str] = []
    for para in plain(text).split("\n"):
        cur = ""
        for w in para.split():
            while len(w) > WIDTH:               # a long file name: use up the line, then carry on
                room = WIDTH - len(cur) - (1 if cur else 0)
                if room < 4:
                    lines.append(cur)
                    cur = ""
                    continue
                room = max((w.rfind(c, 0, room) + 1 for c in "-_/."), default=0) if any(c in w[3:room] for c in "-_/.") else room
                lines.append((cur + " " if cur else "") + w[:room])
                cur, w = "", w[room:]
            if cur and len(cur) + 1 + len(w) > WIDTH:
                lines.append(cur)
                cur = w
            else:
                cur = f"{cur} {w}" if cur else w
        if cur:
            lines.append(cur)
    chunks = [lines[i:i + LINES] for i in range(0, len(lines), LINES)]
    n = len(chunks)
    foot = lambda i: f"^{i}/{n} - tap for more" if i < n else "^tap to close"
    return ["|".join([*c, foot(i)]) for i, c in enumerate(chunks, 1)]


def seconds(page: str) -> float:
    """Time before the page turns by itself. Slow enough for an easy read."""
    return min(45.0, 8 + 0.6 * len(page.replace("|", " ").split()))
