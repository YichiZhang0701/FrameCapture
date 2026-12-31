"""Shared build locations for the optional developer tools."""
from pathlib import Path

ROOT = Path(__file__).resolve().parent
_override = ROOT / ".framecapture-output.local"
_location = _override.read_text(encoding="utf-8-sig").strip() if _override.is_file() else ""
OUTPUT = (ROOT / (_location or "out")).resolve()
