"""Harbor adapter: run proJV inside a Terminal-Bench task container.

Harbor calls install() once per trial, then run() once with the task
instruction. proJV is an "installed" agent: its binary and projv_files are
unpacked into the container and driven through the headless front end
(``proJV_tui run -p ...``), which loops tool calls until the model stops.

Usage (from a Harbor venv):

    PYTHONPATH=tests/eval harbor run -p /opt/projv-eval/tb2 \
        -a projv_agent:ProjvAgent -m deepseek-flash \
        --ak package=/opt/projv-eval/projv-linux.tar.gz \
        --ak mode=plain

``mode=plain`` sends the instruction as-is. ``mode=wish`` prefixes it with
``/wish ``, proJV's goal loop (TODO checklist, stop after two idle rounds).

The DeepSeek key comes from the host environment variable DEEPSEEK_API_KEY and
is written into the container's config.toml only; it is never put on a command
line, so it does not land in Harbor's command logs.
"""

from __future__ import annotations

import os
import shlex

from harbor.agents.installed.base import BaseInstalledAgent
from harbor.environments.base import BaseEnvironment
from harbor.models.agent.context import AgentContext

INSTALL_DIR = "/opt/projv"
DEFAULT_PACKAGE = "/opt/projv-eval/projv-linux.tar.gz"

CONFIG_TEMPLATE = """\
# proJV configuration, written by the Harbor adapter.
api_key = "{api_key}"
model = "{model}"
base_url = "{base_url}"
max_tokens = 65536
temperature = 0.0
reasoning_effort = "high"
context_window = 0
approval_mode = "loose"
osc_status = false
subagent_fanout = true
subagent_max_parallel = 16
desktop_notify = false
desktop_autostart = false
snapshots_max_workspace_gb = 2
snapshots_keep_days = 7
"""


class ProjvAgent(BaseInstalledAgent):
    """proJV as a Harbor installed agent."""

    def __init__(
        self,
        *args: object,
        mode: str = "plain",
        package: str = DEFAULT_PACKAGE,
        max_turns: int = 400,
        base_url: str = "https://api.deepseek.com",
        **kwargs: object,
    ) -> None:
        super().__init__(*args, **kwargs)  # type: ignore[arg-type]
        if mode not in ("plain", "wish"):
            raise ValueError(f"mode must be plain or wish, got {mode!r}")
        self._mode = mode
        self._package = package
        self._max_turns = int(max_turns)
        self._base_url = base_url

    @staticmethod
    def name() -> str:
        return "projv"

    def version(self) -> str | None:
        return "0.9.0"

    async def install(self, environment: BaseEnvironment) -> None:
        if not os.path.exists(self._package):
            raise FileNotFoundError(
                f"proJV package not found: {self._package}; run scripts/bench/package_projv.sh"
            )
        await environment.upload_file(self._package, "/tmp/projv-linux.tar.gz")
        # The binary links the system libcurl; task images vary (Debian/Ubuntu
        # 22.04 use libcurl4, 24.04 renamed it libcurl4t64, Alpine uses musl).
        # Install it with whichever package manager the image has, and let the
        # version check below report a glibc mismatch instead of hiding it.
        await self.exec_as_root(
            environment,
            command=(
                "ldconfig -p 2>/dev/null | grep -q 'libcurl.so.4' && exit 0; "
                "if command -v apt-get >/dev/null 2>&1; then "
                "  apt-get update -qq >/dev/null 2>&1 || true; "
                "  apt-get install -y -qq libcurl4 >/dev/null 2>&1 || "
                "  apt-get install -y -qq libcurl4t64 >/dev/null 2>&1 || true; "
                "elif command -v apk >/dev/null 2>&1; then "
                "  apk add --no-cache curl >/dev/null 2>&1 || true; "
                "elif command -v dnf >/dev/null 2>&1; then "
                "  dnf install -y libcurl >/dev/null 2>&1 || true; "
                "fi"
            ),
        )
        await self.exec_as_root(
            environment,
            command=(
                f"mkdir -p {INSTALL_DIR} && "
                f"tar xzf /tmp/projv-linux.tar.gz -C {INSTALL_DIR} && "
                f"chmod +x {INSTALL_DIR}/proJV_tui"
            ),
        )
        await self._upload_config_text(
            environment,
            content=CONFIG_TEMPLATE.format(
                api_key=os.environ.get("DEEPSEEK_API_KEY", ""),
                model=self.model_name or "deepseek-flash",
                base_url=self._base_url,
            ),
            remote_path=f"{INSTALL_DIR}/projv_files/config.toml",
            filename="config.toml",
        )
        result = await self.exec_as_root(environment, command=f"{INSTALL_DIR}/proJV_tui --version")
        stdout = getattr(result, "stdout", "") or ""
        if "proJV" not in stdout:
            raise RuntimeError(f"proJV did not start in the task container: {stdout!r}")

    async def run(
        self,
        instruction: str,
        environment: BaseEnvironment,
        context: AgentContext,
    ) -> None:
        prompt = instruction if self._mode == "plain" else "/wish " + instruction
        # /logs/artifacts is Harbor's per-trial bind mount, so the session
        # database and the JSONL transcript are on the host even when the trial
        # is killed by a timeout. pipefail keeps proJV's exit code as the one
        # Harbor sees.
        command = (
            "set -o pipefail; "
            f"{INSTALL_DIR}/proJV_tui run -p {shlex.quote(prompt)} "
            f"--jsonl --no-ts --approve always --max-turns {self._max_turns} "
            f"--session /logs/artifacts/session.db "
            f"| tee /logs/artifacts/transcript.jsonl"
        )
        await self.exec_as_agent(environment, command=command)
