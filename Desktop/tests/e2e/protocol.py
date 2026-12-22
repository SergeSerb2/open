"""Shared protocol v1 types, errors, check helpers, and mozLz4 decoder."""

from __future__ import annotations

import hashlib
import json
import struct
import time
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, Callable

PROTOCOL_VERSION = 1

# Pinned real extension for P0-05 and P0-08 (Dark Reader: >1M users, MV3,
# default_popup without sign-in, Chrome Web Store + AMO builds).
PINNED_EXTENSION = {
    "name": "Dark Reader",
    "chrome_store_id": "eimadpbcbfnmbkopoojfekhnkhdbieeh",
    "amo_id": "addon@darkreader.org",
    "amo_version": "4.9.137",
    "amo_xpi_url": "https://addons.mozilla.org/firefox/downloads/file/5370005/darkreader-4.9.137.xpi",
    "amo_sha256": "3706da506ffde8c9f1d4da6bf75b63652d2a2745a597675a598a2e01c397fe3d",
}

CLOSED_ERROR_CODES = frozenset(
    {
        "bad_request",
        "unknown_command",
        "not_implemented",
        "invalid_args",
        "no_such_tab",
        "no_such_space",
        "no_such_folder",
        "no_such_window",
        "no_such_extension",
        "no_such_dialog",
        "no_such_element",
        "not_loaded",
        "not_visible",
        "rejected",
        "busy",
        "timeout",
        "internal",
    }
)


class ProtocolError(RuntimeError):
    """Protocol v1 command returned ok: false."""

    def __init__(
        self,
        cmd: str,
        code: str,
        message: str,
        data: dict[str, Any] | None = None,
    ) -> None:
        super().__init__(f"{cmd} failed [{code}]: {message} (data={data!r})")
        self.cmd = cmd
        self.code = code
        self.message = message
        self.data = data or {}


class WaitTimeoutError(TimeoutError):
    """Explicit client wait elapsed; carries the last state read."""

    def __init__(self, what: str, last_state: Any = None) -> None:
        super().__init__(f"Timed out waiting for {what} (last={last_state!r})")
        self.what = what
        self.last_state = last_state


class ScenarioFailure(Exception):
    """Structured failure inside a scenario at a named step."""

    def __init__(
        self,
        step: str,
        kind: str,
        message: str,
        *,
        actual: Any = None,
        expected: Any = None,
    ) -> None:
        super().__init__(f"[{step}] ({kind}) {message}")
        self.step = step
        self.kind = kind  # "assert" | "not_implemented" | "rejected"
        self.message = message
        self.actual = actual
        self.expected = expected


class ScenarioInconclusive(Exception):
    """Scenario could not reach a verdict (missing/stale ref or self-check fail)."""

    def __init__(self, step: str, message: str) -> None:
        super().__init__(f"[{step}] INCONCLUSIVE: {message}")
        self.step = step
        self.message = message


class ScenarioSkip(Exception):
    """Scenario is explicitly skipped (e.g. open-only on Zen)."""

    def __init__(self, reason: str) -> None:
        super().__init__(reason)
        self.reason = reason


@dataclass
class ScenarioContext:
    """Assertion, step tracking, and [ref] value recorder passed to every scenario."""

    scenario_id: str
    backend_name: str  # "zen" | "open"
    negative: bool = False
    existing_refs: dict[str, Any] = field(default_factory=dict)
    recorded_refs: dict[str, Any] = field(default_factory=dict)
    info: dict[str, Any] = field(default_factory=dict)
    skipped_open_checks: list[str] = field(default_factory=list)
    current_step: str = "setup"
    fixture_port: int = 0
    _fixture_base: str = ""

    def step(self, name: str) -> None:
        self.current_step = name

    def is_zen(self) -> bool:
        return self.backend_name == "zen"

    def is_open(self) -> bool:
        return self.backend_name == "open"

    def normalize_url(self, value: Any) -> Any:
        """Replace http://fixture.test:<port>/ with F/ for portable refs."""
        if not self._fixture_base:
            return value
        if isinstance(value, str):
            return value.replace(self._fixture_base, "F/")
        if isinstance(value, list):
            return [self.normalize_url(v) for v in value]
        if isinstance(value, dict):
            return {k: self.normalize_url(v) for k, v in value.items()}
        return value

    def assert_true(self, condition: bool, message: str, *, actual: Any = None, expected: Any = True) -> None:
        if not condition:
            raise ScenarioFailure(
                self.current_step, "assert", message, actual=actual, expected=expected
            )

    def assert_eq(self, actual: Any, expected: Any, message: str) -> None:
        if actual != expected:
            raise ScenarioFailure(
                self.current_step,
                "assert",
                f"{message}: expected {expected!r}, got {actual!r}",
                actual=actual,
                expected=expected,
            )

    def assert_ne(self, actual: Any, unexpected: Any, message: str) -> None:
        if actual == unexpected:
            raise ScenarioFailure(
                self.current_step,
                "assert",
                f"{message}: got forbidden value {actual!r}",
                actual=actual,
                expected=f"!= {unexpected!r}",
            )

    def assert_near(self, actual: float, expected: float, tol: float, message: str) -> None:
        if abs(actual - expected) > tol:
            raise ScenarioFailure(
                self.current_step,
                "assert",
                f"{message}: expected {expected}±{tol}, got {actual}",
                actual=actual,
                expected=f"{expected}±{tol}",
            )

    def assert_non_empty(self, items: list[Any] | set[Any] | dict[Any, Any], message: str) -> None:
        """Zero-item rule (P0.md §3.6)."""
        if not items:
            raise ScenarioFailure(
                self.current_step,
                "assert",
                f"{message} (zero-item rule: list is empty)",
                actual=items,
                expected="non-empty",
            )

    def check_open(self, condition_fn: Callable[[], bool], message: str) -> None:
        """[open] assertion: checked on Open, recorded as skipped on Zen."""
        if self.is_zen():
            self.skipped_open_checks.append(f"{self.current_step}: {message}")
            return
        self.assert_true(bool(condition_fn()), f"[open] {message}")

    def ref(self, key: str, value: Any, *, compare_tol: float | None = None) -> Any:
        """Record or compare a [ref] value.

        - Normal Zen run: records the normalized value in recorded_refs.
        - Negative Zen run: compares against existing_refs from the normal Zen run
          (P0.md §3.5: negative controls compare against the normal Zen reference).
        - Open run: compares against existing_refs from the Zen reference.
        """
        norm = self.normalize_url(value)
        if self.is_zen() and not self.negative:
            self.recorded_refs[key] = norm
            return norm

        if key not in self.existing_refs:
            raise ScenarioInconclusive(
                self.current_step, f"Missing reference value for {self.scenario_id}.{key}"
            )
        expected = self.existing_refs[key]
        if compare_tol is not None and isinstance(norm, (int, float)) and isinstance(expected, (int, float)):
            self.assert_near(float(norm), float(expected), compare_tol, f"[ref] {key}")
        else:
            self.assert_eq(norm, expected, f"[ref] {key}")
        return norm


def wait_until(
    predicate: Callable[[], Any],
    *,
    timeout: float = 15.0,
    interval: float = 0.1,
    what: str = "condition",
) -> Any:
    """Poll predicate until truthy or timeout; raises WaitTimeoutError with last state."""
    deadline = time.monotonic() + timeout
    last: Any = None
    while time.monotonic() < deadline:
        last = predicate()
        if last:
            return last
        time.sleep(interval)
    raise WaitTimeoutError(what, last)


def decompress_mozlz4(data: bytes) -> bytes:
    """Decompress Mozilla mozLz40 format ('mozLz40\\0' + uint32 LE size + LZ4 block)."""
    if len(data) < 12 or data[:8] != b"mozLz40\x00":
        raise ValueError("Not a valid mozLz40 stream")
    expected_size = struct.unpack("<I", data[8:12])[0]
    src = memoryview(data)[12:]
    src_len = len(src)
    pos = 0
    out = bytearray()

    while pos < src_len:
        token = src[pos]
        pos += 1

        lit_len = token >> 4
        if lit_len == 15:
            while True:
                if pos >= src_len:
                    raise ValueError("Truncated mozLz4 literal length")
                b = src[pos]
                pos += 1
                lit_len += b
                if b != 255:
                    break
        if pos + lit_len > src_len:
            raise ValueError("Truncated mozLz4 literals")
        out.extend(src[pos : pos + lit_len])
        pos += lit_len

        if pos >= src_len:
            break

        if pos + 2 > src_len:
            raise ValueError("Truncated mozLz4 match offset")
        offset = src[pos] | (src[pos + 1] << 8)
        pos += 2
        if offset == 0 or offset > len(out):
            raise ValueError(f"Invalid mozLz4 match offset {offset} at out len {len(out)}")

        match_len = (token & 0x0F) + 4
        if (token & 0x0F) == 15:
            while True:
                if pos >= src_len:
                    raise ValueError("Truncated mozLz4 match length")
                b = src[pos]
                pos += 1
                match_len += b
                if b != 255:
                    break

        # Copy byte-by-byte when overlapping
        start = len(out) - offset
        for i in range(match_len):
            out.append(out[start + i])

    if len(out) != expected_size:
        raise ValueError(
            f"mozLz4 size mismatch: header={expected_size}, decoded={len(out)}"
        )
    return bytes(out)


def read_mozlz4_json(path: Path) -> dict[str, Any]:
    raw = path.read_bytes()
    decoded = decompress_mozlz4(raw)
    return json.loads(decoded.decode("utf-8"))


def sha256_file(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def read_menu(call: Callable[..., Any], window: Any) -> dict[str, Any]:
    """Waits for the window's native context menu and returns every item by id."""

    def flat(items: list[dict[str, Any]]) -> dict[str, Any]:
        found: dict[str, Any] = {}
        for item in items:
            found[item["id"]] = item
            found.update(flat(item.get("items", [])))
        return found

    def ready() -> Any:
        menu = call("ui.context_menu", window=window, action="read")
        return flat(menu["items"]) if menu["open"] else None

    return wait_until(ready, timeout=5.0, interval=0.05, what="open context menu")


def choose_menu(call: Callable[..., Any], window: Any, item: str) -> None:
    """Runs one enabled item of the open native menu and waits for it to close."""
    assert read_menu(call, window)[item]["enabled"], item
    call("ui.context_menu", window=window, action="choose", id=item)
    wait_until(lambda: not call("ui.context_menu", window=window, action="read")["open"],
               timeout=5.0, interval=0.05, what="closed context menu")
