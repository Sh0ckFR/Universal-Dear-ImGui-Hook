#!/usr/bin/env python3
"""Lets the player talk to Claude Code or Gemini CLI from the Chat tab of the
AI Advanced Features window of the overlay. The assistant gets the tools of
uih_mcp.py: it looks at the game, plays and changes it while the player watches,
and streams its answers back to the in-game chat.

Needs Claude Code (`claude`) or Gemini CLI (`gemini`) on the PATH and signed in,
and a game running the library built with config.remoteControl and
config.aiAdvancedFeatures (the -advanced or -ai release variants; with
config.remoteMemory too, the assistant also gets the memory and engine tools).
Start it next to the game and leave it running:

    python uih_chat.py [--assistant auto|claude|gemini] [--pipe NAME] [--model MODEL] [--claude PATH] [--gemini PATH]

In the window, New conversation resets the conversation, and Stop ends the
answer in progress. The assistant only gets the tools of the game, no shell or
files.
"""
import argparse
import collections
import json
import os
import queue
import shutil
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import uih_mcp  # noqa: E402

POLL_SECONDS = 0.25
STOP_SECONDS = 5  # Beyond this, an answer that does not stop ends with its process.
SERVER = "uih-game"
TOOL_PREFIX = f"mcp__{SERVER}__"
SYSTEM_PROMPT_TEMPLATE = """You are {assistant}, inside a video game the player is playing, through the tools of the uih-game server.
The player talks to you from a chat window drawn over the game, and reads there everything you write, as you write it.
- Answer in the language of the player, briefly, in plain text: no Markdown tables or headings, the chat shows raw text.
- Before acting, look at the game with screenshot; after acting, check the result with another screenshot.
- Say in one short line what you are about to do before a long task, then report what happened.
- The overlay menu is open while the player chats with you, and the game then sees no keys or clicks: close it with
  press_key insert before playing, and tell the player you did. The player opens it again with Insert.
- You only have the tools of the game: no shell, no files."""

GEMINI_EXCLUDED_TOOLS = [
    "run_shell_command",
    "read_file",
    "write_file",
    "replace",
    "list_directory",
    "glob",
    "grep_search",
    "google_web_search",
    "web_fetch",
]


def resolve_assistant(args):
    """Returns (backend, executable_path) where backend is 'claude' or 'gemini'."""
    if args.gemini and args.assistant == "auto":
        wanted = "gemini"
    elif args.claude and args.assistant == "auto":
        wanted = "claude"
    else:
        wanted = args.assistant

    if wanted == "claude":
        path = args.claude or shutil.which("claude")
        if not path:
            sys.exit("Claude Code is not on the PATH: install it from https://claude.com/claude-code and sign in, or pass --claude (or use --assistant gemini)")
        return "claude", path
    if wanted == "gemini":
        path = args.gemini or shutil.which("gemini")
        if not path:
            sys.exit("Gemini CLI is not on the PATH: install @google/gemini-cli and sign in, or pass --gemini (or use --assistant claude)")
        return "gemini", path

    # auto: prefer claude if installed, otherwise gemini.
    claude = args.claude or shutil.which("claude")
    if claude:
        return "claude", claude
    gemini = args.gemini or shutil.which("gemini")
    if gemini:
        return "gemini", gemini
    sys.exit("Neither Claude Code (`claude`) nor Gemini CLI (`gemini`) is on the PATH. Install one and sign in, or pass --claude / --gemini.")


class Bridge:
    def __init__(self, args):
        self.args = args
        self.backend, self.executable = resolve_assistant(args)
        self.label = "Gemini" if self.backend == "gemini" else "Claude"
        mcp_script = os.path.join(os.path.dirname(os.path.abspath(__file__)), "uih_mcp.py")
        system_prompt = SYSTEM_PROMPT_TEMPLATE.format(assistant=self.label)

        # Out of any project: no repo CLAUDE.md/GEMINI.md interferes, and chat sessions stay isolated.
        self.work = os.path.join(tempfile.gettempdir(), f"uih-chat-{self.backend}")
        os.makedirs(self.work, exist_ok=True)

        if self.backend == "claude":
            self.config = os.path.join(self.work, "mcp.json")
            server = {"type": "stdio", "command": sys.executable, "args": [mcp_script, "--pipe", args.pipe]}
            with open(self.config, "w", encoding="utf-8") as file:
                json.dump({"mcpServers": {SERVER: server}}, file)
            self.prompt_file = os.path.join(self.work, "system.txt")
            with open(self.prompt_file, "w", encoding="utf-8") as file:
                file.write(system_prompt)
        else:
            gemini_dir = os.path.join(self.work, ".gemini")
            os.makedirs(gemini_dir, exist_ok=True)
            self.config = os.path.join(gemini_dir, "settings.json")
            settings = {
                "mcpServers": {
                    SERVER: {
                        "command": sys.executable,
                        "args": [mcp_script, "--pipe", args.pipe],
                        "trust": True,
                    }
                },
                "tools": {"exclude": GEMINI_EXCLUDED_TOOLS},
            }
            with open(self.config, "w", encoding="utf-8") as file:
                json.dump(settings, file, indent=2)
            self.prompt_file = os.path.join(self.work, "GEMINI.md")
            with open(self.prompt_file, "w", encoding="utf-8") as file:
                file.write(system_prompt)

        self.session = None
        self.pending = []
        # Active assistant subprocess, its stdout event queue, and recent stderr lines.
        self.process = None
        self.events = None
        self.errors = None
        self.requests = 0

    # The game.

    def request(self, line, payload=False):
        """The answer of the game, or None when it does not answer now."""
        try:
            return uih_mcp.request(line, payload=uih_mcp.text_payload if payload else None)
        except uih_mcp.GameError as error:
            if "advanced features are off" in str(error):
                sys.exit(f"The game refuses the chat: {error}")
            return None
        except OSError:
            return None

    def poll(self):
        """What the player did in the chat since the last poll, or None without the game."""
        answer = self.request("chat poll", payload=True)
        if answer is None:
            return None
        return answer[1].decode("utf-8", "replace").splitlines()

    def chat(self, action, text=""):
        text = text.replace("\\", "\\\\").replace("\r\n", "\n").replace("\r", "\n").replace("\n", "\\n").replace("\t", "\\t")
        self.request(f"chat {action} {text}".rstrip())

    def take(self, lines):
        """Keeps the messages; True when the player asked to stop or to start over."""
        stop = False
        for line in lines:
            if line.startswith("message "):
                self.pending.append(unescape(line[8:]))
            elif line == "reset":
                self.session = None
                self.pending.clear()
                self.end()
                stop = True
                print("New conversation.")
            elif line == "cancel":
                stop = True
        return stop

    # Subprocess lifecycle.

    def _spawn(self, command):
        flags = subprocess.CREATE_NO_WINDOW if sys.platform == "win32" else 0
        process = subprocess.Popen(command, cwd=self.work, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                   text=True, encoding="utf-8", errors="replace", creationflags=flags)
        events = queue.Queue()
        errors = collections.deque(maxlen=20)
        threading.Thread(target=lambda: [events.put(line) for line in process.stdout] + [events.put(None)], daemon=True).start()
        threading.Thread(target=lambda: errors.extend(process.stderr), daemon=True).start()
        self.process, self.events, self.errors = process, events, errors

    def start_claude(self):
        """Starts Claude Code on the conversation: it reads messages as JSON lines and keeps uih_mcp.py running."""
        command = [self.executable, "-p", "--input-format", "stream-json", "--output-format", "stream-json", "--verbose",
                   "--mcp-config", self.config, "--strict-mcp-config", "--tools", "", "--allowedTools", f"mcp__{SERVER}",
                   "--append-system-prompt-file", self.prompt_file]
        if self.session:
            command += ["--resume", self.session]
        if self.args.model:
            command += ["--model", self.args.model]
        self._spawn(command)

    def start_gemini(self, prompt):
        """Runs one headless Gemini CLI turn with streaming JSON output and resumes the session across turns."""
        command = [self.executable, "-p", prompt, "--output-format", "stream-json", "--yolo",
                   "--allowed-mcp-server-names", SERVER]
        if self.session:
            command += ["--resume", self.session]
        if self.args.model:
            command += ["--model", self.args.model]
        self._spawn(command)
        try:
            self.process.stdin.close()
        except OSError:
            pass

    def end(self):
        """Ends the assistant process, if it runs."""
        if self.process is None:
            return
        if self.process.poll() is None:
            if sys.platform == "win32":
                subprocess.run(["taskkill", "/T", "/F", "/PID", str(self.process.pid)], capture_output=True)
            else:
                self.process.kill()
        self.process.wait()
        self.process = None

    def send(self, message):
        """Writes one JSON line to Claude Code; False when it is gone."""
        try:
            self.process.stdin.write(json.dumps(message) + "\n")
            self.process.stdin.flush()
            return True
        except (OSError, ValueError):
            return False

    def interrupt(self):
        """Asks Claude Code to end the answer in progress while keeping the conversation."""
        self.requests += 1
        self.send({"type": "control_request", "request_id": f"stop-{self.requests}", "request": {"subtype": "interrupt"}})

    def run(self, prompt):
        if self.backend == "gemini":
            self.run_gemini(prompt)
        else:
            self.run_claude(prompt)

    def run_claude(self, prompt):
        print(f"Player: {prompt}")
        self.chat("status", "thinking")
        message = {"type": "user", "message": {"role": "user", "content": prompt}}
        if self.process is None or self.process.poll() is not None or not self.send(message):
            self.end()
            self.start_claude()
            self.send(message)
        process, events, errors = self.process, self.events, self.errors

        said = False
        stopped = None
        line = ""
        while True:
            if stopped is not None and self.process is process and time.monotonic() - stopped > STOP_SECONDS:
                self.end()
            try:
                line = events.get(timeout=POLL_SECONDS)
            except queue.Empty:
                lines = self.poll()
                if lines and self.take(lines) and stopped is None:
                    stopped = time.monotonic()
                    if self.process is process:
                        self.interrupt()
                continue
            if line is None:
                break
            try:
                event = json.loads(line)
            except ValueError:
                continue
            if stopped is not None:
                if event.get("type") == "result":
                    break
                continue
            if event.get("session_id"):
                self.session = event["session_id"]
            if event.get("type") == "assistant":
                for block in event.get("message", {}).get("content", []):
                    if block.get("type") == "text" and block.get("text", "").strip():
                        print(f"Claude: {block['text']}")
                        self.chat("say", block["text"].strip())
                        said = True
                    elif block.get("type") == "tool_use":
                        self.chat("status", describe(block))
            elif event.get("type") == "result":
                if event.get("is_error"):
                    self.chat("note", f"Claude Code failed: {event.get('result') or event.get('subtype')}")
                elif not said and event.get("result"):
                    self.chat("say", event["result"])
                break
        self.chat("status")
        if stopped is not None:
            self.chat("note", "Stopped.")
        elif line is None:
            process.wait()
            if self.process is process:
                self.process = None
            if not said:
                details = "".join(errors).strip().splitlines()
                self.chat("note", "Claude Code stopped" + (f": {details[-1]}" if details else f" with code {process.returncode}"))

    def run_gemini(self, prompt):
        print(f"Player: {prompt}")
        self.chat("status", "thinking")
        self.end()
        self.start_gemini(prompt)
        process, events, errors = self.process, self.events, self.errors

        said = False
        stopped = False
        chunks = []

        def flush_text():
            nonlocal said
            text = "".join(chunks).strip()
            chunks.clear()
            if text:
                print(f"Gemini: {text}")
                self.chat("say", text)
                said = True

        while True:
            try:
                line = events.get(timeout=POLL_SECONDS)
            except queue.Empty:
                lines = self.poll()
                if lines and self.take(lines):
                    stopped = True
                    self.end()
                    break
                continue
            if line is None:
                break
            try:
                event = json.loads(line)
            except ValueError:
                continue
            kind = event.get("type")
            if event.get("session_id"):
                self.session = event["session_id"]
            if kind == "message" and event.get("role") == "assistant":
                content = event.get("content", "")
                if content:
                    chunks.append(content)
                    if not event.get("delta"):
                        flush_text()
            elif kind == "tool_use":
                flush_text()
                self.chat("status", describe(event))
            elif kind == "error":
                flush_text()
                msg = event.get("message") or event.get("error") or str(event)
                self.chat("note", f"Gemini CLI error: {msg}")
            elif kind == "result":
                flush_text()
                if event.get("status") == "error":
                    err = event.get("error") or {}
                    msg = err.get("message") if isinstance(err, dict) else str(err)
                    self.chat("note", f"Gemini CLI failed: {msg or 'unknown error'}")
                break

        flush_text()
        self.chat("status")
        if stopped:
            self.chat("note", "Stopped.")
        else:
            process.wait()
            if self.process is process:
                self.process = None
            if not said and process.returncode != 0:
                details = "".join(errors).strip().splitlines()
                self.chat("note", "Gemini CLI stopped" + (f": {details[-1]}" if details else f" with code {process.returncode}"))

    def serve(self):
        print(f"Using {self.label} ({self.executable}). Waiting for the game on {self.args.pipe}...")
        connected = False
        try:
            while True:
                lines = self.poll()
                if lines is None:
                    if connected:
                        print("The game is gone: waiting for it to come back...")
                        connected = False
                    time.sleep(1)
                    continue
                if not connected:
                    print(f"Connected ({self.label}): talk from the Chat tab of the AI Advanced Features window (Insert opens the menu).")
                    connected = True
                self.take(lines)
                if self.pending:
                    prompt = "\n".join(self.pending)
                    self.pending.clear()
                    self.run(prompt)
                else:
                    if self.backend == "claude" and self.process is None:
                        self.start_claude()  # Ahead of the next message, so that its answer starts sooner.
                    time.sleep(POLL_SECONDS)
        finally:
            self.end()


def unescape(text):
    """The text of a line of chat poll: \\n, \\t and \\\\ as the library escapes them."""
    out = []
    escaped = False
    for char in text:
        if escaped:
            out.append({"n": "\n", "t": "\t"}.get(char, char))
            escaped = False
        elif char == "\\":
            escaped = True
        else:
            out.append(char)
    return "".join(out)


def describe(block):
    """What a tool call does, in a few words (Claude Code and Gemini CLI events)."""
    name = block.get("tool_name") or block.get("name") or ""
    if name.startswith(TOOL_PREFIX):
        name = name[len(TOOL_PREFIX):]
    elif name.startswith(f"{SERVER}_"):
        name = name[len(SERVER) + 1:]
    params = block.get("parameters") if isinstance(block.get("parameters"), dict) else block.get("input")
    values = [str(value) for value in (params or {}).values() if not isinstance(value, (dict, list))]
    text = " ".join([name.replace("_", " ")] + values)
    return text if len(text) <= 80 else text[:77] + "..."


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--assistant", choices=("auto", "claude", "gemini"), default="auto",
                        help="assistant CLI to use: auto (default: claude then gemini), claude, or gemini")
    parser.add_argument("--pipe", default="universal-imgui-hook", help="config.remotePipe of the game")
    parser.add_argument("--model", help="model name (e.g., sonnet/opus for Claude Code, gemini-2.5-pro for Gemini CLI)")
    parser.add_argument("--claude", help="path of the claude executable")
    parser.add_argument("--gemini", help="path of the gemini executable")
    args = parser.parse_args()
    if not args.pipe or any(c in args.pipe for c in "\\/"):
        sys.exit("--pipe takes a name, not a path")
    uih_mcp.PIPE_NAME = args.pipe
    try:
        Bridge(args).serve()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
